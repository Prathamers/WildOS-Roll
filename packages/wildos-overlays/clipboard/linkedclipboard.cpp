#include "linkedclipboard.h"

#include "secretwiper.h"

#include <KSystemClipboard>

#include <QCryptographicHash>
#include <QDBusAbstractAdaptor>
#include <QMimeData>
#include <QUrl>

#include <algorithm>

namespace
{
const QString objectPath = QStringLiteral("/org/wildos/clipboard/Linked");
const QString hint = QStringLiteral("x-kde-passwordManagerHint");
constexpr int forgetAfter = 30 * 1000;

const QMimeData *onClipboard()
{
    return KSystemClipboard::instance()->mimeData(QClipboard::Clipboard);
}

// KSystemClipboard hands back the very QMimeData this process gave it, and
// a class of its own for what another program offers.
bool fromAnotherProgram(const QMimeData *data)
{
    return data->metaObject() != &QMimeData::staticMetaObject;
}

class LinkedAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.wildos.LinkedClipboard")

public:
    explicit LinkedAdaptor(LinkedClipboard *parent)
        : QDBusAbstractAdaptor(parent)
        , m_clipboard(parent)
    {
        connect(parent, &LinkedClipboard::changed, this, &LinkedAdaptor::Changed);
    }

public Q_SLOTS:
    QByteArray Current(QString &from)
    {
        return m_clipboard->current(&from);
    }
    bool Set(const QByteArray &text, bool secret)
    {
        return m_clipboard->set(text, secret);
    }

Q_SIGNALS:
    void Changed();

private:
    LinkedClipboard *m_clipboard;
};
}

LinkedClipboard::LinkedClipboard(SecretWiper *wiper, QObject *parent)
    : QObject(parent)
    , m_wiper(wiper)
{
    new LinkedAdaptor(this);
    m_forget.setSingleShot(true);
    m_forget.setInterval(forgetAfter);
    connect(&m_forget, &QTimer::timeout, this, [this] {
        if (holds(onClipboard())) {
            KSystemClipboard::instance()->clear(QClipboard::Clipboard);
        }
    });
    connect(KSystemClipboard::instance(), &KSystemClipboard::changed, this, [this](QClipboard::Mode mode) {
        if (mode == QClipboard::Clipboard) {
            Q_EMIT changed();
        }
    });
}

void LinkedClipboard::exportOn(QDBusConnection bus)
{
    bus.registerObject(objectPath, this, QDBusConnection::ExportAdaptors);
}

bool LinkedClipboard::holds(const QMimeData *data) const
{
    return data && m_put && data == m_put;
}

QByteArray LinkedClipboard::current(QString *from) const
{
    from->clear();
    const QMimeData *data = onClipboard();
    if (!data) {
        return {};
    }
    if (holds(data)) {
        *from = QStringLiteral("device");
        return {};
    }
    // The mark alone is enough, whatever its value or if it cannot be read.
    if (!fromAnotherProgram(data) || data->hasFormat(hint) || !data->hasText()) {
        return {};
    }
    const QList<QUrl> urls = data->urls();
    if (std::any_of(urls.cbegin(), urls.cend(), [](const QUrl &url) {
            return url.isLocalFile();
        })) {
        return {};
    }
    const QByteArray text = data->text().toUtf8();
    if (text.isEmpty() || text.size() > MaxBytes || m_wiper->isSecret(QCryptographicHash::hash(text, QCryptographicHash::Sha256))) {
        return {};
    }
    *from = QStringLiteral("app");
    return text;
}

bool LinkedClipboard::set(const QByteArray &text, bool secret)
{
    if (text.isEmpty() || text.size() > MaxBytes) {
        return false;
    }
    auto *mime = new QMimeData;
    mime->setText(QString::fromUtf8(text));
    if (secret) {
        mime->setData(hint, QByteArrayLiteral("secret"));
        m_forget.start();
    } else {
        m_forget.stop();
    }
    m_put = mime;
    KSystemClipboard::instance()->setMimeData(mime, QClipboard::Clipboard);
    return true;
}

#include "linkedclipboard.moc"
