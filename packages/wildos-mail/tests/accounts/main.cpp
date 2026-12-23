#include <QApplication>
#include <QClipboard>
#include <QImage>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTranslator>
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

class Setup : public QObject
{
    Q_OBJECT

public Q_SLOTS:
    void qmlEngineAvailable(QQmlEngine *engine)
    {
        engine->rootContext()->setContextProperty(QStringLiteral("ClipboardTest"), new ClipboardTest(engine));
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
