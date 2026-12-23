#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QUrl>

// The preview of an Office document (Word, Excel, PowerPoint and their
// OpenDocument and older forms): LibreOffice turns it into a PDF, which the
// preview then shows like any other PDF. Files has the same class; here the
// PDFs go with the other previews (Previews::dir) when Mail closes, and only
// LibreOffice's empty profile stays in the cache.
class OfficePreview : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QUrl url READ url WRITE setUrl NOTIFY urlChanged)
    // "", "loading", "ready" or "failed".
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QUrl pdf READ pdf NOTIFY changed)

public:
    explicit OfficePreview(QObject *parent = nullptr);
    ~OfficePreview() override;

    QUrl url() const { return m_url; }
    void setUrl(const QUrl &url);
    QString status() const { return m_status; }
    QUrl pdf() const { return m_pdf; }

    // Whether a file of this type is previewed this way on this PC: the
    // type is an Office one and LibreOffice is installed.
    static bool handles(const QString &mimeType);

    // Called by the converter when this preview's PDF is ready or could
    // not be made.
    void finish(const QString &pdfPath);

Q_SIGNALS:
    void urlChanged();
    void changed();

private:
    QUrl m_url;
    QString m_status;
    QUrl m_pdf;
};
