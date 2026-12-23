#include "formatter.h"

#include <QBuffer>
#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QUrl>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTextLayout>
#include <QTextList>
#include <QTextTable>

void Formatter::setDocument(QQuickTextDocument *document)
{
    if (document == m_document) {
        return;
    }
    m_document = document;
    Q_EMIT documentChanged();
    connect(this, &Formatter::selectionChanged, this, &Formatter::formatChanged, Qt::UniqueConnection);
}

QTextCursor Formatter::cursor() const
{
    if (!m_document) {
        return {};
    }
    QTextDocument *doc = m_document->textDocument();
    // Read from the text box itself when there is one (the document's
    // parent): the three bound properties change one at a time, so between
    // them a selection can still be the old one, past the end of text that
    // was just deleted, and a button pressed then worked on the wrong place.
    int start = m_start;
    int end = m_end;
    int position = m_cursor;
    if (const QObject *edit = m_document->parent()) {
        const QVariant s = edit->property("selectionStart");
        const QVariant e = edit->property("selectionEnd");
        const QVariant c = edit->property("cursorPosition");
        if (s.isValid() && e.isValid() && c.isValid()) {
            start = s.toInt();
            end = e.toInt();
            position = c.toInt();
        }
    }
    const int last = qMax(0, doc->characterCount() - 1);
    QTextCursor c(doc);
    if (start != end && start >= 0 && end >= 0 && start <= last && end <= last) {
        c.setPosition(start);
        c.setPosition(end, QTextCursor::KeepAnchor);
    } else {
        c.setPosition(qBound(0, position, last));
    }
    return c;
}

QTextCharFormat Formatter::current() const
{
    QTextCursor c = cursor();
    if (c.isNull()) {
        return {};
    }
    if (!c.hasSelection() && c.position() > 0) {
        // The format of the character before the cursor, which is what
        // the next character typed will take.
        c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor);
    }
    return c.charFormat();
}

bool Formatter::bold() const
{
    return current().fontWeight() >= QFont::DemiBold;
}

bool Formatter::italic() const
{
    return current().fontItalic();
}

bool Formatter::underline() const
{
    return current().fontUnderline();
}

void Formatter::merge(const QTextCharFormat &format)
{
    QTextCursor c = cursor();
    if (c.isNull()) {
        return;
    }
    if (!c.hasSelection()) {
        c.select(QTextCursor::WordUnderCursor);
    }
    c.mergeCharFormat(format);
    Q_EMIT formatChanged();
}

void Formatter::toggleBold()
{
    QTextCharFormat f;
    f.setFontWeight(bold() ? QFont::Normal : QFont::Bold);
    merge(f);
}

void Formatter::toggleItalic()
{
    QTextCharFormat f;
    f.setFontItalic(!italic());
    merge(f);
}

void Formatter::toggleUnderline()
{
    QTextCharFormat f;
    f.setFontUnderline(!underline());
    merge(f);
}

void Formatter::setColour(const QColor &colour)
{
    QTextCharFormat f;
    f.setForeground(colour);
    merge(f);
}

QString Formatter::fontFamily() const
{
    const QStringList families = current().fontFamilies().toStringList();
    return families.value(0);
}

int Formatter::pointSize() const
{
    return qRound(current().fontPointSize());
}

bool Formatter::bulleted() const
{
    QTextCursor c = cursor();
    return !c.isNull() && c.currentList() && c.currentList()->format().style() == QTextListFormat::ListDisc;
}

bool Formatter::numbered() const
{
    QTextCursor c = cursor();
    return !c.isNull() && c.currentList() && c.currentList()->format().style() == QTextListFormat::ListDecimal;
}

void Formatter::setFontFamily(const QString &family)
{
    QTextCharFormat f;
    f.setFontFamilies({family});
    merge(f);
}

void Formatter::setHighlight(const QColor &colour)
{
    if (colour.alpha() == 0) {
        // mergeCharFormat can't take a property away, so the format is set
        // whole without its background.
        QTextCursor c = cursor();
        if (c.isNull()) {
            return;
        }
        if (!c.hasSelection()) {
            c.select(QTextCursor::WordUnderCursor);
        }
        // Fragment by fragment, so bold, colours and fonts inside the
        // selection stay as they were.
        const int from = c.selectionStart();
        const int to = c.selectionEnd();
        QTextDocument *doc = c.document();
        c.beginEditBlock();
        for (QTextBlock block = doc->findBlock(from); block.isValid() && block.position() <= to; block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment fragment = it.fragment();
                const int start = qMax(from, fragment.position());
                const int end = qMin(to, fragment.position() + fragment.length());
                if (start >= end) {
                    continue;
                }
                QTextCursor piece(doc);
                piece.setPosition(start);
                piece.setPosition(end, QTextCursor::KeepAnchor);
                QTextCharFormat format = fragment.charFormat();
                format.clearBackground();
                piece.setCharFormat(format);
            }
        }
        c.endEditBlock();
        Q_EMIT formatChanged();
        return;
    }
    QTextCharFormat f;
    f.setBackground(colour);
    // Highlights are pale, so text on them is dark wherever it is read: in
    // a dark Mail as on the white page of the one receiving it. Text given
    // a colour of its own keeps it.
    if (!current().hasProperty(QTextFormat::ForegroundBrush)) {
        f.setForeground(QColor(0x1c, 0x1e, 0x24));
    }
    merge(f);
}

void Formatter::insertTable(int rows, int columns)
{
    QTextCursor c = cursor();
    if (c.isNull() || rows < 1 || columns < 1) {
        return;
    }
    // Thin grey cell borders that other mail programs draw the same.
    QTextTableFormat format;
    format.setBorder(1);
    format.setBorderBrush(QColor(0xcf, 0xd3, 0xdc));
    format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
    format.setBorderCollapse(true);
    format.setCellPadding(5);
    format.setCellSpacing(0);
    c.insertTable(rows, columns, format);
    Q_EMIT formatChanged();
}

void Formatter::insertHtml(const QString &html)
{
    QTextCursor c = cursor();
    if (!c.isNull()) {
        c.insertHtml(html);
    }
}

void Formatter::setPointSize(int size)
{
    QTextCharFormat f;
    f.setFontPointSize(size);
    merge(f);
}

// A line break (Shift+Enter, or <br> in a draft, a plain-text body, a
// quote or pasted text) keeps lines in one paragraph, and a list takes
// whole paragraphs, so the lines the cursor or selection is on become
// paragraphs of their own first. Returns them selected.
static QTextCursor ownParagraphs(const QTextCursor &from)
{
    QTextDocument *doc = from.document();
    const QTextBlock first = doc->findBlock(from.selectionStart());
    const QTextBlock last = doc->findBlock(from.selectionEnd());
    // lastIndexOf counts a negative start from the end, so the first
    // character of a paragraph needs no search.
    const int offset = from.selectionStart() - first.position();
    const int before = offset > 0 ? first.text().lastIndexOf(QChar::LineSeparator, offset - 1) : -1;
    const int after = last.text().indexOf(QChar::LineSeparator, from.selectionEnd() - last.position());
    const int lineStart = before < 0 ? first.position() : first.position() + before + 1;
    const int lineEnd = after < 0 ? last.position() + last.length() - 1 : last.position() + after;

    QList<int> breaks;
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        const QString text = b.text();
        for (int i = 0; i < text.size(); ++i) {
            const int at = b.position() + i;
            if (text.at(i) == QChar::LineSeparator && at >= lineStart - 1 && at <= lineEnd) {
                breaks << at;
            }
        }
        if (b == last) {
            break;
        }
    }
    QTextCursor edit(doc);
    edit.beginEditBlock();
    // A paragraph break is one character, like the line break it replaces,
    // so the positions after it stay where they were.
    for (const int at : std::as_const(breaks)) {
        edit.setPosition(at);
        edit.deleteChar();
        edit.insertBlock();
    }
    edit.endEditBlock();

    QTextCursor lines(doc);
    lines.setPosition(lineStart);
    lines.setPosition(lineEnd, QTextCursor::KeepAnchor);
    return lines;
}

void Formatter::list(QTextListFormat::Style style)
{
    QTextCursor c = cursor();
    if (c.isNull()) {
        return;
    }
    if (QTextList *existing = c.currentList(); existing && existing->format().style() == style) {
        // Pressing the same list button again takes the list away from the
        // lines it is pressed on.
        QTextDocument *doc = c.document();
        const QTextBlock last = doc->findBlock(c.selectionEnd());
        c.beginEditBlock();
        for (QTextBlock b = doc->findBlock(c.selectionStart()); b.isValid(); b = b.next()) {
            if (QTextList *list = b.textList()) {
                list->remove(b);
                QTextCursor one(b);
                QTextBlockFormat block = one.blockFormat();
                block.setIndent(0);
                one.setBlockFormat(block);
            }
            if (b == last) {
                break;
            }
        }
        c.endEditBlock();
        Q_EMIT formatChanged();
        return;
    }
    QTextCursor lines = ownParagraphs(c);
    QTextListFormat format;
    format.setStyle(style);
    lines.createList(format);
    Q_EMIT formatChanged();
}

void Formatter::bullets()
{
    list(QTextListFormat::ListDisc);
}

void Formatter::numbering()
{
    list(QTextListFormat::ListDecimal);
}

void Formatter::indent(int step)
{
    QTextCursor c = cursor();
    if (c.isNull()) {
        return;
    }
    QTextBlockFormat block = c.blockFormat();
    block.setIndent(qMax(0, block.indent() + step));
    c.setBlockFormat(block);
}

void Formatter::insertLink(const QString &url, const QString &text)
{
    QTextCursor c = cursor();
    if (c.isNull() || url.isEmpty()) {
        return;
    }
    QTextCharFormat f;
    f.setAnchor(true);
    f.setAnchorHref(url);
    f.setFontUnderline(true);
    f.setForeground(QColor(0x1a, 0x5f, 0xd0));
    const QString shown = text.isEmpty() ? (c.hasSelection() ? c.selectedText() : url) : text;
    c.insertText(shown, f);
    c.insertText(QStringLiteral(" "), QTextCharFormat());
}

void Formatter::insertPicture(const QUrl &file, int width)
{
    QTextCursor c = cursor();
    QImage image(file.toLocalFile());
    if (c.isNull() || image.isNull()) {
        return;
    }
    putPicture(image, width);
}

void Formatter::putPicture(const QImage &given, int width)
{
    QTextCursor c = cursor();
    // Sharp on a dense screen and for reading a screenshot, without sending
    // more than anyone will see.
    const QImage image = given.width() > 1920 ? given.scaledToWidth(1920, Qt::SmoothTransformation) : given;
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    const int shown = qMin(width, qRound(given.width() / given.devicePixelRatio()));
    c.insertHtml(QStringLiteral("<img src=\"data:image/png;base64,%1\" width=\"%2\">").arg(QString::fromLatin1(data.toBase64())).arg(shown));
}

void Formatter::insertText(const QString &text)
{
    QTextCursor c = cursor();
    if (!c.isNull()) {
        c.insertText(text);
    }
}

QVariantMap Formatter::mentionAt(int position) const
{
    if (!m_document || position < 1) {
        return {};
    }
    QTextCursor c(m_document->textDocument());
    if (position >= m_document->textDocument()->characterCount()) {
        return {};
    }
    c.setPosition(position);
    if (c.charFormat().isAnchor()) {
        return {};
    }
    const QString text = c.block().text().left(c.positionInBlock());
    const qsizetype at = text.lastIndexOf(QLatin1Char('@'));
    if (at < 0 || at + 1 >= text.size() || text.size() - at > 40 || !text.at(at + 1).isLetter()) {
        return {};
    }
    if (at > 0 && !text.at(at - 1).isSpace() && text.at(at - 1) != QLatin1Char('(')) {
        return {};
    }
    const QString typed = text.mid(at + 1);
    if (typed.count(QLatin1Char(' ')) > 2 || typed.contains(QLatin1String("  "))) {
        return {};
    }
    for (const QChar ch : typed) {
        if (!ch.isLetterOrNumber() && !ch.isMark() && !QStringLiteral(" .'\u2019-").contains(ch)) {
            return {};
        }
    }
    return {{QStringLiteral("start"), c.block().position() + int(at)}, {QStringLiteral("text"), typed}};
}

int Formatter::insertMention(int start, int end, const QString &name, const QString &address)
{
    QTextDocument *doc = m_document ? m_document->textDocument() : nullptr;
    if (!doc || start < 0 || end <= start || end >= doc->characterCount()) {
        return end;
    }
    QTextCursor c(doc);
    c.setPosition(start + 1);
    const QTextCharFormat around = c.charFormat();
    QTextCharFormat link = around;
    link.setAnchor(true);
    link.setAnchorHref(QStringLiteral("mailto:") + QString::fromLatin1(QUrl::toPercentEncoding(address, "@")));
    link.setFontUnderline(true);
    link.setForeground(QColor(0x1a, 0x5f, 0xd0));
    c.beginEditBlock();
    c.setPosition(start);
    c.setPosition(end, QTextCursor::KeepAnchor);
    c.insertText(QLatin1Char('@') + name, link);
    // What is typed next belongs to the sentence, not the link.
    if (doc->characterAt(c.position()) == QLatin1Char(' ')) {
        c.movePosition(QTextCursor::Right);
    } else {
        c.insertText(QStringLiteral(" "), around);
    }
    c.endEditBlock();
    return c.position();
}

QVariantMap Formatter::pictureAt(int position) const
{
    QTextDocument *doc = m_document ? m_document->textDocument() : nullptr;
    if (!doc || position < 0 || position + 1 >= doc->characterCount() || doc->characterAt(position) != QChar::ObjectReplacementCharacter) {
        return {};
    }
    QTextCursor c(doc);
    c.setPosition(position + 1);
    const QTextImageFormat format = c.charFormat().toImageFormat();
    // One left on the web shows nothing here to take hold of.
    if (!format.isValid() || !format.name().startsWith(QLatin1String("data:"))) {
        return {};
    }
    if (m_pictureName != format.name()) {
        m_pictureName = format.name();
        const QByteArray data = QByteArray::fromBase64(m_pictureName.mid(m_pictureName.indexOf(QLatin1Char(',')) + 1).toLatin1());
        m_pictureSize = QImage::fromData(data).size();
    }
    if (m_pictureSize.isEmpty()) {
        return {};
    }
    qreal width = format.width();
    qreal height = format.height();
    if (width <= 0) {
        width = height > 0 ? height * m_pictureSize.width() / m_pictureSize.height() : m_pictureSize.width();
    }
    if (height <= 0) {
        height = width * m_pictureSize.height() / m_pictureSize.width();
    }
    const QTextBlock block = doc->findBlock(position);
    const QTextLine line = block.layout()->lineForTextPosition(position - block.position());
    return {
        {QStringLiteral("position"), position},
        {QStringLiteral("width"), qRound(width)},
        {QStringLiteral("height"), qRound(height)},
        {QStringLiteral("naturalWidth"), m_pictureSize.width()},
        {QStringLiteral("naturalHeight"), m_pictureSize.height()},
        {QStringLiteral("drop"), line.isValid() ? line.ascent() - qRound(height) : 0},
        {QStringLiteral("rightToLeft"), block.textDirection() == Qt::RightToLeft},
    };
}

void Formatter::sizePicture(int position, int width, int height, bool more)
{
    if (width < 1 || height < 1 || pictureAt(position).isEmpty()) {
        return;
    }
    QTextCursor c(m_document->textDocument());
    c.setPosition(position);
    c.setPosition(position + 1, QTextCursor::KeepAnchor);
    QTextImageFormat format = c.charFormat().toImageFormat();
    if (qRound(format.width()) == width && qRound(format.height()) == height) {
        return;
    }
    format.setWidth(width);
    format.setHeight(height);
    if (more) {
        c.joinPreviousEditBlock();
    } else {
        c.beginEditBlock();
    }
    c.setCharFormat(format);
    c.endEditBlock();
}

QString Formatter::html() const
{
    if (!m_document) {
        return {};
    }
    QString body = m_document->textDocument()->toHtml();
    // Qt writes its own head and a body style naming the app's font; mail
    // gets a plain document in Albert Sans with a system fallback.
    const int start = body.indexOf(QLatin1String("<body"));
    const int open = body.indexOf(QLatin1Char('>'), start);
    const int close = body.lastIndexOf(QLatin1String("</body>"));
    if (start >= 0 && open > start && close > open) {
        body = body.mid(open + 1, close - open - 1);
    }
    // Qt's own style properties mean nothing to other mail programs.
    static const QRegularExpression qtStyle(QStringLiteral(R"(\s*-qt-[a-z-]+:[^;"]*;?)"));
    body.remove(qtStyle);
    static const QRegularExpression held(QStringLiteral(R"re(src="wildos-remote:([A-Za-z0-9_-]*)")re"));
    for (auto m = held.match(body); m.hasMatch(); m = held.match(body, m.capturedStart() + 5)) {
        const QString address = QString::fromUtf8(QByteArray::fromBase64(m.captured(1).toLatin1(), QByteArray::Base64UrlEncoding));
        body.replace(m.capturedStart(), m.capturedLength(), QStringLiteral("src=\"%1\"").arg(address.toHtmlEscaped()));
    }
    return QStringLiteral("<html><head><meta charset=\"utf-8\"></head><body style=\"font-family: 'Albert Sans', 'Segoe UI', Arial, sans-serif; font-size: 11pt;\">")
        + body + QStringLiteral("</body></html>");
}

QString Formatter::plainText() const
{
    return m_document ? m_document->textDocument()->toPlainText() : QString();
}

bool Formatter::strikeOut() const
{
    return current().fontStrikeOut();
}

void Formatter::toggleStrikeOut()
{
    QTextCharFormat f;
    f.setFontStrikeOut(!strikeOut());
    merge(f);
}

QString Formatter::alignment() const
{
    const QTextCursor c = cursor();
    const Qt::Alignment a = c.isNull() ? Qt::AlignLeft : c.blockFormat().alignment();
    return a & Qt::AlignHCenter ? QStringLiteral("center") : a & Qt::AlignRight ? QStringLiteral("right") : QStringLiteral("left");
}

void Formatter::align(const QString &to)
{
    QTextCursor c = cursor();
    if (c.isNull()) {
        return;
    }
    QTextBlockFormat f;
    f.setAlignment(to == QLatin1String("center") ? Qt::AlignHCenter : to == QLatin1String("right") ? Qt::AlignRight : Qt::AlignLeft);
    c.mergeBlockFormat(f);
    Q_EMIT formatChanged();
}

bool Formatter::startList()
{
    QTextCursor c = cursor();
    if (c.isNull() || c.hasSelection() || c.currentList()) {
        return false;
    }
    const QString before = c.block().text().left(c.positionInBlock());
    const bool number = before == QLatin1String("1.");
    if (!number && before != QLatin1String("*") && before != QLatin1String("-")) {
        return false;
    }
    c.beginEditBlock();
    c.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
    c.removeSelectedText();
    QTextListFormat format;
    format.setStyle(number ? QTextListFormat::ListDecimal : QTextListFormat::ListDisc);
    c.createList(format);
    c.endEditBlock();
    Q_EMIT formatChanged();
    return true;
}

bool Formatter::endList()
{
    QTextCursor c = cursor();
    if (c.isNull() || c.hasSelection() || !c.currentList() || c.block().length() > 1) {
        return false;
    }
    c.beginEditBlock();
    c.currentList()->remove(c.block());
    QTextBlockFormat block = c.blockFormat();
    block.setIndent(0);
    c.setBlockFormat(block);
    c.endEditBlock();
    Q_EMIT formatChanged();
    return true;
}

bool Formatter::canPastePicture() const
{
    const QMimeData *data = QGuiApplication::clipboard()->mimeData();
    if (!data || !data->hasImage()) {
        return false;
    }
    if (data->hasHtml()) {
        return QTextDocumentFragment::fromHtml(data->html()).toPlainText().remove(QChar::ObjectReplacementCharacter).trimmed().isEmpty();
    }
    return !data->hasText() || data->text().trimmed().isEmpty();
}

bool Formatter::pastePicture()
{
    if (!canPastePicture() || cursor().isNull()) {
        return false;
    }
    const QImage image = QGuiApplication::clipboard()->image();
    if (image.isNull()) {
        return false;
    }
    putPicture(image, 600);
    return true;
}

QString Formatter::safe(const QString &html)
{
    constexpr auto options = QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption;
    static const QRegularExpression picture(QStringLiteral(R"((<img\b[^>]*?\bsrc\s*=\s*)("[^"]*"|'[^']*'|[^\s"'>]+))"), options);
    // Style sheets and backgrounds can name addresses too.
    static const QRegularExpression sheets(QStringLiteral(R"(<link\b[^>]*>|@import\b[^;<]*;?)"), options);
    static const QRegularExpression background(QStringLiteral(R"(\bbackground\s*=\s*("[^"]*"|'[^']*'|[^\s"'>]+))"), options);
    static const QRegularExpression address(QStringLiteral(R"(\burl\s*\([^)]*\))"), options);
    QString out;
    qsizetype done = 0;
    const auto rest = [](QString text) {
        return text.remove(sheets).remove(background).remove(address);
    };
    for (auto it = picture.globalMatch(html); it.hasNext();) {
        const auto m = it.next();
        out += rest(html.mid(done, m.capturedStart(2) - done));
        QString src = m.captured(2);
        if (src.startsWith(QLatin1Char('"')) || src.startsWith(QLatin1Char('\''))) {
            src = src.mid(1, src.size() - 2);
        }
        if (src.startsWith(QLatin1String("data:image/"), Qt::CaseInsensitive) || src.startsWith(QLatin1String("wildos-remote:"))) {
            out += QLatin1Char('"') + src + QLatin1Char('"');
        } else {
            src.replace(QLatin1String("&amp;"), QLatin1String("&"));
            out += QStringLiteral("\"wildos-remote:%1\"").arg(QString::fromLatin1(src.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
        }
        done = m.capturedEnd(2);
    }
    return out + rest(html.mid(done));
}

int Formatter::appendOriginal(const QString &html, HtmlView *shown)
{
    if (!m_document) {
        return -1;
    }
    QTextDocument *doc = m_document->textDocument();
    const QString ready = safe(html);
    static const QRegularExpression held(QStringLiteral(R"re("(wildos-remote:([A-Za-z0-9_-]*))")re"));
    const QHash<QString, QImage> pictures = shown ? shown->pictures() : QHash<QString, QImage>();
    QImage none(1, 1, QImage::Format_ARGB32_Premultiplied);
    none.fill(Qt::transparent);
    for (auto it = held.globalMatch(ready); it.hasNext();) {
        const auto m = it.next();
        const QString address = QString::fromUtf8(QByteArray::fromBase64(m.captured(2).toLatin1(), QByteArray::Base64UrlEncoding));
        const QImage image = pictures.value(address);
        doc->addResource(QTextDocument::ImageResource, QUrl(m.captured(1)), image.isNull() ? none : image);
    }
    QTextCursor c(doc);
    c.movePosition(QTextCursor::End);
    c.insertBlock(QTextBlockFormat(), QTextCharFormat());
    const int start = c.position();
    c.insertHtml(ready);
    // Ctrl+Z steps back through what was typed, not through this.
    doc->clearUndoRedoStacks();
    return start;
}
