#include "nowebloads.h"
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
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
