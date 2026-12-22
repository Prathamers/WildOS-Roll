#include "middleclick.h"

#include "itemsunder.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusServiceWatcher>
#include <QEvent>
#include <QGuiApplication>

#include <optional>

namespace
{

const QString service = QStringLiteral("org.wildos.Autoscroll");
const QString path = QStringLiteral("/org/wildos/Autoscroll");

// What the item does with a middle click, nothing if the click goes on to
// what is under it.
std::optional<MiddleClick::Answer> wants(QQuickItem *item)
{
    // Pointer handlers sit among the item's children as plain objects.
    bool handlers = false;
    for (QObject *child : item->children()) {
        handlers = handlers || child->inherits("QQuickPointerHandler");
        const bool drag = child->inherits("QQuickDragHandler") || child->inherits("QQuickPointHandler");
        if ((drag || child->inherits("QQuickTapHandler")) && child->property("enabled").toBool()
            && (child->property("acceptedButtons").toInt() & Qt::MiddleButton)) {
            return drag ? MiddleClick::Button : MiddleClick::Click;
        }
    }
    // A text field would paste and a page of web content has its own ideas,
    // but autoscroll has always gone first there. A pane only keeps clicks
    // from what is under it.
    for (const char *type : {"QQuickTextInput", "QQuickTextEdit", "QQuickWebEngineView", "QQuickPane"}) {
        if (item->inherits(type)) {
            return MiddleClick::Scroll;
        }
    }
    if (item->inherits("QQuickMouseArea")) {
        // Its own switch leaves the item itself enabled.
        const bool takes = item->property("enabled").toBool() && (item->property("acceptedButtons").toInt() & Qt::MiddleButton);
        return takes ? std::optional(MiddleClick::Click) : std::nullopt;
    }
    // Qt has an item with any pointer handler accept every button, and sorts
    // them out later. The layer pop-ups live in accepts them too, and lies
    // over the whole window for a mere tooltip.
    if (!(item->acceptedMouseButtons() & Qt::MiddleButton) || handlers || item->inherits("QQuickOverlay")) {
        return {};
    }
    return MiddleClick::Button;
}

void installMiddleClick()
{
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        return;
    }
    // Its windows are the desktop and the taskbar, which autoscroll leaves
    // alone.
    if (QCoreApplication::applicationName() == QLatin1String("plasmashell")) {
        return;
    }
    // QML loads this library on its loading thread; the filter belongs to
    // the app's own thread, where the events are.
    QCoreApplication *app = QCoreApplication::instance();
    QMetaObject::invokeMethod(
        app,
        [app] {
            app->installEventFilter(new MiddleClick(app));
        },
        Qt::QueuedConnection);
}

}

Q_COREAPP_STARTUP_FUNCTION(installMiddleClick)

MiddleClick::MiddleClick(QObject *parent)
    : QObject(parent)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.registerObject(path, this, QDBusConnection::ExportAllSlots)) {
        return;
    }
    // KWin can start after the app, or again.
    auto *watcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForRegistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &MiddleClick::announce);
    announce();
}

void MiddleClick::announce()
{
    QDBusMessage call = QDBusMessage::createMethodCall(service, path, service, QStringLiteral("AskApp"));
    call.setArguments({uint(QCoreApplication::applicationPid())});
    call.setAutoStartService(false);
    QDBusConnection::sessionBus().call(call, QDBus::NoBlock);
}

bool MiddleClick::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Enter && watched->isWindowType()) {
        m_window = static_cast<QWindow *>(watched);
    }
    return false;
}

int MiddleClick::WantsMiddleClick(double x, double y) const
{
    auto *window = qobject_cast<QQuickWindow *>(m_window.data());
    if (!window) {
        return Scroll;
    }
    for (QQuickItem *item : itemsUnder(window, QPointF(x, y))) {
        if (const auto answer = wants(item)) {
            return *answer;
        }
    }
    return Scroll;
}
