#pragma once

#include <QObject>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

// Copies of attachments for looking at, kept while Mail runs and gone when it
// closes: files in someone's mail shouldn't stay behind in a folder.
namespace Previews
{
// Mail's folder for them, which only this user can read.
QString dir();
// The attachment as a file under its own name; empty if it couldn't be made.
QString place(const QString &name, const QByteArray &data);
// A small picture of a photo for its tile, as a data: address. Empty for
// anything that isn't one of the everyday web formats, which are the ones
// Mail draws inside messages without a click anyway.
QString thumbnail(const QByteArray &data, const QString &mimeType);
bool hasThumbnail(const QString &mimeType);
}

// What the preview shows for one attachment: which kind fits it and, for
// text, the start of the file. Worked out on a worker thread. The kinds and
// limits are those of Files' Quick Look (previewsource.cpp).
class AttachmentPreview : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QUrl url READ url WRITE setUrl NOTIFY urlChanged)
    // "" while it is being worked out, then "image", "animated", "pdf",
    // "office", "message", "html", "text" or "other".
    Q_PROPERTY(QString kind READ kind NOTIFY changed)
    Q_PROPERTY(QString text READ text NOTIFY changed)
    // The file is longer than the part read for the preview.
    Q_PROPERTY(bool truncated READ truncated NOTIFY changed)

public:
    using QObject::QObject;

    QUrl url() const { return m_url; }
    void setUrl(const QUrl &url);
    QString kind() const { return m_kind; }
    QString text() const { return m_text; }
    bool truncated() const { return m_truncated; }

Q_SIGNALS:
    void urlChanged();
    void changed();

private:
    QUrl m_url;
    QString m_kind;
    QString m_text;
    bool m_truncated = false;
    int m_generation = 0;
};
