#include "clipboardcore.h"
#include "linkedclipboard.h"
#include "panelapp.h"

#include <KDBusService>

#include <QApplication>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QQuickWindow>

// The clipboard on its own. In a Wild OS session wildos-session runs it as
// a part and owns org.wildos.clipboard, so this hands its arguments (Win+V,
// Win+full stop, --clear) to that one through KDBusService and ends.
int main(int argc, char *argv[])
{
    // The history model comes from Plasma's clipboard module, a widgets-era
    // library that wants a QApplication.
    QApplication app(argc, argv);
    app.setOrganizationDomain(QStringLiteral("wildos.org"));
    app.setApplicationName(QStringLiteral("clipboard"));
    app.setApplicationDisplayName(QStringLiteral("Clipboard and emoji"));
    app.setDesktopFileName(QStringLiteral("org.wildos.clipboard"));
    app.setQuitOnLastWindowClosed(false);
    // It decides itself when to end; finished background jobs (previews,
    // share plugins) must not end it while it waits hidden.
    app.setQuitLockEnabled(false);
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QQuickWindow::setDefaultAlphaBuffer(true);

    KDBusService service(KDBusService::Unique);

    // The one instance, which D-Bus activation also reaches.
    QQmlEngine engine;
    ClipboardCore core;
    QObject::connect(&service, &KDBusService::activateRequested, core.panel(), [&core](const QStringList &arguments, const QString &) {
        core.panel()->handle(arguments);
    });
    if (!core.load(&engine)) {
        return 1;
    }
    core.linked()->exportOn(QDBusConnection::sessionBus());
    core.panel()->handle(app.arguments());
    return app.exec();
}
