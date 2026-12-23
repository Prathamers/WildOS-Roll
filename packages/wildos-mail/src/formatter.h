#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickTextDocument>
#include <QSize>
#include <QTextCharFormat>
#include <QTextFormat>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "htmlview.h"

// Bold, italic, lists and links for the message being written: QML's
// TextArea edits rich text but has no buttons' worth of API, so this works
// on its document through a text cursor.
class Formatter : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    Q_PROPERTY(int selectionStart MEMBER m_start NOTIFY selectionChanged)
    Q_PROPERTY(int selectionEnd MEMBER m_end NOTIFY selectionChanged)
    Q_PROPERTY(int cursorPosition MEMBER m_cursor NOTIFY selectionChanged)
    Q_PROPERTY(bool bold READ bold NOTIFY formatChanged)
    Q_PROPERTY(bool italic READ italic NOTIFY formatChanged)
    Q_PROPERTY(bool underline READ underline NOTIFY formatChanged)
    // The font and size at the cursor, for the toolbar's two boxes; empty
    // and 0 where the text keeps the message's own (Albert Sans, 11).
    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY formatChanged)
    Q_PROPERTY(int pointSize READ pointSize NOTIFY formatChanged)
    Q_PROPERTY(bool bulleted READ bulleted NOTIFY formatChanged)
    Q_PROPERTY(bool numbered READ numbered NOTIFY formatChanged)
    Q_PROPERTY(bool strikeOut READ strikeOut NOTIFY formatChanged)
    // "left", "center" or "right".
    Q_PROPERTY(QString alignment READ alignment NOTIFY formatChanged)

public:
    using QObject::QObject;

    QQuickTextDocument *document() const
    {
        return m_document;
    }
    void setDocument(QQuickTextDocument *document);
    bool bold() const;
    bool italic() const;
    bool underline() const;
    QString fontFamily() const;
    int pointSize() const;
    bool bulleted() const;
    bool numbered() const;
    bool strikeOut() const;
    QString alignment() const;

    Q_INVOKABLE void toggleBold();
    Q_INVOKABLE void toggleItalic();
    Q_INVOKABLE void toggleUnderline();
    Q_INVOKABLE void setColour(const QColor &colour);
    Q_INVOKABLE void setPointSize(int size);
    Q_INVOKABLE void setFontFamily(const QString &family);
    // A transparent colour takes the highlight away.
    Q_INVOKABLE void setHighlight(const QColor &colour);
    Q_INVOKABLE void insertTable(int rows, int columns);
    Q_INVOKABLE void insertHtml(const QString &html);
    Q_INVOKABLE void bullets();
    Q_INVOKABLE void numbering();
    Q_INVOKABLE void indent(int step);
    Q_INVOKABLE void toggleStrikeOut();
    Q_INVOKABLE void align(const QString &to);
    // Space after "*", "-" or "1." at the start of a line begins a list, as
    // in Outlook. True when it did, and the space is not wanted.
    Q_INVOKABLE bool startList();
    // Enter or Backspace on an empty line of a list ends the list there.
    Q_INVOKABLE bool endList();
    // A picture on the clipboard and no words with it (a screenshot, or Copy
    // picture in a browser), put in the message.
    Q_INVOKABLE bool canPastePicture() const;
    Q_INVOKABLE bool pastePicture();
    // HTML made safe to show in the editor, which would fetch pictures from
    // the web by itself, telling their sender the mail was opened: only
    // pictures in the HTML itself are left. html() puts the addresses back.
    Q_INVOKABLE static QString safe(const QString &html);
    // Puts the message answered under the words, to be edited with them, and
    // says where it starts. shown is the view it was drawn in, whose
    // pictures carry over.
    Q_INVOKABLE int appendOriginal(const QString &html, HtmlView *shown);
    Q_INVOKABLE void insertLink(const QString &url, const QString &text);
    Q_INVOKABLE void insertText(const QString &text);
    // A picture from a file, kept in the text itself (a signature's logo),
    // at most 320px wide.
    Q_INVOKABLE void insertPicture(const QUrl &file, int width = 320);
    // The "@ann" the caret is at the end of, as {start, text} with the text
    // after the "@"; empty when there is none, as in an email address.
    Q_INVOKABLE QVariantMap mentionAt(int position) const;
    // Puts a link to someone over the "@ann" typed, with a space after it,
    // and says where the caret goes.
    Q_INVOKABLE int insertMention(int start, int end, const QString &name, const QString &address);
    // The picture at a place in the text, as {position, width, height,
    // naturalWidth, naturalHeight, drop, rightToLeft}: drop is how far its
    // top is below its line's. Empty for anything else.
    Q_INVOKABLE QVariantMap pictureAt(int position) const;
    // more joins this size to the one before as one step to undo, for a
    // corner being dragged.
    Q_INVOKABLE void sizePicture(int position, int width, int height, bool more = false);
    // The words as HTML for sending, without Qt's document boilerplate
    // and with Albert Sans as the font.
    Q_INVOKABLE QString html() const;
    Q_INVOKABLE QString plainText() const;

Q_SIGNALS:
    void documentChanged();
    void selectionChanged();
    void formatChanged();

private:
    QTextCursor cursor() const;
    void merge(const QTextCharFormat &format);
    QTextCharFormat current() const;
    void putPicture(const QImage &image, int width);
    void list(QTextListFormat::Style style);

    QPointer<QQuickTextDocument> m_document;
    // The last picture asked about, which is megabytes to read.
    mutable QString m_pictureName;
    mutable QSize m_pictureSize;
    int m_start = 0;
    int m_end = 0;
    int m_cursor = 0;
};
