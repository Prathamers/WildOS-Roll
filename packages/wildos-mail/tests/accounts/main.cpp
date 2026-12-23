#include "nowebloads.h"
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include "dataservice.h"

#include <QDirIterator>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFile>
#include <QImage>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTranslator>
#include <QUrl>
#include <QtQuickTest/quicktest.h>

// Puts things on the clipboard for the tests, as a screenshot or Copy would.
class ClipboardTest : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    Q_INVOKABLE void putPicture(int width, int height)
    {
        QImage image(width, height, QImage::Format_RGB32);
        image.fill(Qt::red);
        QGuiApplication::clipboard()->setImage(image);
    }
    // What the passphrase prompt of the encryption tests answers.
    Q_INVOKABLE void writeFile(const QString &path, const QString &words)
    {
        QFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(words.toUtf8());
        }
    }
    Q_INVOKABLE void putWords(const QString &words)
    {
        QGuiApplication::clipboard()->setText(words);
    }
};

// Takes the links Mail would hand to the browser.
class BrowserTest : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList opened MEMBER m_opened NOTIFY openedChanged)

public:
    explicit BrowserTest(QObject *parent = nullptr)
        : QObject(parent)
    {
        QDesktopServices::setUrlHandler(QStringLiteral("http"), this, "open");
        QDesktopServices::setUrlHandler(QStringLiteral("https"), this, "open");
    }

public Q_SLOTS:
    void open(const QUrl &url)
    {
        m_opened << url.toString();
        Q_EMIT openedChanged();
    }

Q_SIGNALS:
    void openedChanged();

private:
    QStringList m_opened;
};

class FileTest : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    Q_INVOKABLE bool write(const QString &path, const QString &words)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(words.toUtf8()) >= 0;
    }
};

// Stands in for the desktop's notifications, on a connection of its own as
// the real one is, and calls Mail's data service as another program would.
class DesktopTest : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")
    Q_PROPERTY(QStringList shown MEMBER m_shown NOTIFY changed)
    Q_PROPERTY(QString answer MEMBER m_answer NOTIFY changed)

public:
    explicit DesktopTest(QObject *parent)
        : QObject(parent)
        , m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("desktop")))
    {
    }
    Q_INVOKABLE void start()
    {
        m_bus.registerObject(QStringLiteral("/org/freedesktop/Notifications"), this, QDBusConnection::ExportScriptableContents);
        m_bus.registerService(QStringLiteral("org.freedesktop.Notifications"));
        (new DataService(this))->publish(false);
    }
    Q_INVOKABLE QString find(const QString &folder, const QString &name)
    {
        QDirIterator all(folder, {name}, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        return all.hasNext() ? all.next() : QString();
    }
    Q_INVOKABLE bool rename(const QString &from, const QString &to)
    {
        return QFile::rename(from, to);
    }
    Q_INVOKABLE void reply(uint id, const QString &words)
    {
        Q_EMIT NotificationReplied(id, words);
    }
    Q_INVOKABLE void call(const QString &method, const QString &json)
    {
        m_answer.clear();
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.wildos.Mail.Data"), QStringLiteral("/Data"), QStringLiteral("org.wildos.Mail.Data"), QStringLiteral("Call"));
        message << method << json;
        auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(message, 60000), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher]() {
            const QDBusPendingReply<QString> reply = *watcher;
            m_answer = reply.isError() ? QStringLiteral("error: ") + reply.error().message() : reply.value();
            Q_EMIT changed();
            watcher->deleteLater();
        });
    }

public Q_SLOTS:
    Q_SCRIPTABLE uint Notify(const QString &, uint, const QString &, const QString &title, const QString &body, const QStringList &, const QVariantMap &, int)
    {
        m_shown.append(title + QLatin1Char('|') + body);
        Q_EMIT changed();
        return uint(m_shown.size());
    }

Q_SIGNALS:
    Q_SCRIPTABLE void NotificationReplied(uint id, const QString &text);
    void changed();

private:
    QDBusConnection m_bus;
    QStringList m_shown;
    QString m_answer;
};

class Setup : public QObject
{
    Q_OBJECT

public Q_SLOTS:
    void qmlEngineAvailable(QQmlEngine *engine)
    {
        if (!qEnvironmentVariableIsSet("MAIL_TEST_WEB")) {
            NoWebLoads::guard(engine);
        }
        engine->rootContext()->setContextProperty(QStringLiteral("ClipboardTest"), new ClipboardTest(engine));
        engine->rootContext()->setContextProperty(QStringLiteral("BrowserTest"), new BrowserTest(engine));
        engine->rootContext()->setContextProperty(QStringLiteral("FileTest"), new FileTest(engine));
        engine->rootContext()->setContextProperty(QStringLiteral("DesktopTest"), new DesktopTest(engine));
    }
};

// Runs the tst_*.qml files named by -input with everything Mail registers.
int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("wildos-mail"));
    app.setOrganizationDomain(QStringLiteral("wildos.io"));
    app.setDesktopFileName(QStringLiteral("org.wildos.mail"));
    QTranslator translator;
    const QString words = qEnvironmentVariable("MAIL_TEST_WORDS");
    if (!words.isEmpty() && translator.load(words)) {
        app.installTranslator(&translator);
    }
    Setup setup;
    return quick_test_main_with_setup(argc, argv, "accounts", nullptr, &setup);
}

#include "main.moc"
