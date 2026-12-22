#include <QApplication>
#include <QTranslator>
#include <QtQuickTest/quicktest.h>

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
    return quick_test_main(argc, argv, "accounts", nullptr);
}
