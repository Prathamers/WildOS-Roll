#include "spellcheck.h"

#include "darkmail.h"

#include <QLocale>
#include <QSettings>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextTable>

#include <Sonnet/Settings>

namespace
{
struct Word {
    int start = 0;
    int length = 0;
};

// Scripts written without spaces between words: a dictionary of words has
// nothing to say about a whole sentence of them.
bool unspaced(QChar c)
{
    switch (c.script()) {
    case QChar::Script_Han:
    case QChar::Script_Hiragana:
    case QChar::Script_Katakana:
    case QChar::Script_Hangul:
    case QChar::Script_Thai:
    case QChar::Script_Lao:
    case QChar::Script_Khmer:
    case QChar::Script_Myanmar:
        return true;
    default:
        return false;
    }
}

bool apostrophe(QChar c)
{
    return c == QLatin1Char('\'') || c == QChar(0x2019);
}

// The words of a paragraph worth checking. A run of text with a digit in
// it, or the marks of an address, a link or a file name, is left alone.
QList<Word> wordsIn(const QString &text)
{
    QList<Word> words;
    const int size = text.size();
    int at = 0;
    while (at < size) {
        if (text.at(at).isSpace()) {
            ++at;
            continue;
        }
        int end = at;
        bool plain = true;
        while (end < size && !text.at(end).isSpace()) {
            const QChar c = text.at(end);
            if (c.isDigit() || c == QLatin1Char('@') || c == QLatin1Char('/') || c == QLatin1Char('\\') || c == QLatin1Char('_') || unspaced(c)) {
                plain = false;
            }
            // "example.com", "notes.txt": a full stop with a letter straight
            // after it.
            if (c == QLatin1Char('.') && end + 1 < size && text.at(end + 1).isLetter()) {
                plain = false;
            }
            ++end;
        }
        while (plain && at < end) {
            if (!text.at(at).isLetter()) {
                ++at;
                continue;
            }
            int stop = at;
            while (stop < end
                   && (text.at(stop).isLetter() || text.at(stop).isMark() || (apostrophe(text.at(stop)) && stop + 1 < end && text.at(stop + 1).isLetter()))) {
                ++stop;
            }
            words.append(Word{at, stop - at});
            at = stop;
        }
        at = end;
    }
    return words;
}

// Dictionaries spell "don't" with a straight apostrophe; people type both.
QString wordFrom(const QString &text, const Word &word)
{
    QString w = text.mid(word.start, word.length);
    w.replace(QChar(0x2019), QLatin1Char('\''));
    return w;
}
}

SpellCheck::SpellCheck(QObject *parent)
    : QSyntaxHighlighter(parent)
{
    // The settings are read by reload() as each message is started.
    connect(this, &SpellCheck::paperChanged, this, &SpellCheck::recheckAll);
}

Sonnet::Speller &SpellCheck::speller() const
{
    if (!m_speller) {
        m_speller = std::make_unique<Sonnet::Speller>();
    }
    return *m_speller;
}

// Letting go of the text changes it, which would call back into this once
// it is half gone.
SpellCheck::~SpellCheck()
{
    if (QTextDocument *text = QSyntaxHighlighter::document()) {
        disconnect(text, &QTextDocument::contentsChanged, this, nullptr);
    }
}

void SpellCheck::setQuickDocument(QQuickTextDocument *document)
{
    if (document == m_quick) {
        return;
    }
    m_quick = document;
    if (QTextDocument *old = this->document()) {
        disconnect(old, &QTextDocument::contentsChanged, this, nullptr);
    }
    m_original = QTextCursor();
    setDocument(document ? document->textDocument() : nullptr);
    if (document) {
        connect(document->textDocument(), &QTextDocument::contentsChanged, this, &SpellCheck::queueMarks);
    }
    Q_EMIT documentChanged();
}

void SpellCheck::setCursorPosition(int position)
{
    if (position == m_cursor) {
        return;
    }
    m_cursor = position;
    Q_EMIT cursorPositionChanged();
    // After the edit that moved it has finished, not in the middle of it.
    if (m_active && !m_recheckQueued) {
        m_recheckQueued = true;
        QMetaObject::invokeMethod(this, &SpellCheck::recheckAroundCursor, Qt::QueuedConnection);
    }
}

// The word the cursor has left can be judged now, and the one it has reached
// is given the time to be finished.
void SpellCheck::recheckAroundCursor()
{
    m_recheckQueued = false;
    if (!m_active || !document()) {
        return;
    }
    const QTextBlock before = document()->findBlock(m_checkedAt);
    const QTextBlock now = document()->findBlock(m_cursor);
    m_checkedAt = m_cursor;
    m_cursorSettled = true;
    if (before.isValid() && before != now) {
        rehighlightBlock(before);
    }
    if (now.isValid()) {
        rehighlightBlock(now);
    }
    m_cursorSettled = false;
}

void SpellCheck::recheckAll()
{
    m_cursorSettled = true;
    rehighlight();
    m_cursorSettled = false;
}

void SpellCheck::reload()
{
    const QSettings stored(QStringLiteral("KDE"), QStringLiteral("Sonnet"));
    const QString language = stored.value(QStringLiteral("defaultLanguage"), QLocale::system().name()).toString();
    m_skipUppercase = !stored.value(QStringLiteral("checkUppercase"), true).toBool();
    const QStringList own = stored.value(QStringLiteral("ignore_%1").arg(language), Sonnet::Settings::defaultIgnoreList()).toStringList();
    m_own = QSet<QString>(own.cbegin(), own.cend());
    if (speller().language() != language) {
        speller().setLanguage(language);
    }
    // "Check spelling" and "Check as I type" in Settings > Typing, and a
    // dictionary for the language.
    // Mail's own "Check spelling as you type" (Settings, Writing) wins once
    // it has been set.
    const QVariant mine = QSettings().value(QStringLiteral("writing/spelling"));
    const bool on = mine.isValid() ? mine.toBool()
                                  : stored.value(QStringLiteral("checkerEnabledByDefault"), false).toBool() && stored.value(QStringLiteral("backgroundCheckerEnabled"), true).toBool();
    m_active = on && speller().isValid();
    recheckAll();
}

bool SpellCheck::wrong(const QString &word) const
{
    if (word.size() < 2 || m_own.contains(word) || m_session.contains(word)) {
        return false;
    }
    if (m_skipUppercase && word.isUpper()) {
        return false;
    }
    return speller().isMisspelled(word);
}

bool SpellCheck::misspelt(const QString &word) const
{
    QString w = word;
    w.replace(QChar(0x2019), QLatin1Char('\''));
    return !m_own.contains(w) && !m_session.contains(w) && speller().isMisspelled(w);
}

bool SpellCheck::knows(const QString &word) const
{
    return !misspelt(word);
}

// The words marked in one paragraph.
struct Misspelt : QTextBlockUserData {
    QList<Word> words;
};

void SpellCheck::highlightBlock(const QString &text)
{
    legible(currentBlock());
    const int blockStart = currentBlock().position();
    const int original = originalAt();
    QList<Word> found;
    if (m_active && (original < 0 || blockStart < original)) {
        // A paragraph is looked at as each letter goes in, a moment before the
        // cursor is known to have moved on by one, so then the word a step from
        // the cursor counts as the one being typed too.
        const int reach = m_cursorSettled ? 0 : 1;
        const QList<Word> words = wordsIn(text);
        for (const Word &word : words) {
            if (qAbs(blockStart + word.start + word.length - m_cursor) > reach && wrong(wordFrom(text, word))) {
                found.append(word);
            }
        }
    }
    if (!found.isEmpty() || currentBlockUserData()) {
        auto *data = new Misspelt;
        data->words = found;
        setCurrentBlockUserData(data);
    }
    queueMarks();
}

// Colours the text brought with it, checked against what is behind them.
void SpellCheck::legible(const QTextBlock &block)
{
    if (!m_surface.isValid() || !m_ink.isValid()) {
        return;
    }
    QColor behind = m_surface;
    QTextCursor at(block);
    if (QTextTable *table = at.currentTable()) {
        if (table->format().hasProperty(QTextFormat::BackgroundBrush)) {
            behind = table->format().background().color();
        }
        const QTextTableCell cell = table->cellAt(at);
        if (cell.isValid() && cell.format().hasProperty(QTextFormat::BackgroundBrush)) {
            behind = cell.format().background().color();
        }
    }
    if (block.blockFormat().hasProperty(QTextFormat::BackgroundBrush)) {
        behind = block.blockFormat().background().color();
    }
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment piece = it.fragment();
        const QTextCharFormat format = piece.charFormat();
        const bool ownInk = format.hasProperty(QTextFormat::ForegroundBrush);
        QColor under = format.hasProperty(QTextFormat::BackgroundBrush) ? format.background().color() : behind;
        if (under.alpha() < 255) {
            under = m_surface;
        }
        if (!ownInk && under == m_surface) {
            continue;
        }
        const QColor ink = ownInk ? format.foreground().color() : m_ink;
        if (DarkMail::contrast(ink, under) >= 3) {
            continue;
        }
        QTextCharFormat shown;
        shown.setForeground(DarkMail::legible(DarkMail::ink(ink, under), under, 4.5));
        setFormat(piece.position() - block.position(), piece.length(), shown);
    }
}

void SpellCheck::queueMarks()
{
    if (!m_marksQueued) {
        m_marksQueued = true;
        QMetaObject::invokeMethod(this, [this]() {
            m_marksQueued = false;
            Q_EMIT marksChanged();
        }, Qt::QueuedConnection);
    }
}

QVariantList SpellCheck::marks() const
{
    QVariantList out;
    if (!m_active || !document()) {
        return out;
    }
    const int original = originalAt();
    for (QTextBlock b = document()->begin(); b.isValid() && (original < 0 || b.position() < original); b = b.next()) {
        if (const auto *data = static_cast<const Misspelt *>(b.userData())) {
            for (const Word &w : data->words) {
                if (w.start + w.length < b.length()) {
                    out.append(QVariantMap{{QStringLiteral("start"), b.position() + w.start}, {QStringLiteral("end"), b.position() + w.start + w.length}});
                }
            }
        }
    }
    return out;
}

void SpellCheck::setOriginalAt(int position)
{
    m_original = QTextCursor();
    if (document() && position >= 0 && position < document()->characterCount()) {
        m_original = QTextCursor(document());
        m_original.setPosition(position);
    }
    recheckAll();
}

int SpellCheck::originalAt() const
{
    return m_original.isNull() ? -1 : m_original.position();
}

QVariantMap SpellCheck::wordAt(int position) const
{
    if (!m_active || !document()) {
        return {};
    }
    const QTextBlock block = document()->findBlock(position);
    if (!block.isValid() || (originalAt() >= 0 && block.position() >= originalAt())) {
        return {};
    }
    const QString text = block.text();
    const int at = position - block.position();
    const QList<Word> words = wordsIn(text);
    for (const Word &word : words) {
        if (at < word.start || at > word.start + word.length) {
            continue;
        }
        const QString w = wordFrom(text, word);
        if (!wrong(w)) {
            return {};
        }
        QVariantList suggestions;
        const QStringList all = speller().suggest(w);
        for (const QString &s : all.mid(0, 5)) {
            suggestions << s;
        }
        return {
            {QStringLiteral("word"), w},
            {QStringLiteral("start"), block.position() + word.start},
            {QStringLiteral("end"), block.position() + word.start + word.length},
            {QStringLiteral("suggestions"), suggestions},
        };
    }
    return {};
}

void SpellCheck::replace(int start, int end, const QString &with)
{
    if (!document() || start < 0 || end <= start || end > document()->characterCount()) {
        return;
    }
    QTextCursor cursor(document());
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    // The new word keeps the old one's bold, italic and the rest.
    const QTextCharFormat format = cursor.charFormat();
    cursor.insertText(with, format);
}

void SpellCheck::learn(const QString &word)
{
    speller().addToPersonal(word);
    m_session.insert(word);
    recheckAll();
}

void SpellCheck::ignore(const QString &word)
{
    m_session.insert(word);
    recheckAll();
}
