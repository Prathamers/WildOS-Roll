#pragma once

#include <QColor>
#include <QPointer>
#include <QQuickTextDocument>
#include <QSet>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <Sonnet/Speller>

#include <memory>

// Spell checking for the message being written. Misspelt words are marked
// over the text and never in it, so nothing of it is sent. What to check comes from Settings > Typing,
// which keeps it where KDE's Sonnet does (~/.config/KDE/Sonnet.conf):
// whether to check at all, the language, capitals and your own words.
class SpellCheck : public QSyntaxHighlighter
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickTextDocument *document READ quickDocument WRITE setQuickDocument NOTIFY documentChanged)
    // Where the person is typing: the word that ends there isn't finished,
    // so it isn't marked yet.
    Q_PROPERTY(int cursorPosition READ cursorPosition WRITE setCursorPosition NOTIFY cursorPositionChanged)
    // What the text is drawn in and on. Colours a message brought along that
    // can't be read there (black in a dark window) are drawn in one that can,
    // on screen only.
    Q_PROPERTY(QColor ink MEMBER m_ink NOTIFY paperChanged)
    Q_PROPERTY(QColor surface MEMBER m_surface NOTIFY paperChanged)
    // The misspelt words, as [{start, end}], for SpellingMarks to underline.
    Q_PROPERTY(QVariantList marks READ marks NOTIFY marksChanged)

public:
    explicit SpellCheck(QObject *parent = nullptr);
    ~SpellCheck() override;

    QQuickTextDocument *quickDocument() const
    {
        return m_quick;
    }
    void setQuickDocument(QQuickTextDocument *document);
    int cursorPosition() const
    {
        return m_cursor;
    }
    void setCursorPosition(int position);
    QVariantList marks() const;
    // Where the message being answered starts in the text, or -1. Its words
    // are someone else's, so they aren't checked.
    Q_INVOKABLE void setOriginalAt(int position);
    Q_INVOKABLE int originalAt() const;

    // Reads Settings > Typing again. Sonnet has no way to tell another app
    // its settings changed, so Mail looks each time a message is started.
    Q_INVOKABLE void reload();
    // For AutoCorrect, whether or not misspelt words are being marked: the
    // language, whether there is a dictionary for it, and what that and your
    // own words say of a word.
    QString language() const
    {
        return speller().language();
    }
    bool hasDictionary() const
    {
        return speller().isValid();
    }
    bool misspelt(const QString &word) const;
    bool knows(const QString &word) const;
    // The misspelt word at a place in the text, as {word, start, end,
    // suggestions}; empty when the word there is fine.
    Q_INVOKABLE QVariantMap wordAt(int position) const;
    Q_INVOKABLE void replace(int start, int end, const QString &with);
    // "Add to dictionary": kept with the words Settings > Typing lists.
    Q_INVOKABLE void learn(const QString &word);
    // Left alone until Mail closes.
    Q_INVOKABLE void ignore(const QString &word);

Q_SIGNALS:
    void documentChanged();
    void cursorPositionChanged();
    void paperChanged();
    void marksChanged();

protected:
    void highlightBlock(const QString &text) override;

private:
    bool wrong(const QString &word) const;
    void recheckAroundCursor();
    void recheckAll();
    void legible(const QTextBlock &block);
    void queueMarks();

    QPointer<QQuickTextDocument> m_quick;
    // Made on first use: it reads a whole dictionary, and the box for a new
    // message is there from the moment Mail opens.
    Sonnet::Speller &speller() const;
    mutable std::unique_ptr<Sonnet::Speller> m_speller;
    QColor m_ink;
    QColor m_surface;
    QTextCursor m_original;
    bool m_marksQueued = false;
    QSet<QString> m_own;
    QSet<QString> m_session;
    bool m_active = false;
    bool m_skipUppercase = false;
    int m_cursor = 0;
    // Where the cursor was at the last recheck, and whether one is queued.
    int m_checkedAt = 0;
    bool m_recheckQueued = false;
    // True while rechecking with the cursor where it has come to rest.
    bool m_cursorSettled = false;
};
