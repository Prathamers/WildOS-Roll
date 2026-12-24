#include "taskbarstyle.h"

#include <QStandardPaths>
#include <QFile>
#include <KConfigGroup>
#include <KSharedConfig>

#include <QEasingCurve>
#include <QQuickWindow>

#include <algorithm>
#include <cmath>

namespace
{
constexpr int sizes[] = {TaskbarStyle::Small, TaskbarStyle::Standard, TaskbarStyle::Large};

// One of the three sizes, or a height the edge was dragged to.
int validSize(int size)
{
    return size > 0 ? std::clamp(size, int(TaskbarStyle::Small), int(TaskbarStyle::Largest)) : int(TaskbarStyle::Standard);
}
}

// Every panel and widget in plasmashell shares one, so they all move
// together; each QML engine would otherwise make its own.
TaskbarStyle *TaskbarStyle::create(QQmlEngine *, QJSEngine *)
{
    static TaskbarStyle *shared = nullptr;
    if (!shared) {
        shared = new TaskbarStyle;
        QJSEngine::setObjectOwnership(shared, QJSEngine::CppOwnership);
    }
    return shared;
}

TaskbarStyle::TaskbarStyle(QObject *parent)
    : QObject(parent)
    , m_watcher(KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("wildosrc"))))
{
    // Wild OS's one ease out, cubic-bezier(.22, 1, .3, 1), as WildOS.UI's
    // Style.easeOut: quick, then landing without passing the new size.
    QEasingCurve curve(QEasingCurve::BezierSpline);
    curve.addCubicBezierSegment(QPointF(0.22, 1.0), QPointF(0.3, 1.0), QPointF(1.0, 1.0));
    m_motion.setEasingCurve(curve);
    m_motion.setDuration(260);
    connect(&m_motion, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        setHeight(value.toReal());
    });

    connect(m_watcher.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == QLatin1String("Taskbar")) {
            read();
        }
    });
    read();
}

// The option is the user timer that does the compressing, so it is on
// exactly when that timer is enabled.
bool TaskbarStyle::saveMemory() const
{
    return QFile::exists(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                         + QStringLiteral("/systemd/user/timers.target.wants/wildos-save-memory.timer"));
}

void TaskbarStyle::read()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    config->reparseConfiguration();
    const KConfigGroup taskbar = config->group(QStringLiteral("Taskbar"));
    const bool floating = taskbar.readEntry("Style") == QLatin1String("floating");
    if (floating != m_floating) {
        m_floating = floating;
        Q_EMIT floatingChanged();
    }
    const bool showDesktop = taskbar.readEntry("ShowDesktop", true);
    const bool peek = taskbar.readEntry("PeekDesktop", false);
    if (showDesktop != m_showDesktop || peek != m_peek) {
        m_showDesktop = showDesktop;
        m_peek = peek;
        Q_EMIT showDesktopChanged();
    }
    const bool seconds = taskbar.readEntry("ClockSeconds", false);
    const bool longDate = taskbar.readEntry("ClockLongDate", false);
    const bool battery = taskbar.readEntry("BatteryPercent", false);
    const bool input = taskbar.readEntry("InputIndicator", false);
    const bool taskView = taskbar.readEntry("TaskView", true);
    QString search = taskbar.readEntry("Search", QStringLiteral("off"));
    if (search != QLatin1String("icon") && search != QLatin1String("box")) {
        search = QStringLiteral("off");
    }
    const bool appsDivider = taskbar.readEntry("AppsDivider", true);
    const bool securityIcon = taskbar.readEntry("SecurityIcon", true);
    const bool updatesIcon = taskbar.readEntry("UpdatesIcon", true);
    const bool phoneIcon = taskbar.readEntry("PhoneIcon", true);
    const bool arrangeIcon = taskbar.readEntry("ArrangeIcon", true);
    if (seconds != m_clockSeconds || longDate != m_clockLongDate || battery != m_batteryPercent || input != m_inputIndicator
        || taskView != m_taskView || search != m_search || appsDivider != m_appsDivider || securityIcon != m_securityIcon
        || updatesIcon != m_updatesIcon || phoneIcon != m_phoneIcon || arrangeIcon != m_arrangeIcon) {
        m_clockSeconds = seconds;
        m_clockLongDate = longDate;
        m_batteryPercent = battery;
        m_inputIndicator = input;
        m_taskView = taskView;
        m_search = search;
        m_appsDivider = appsDivider;
        m_securityIcon = securityIcon;
        m_updatesIcon = updatesIcon;
        m_phoneIcon = phoneIcon;
        m_arrangeIcon = arrangeIcon;
        Q_EMIT itemsChanged();
    }
    const bool endTask = taskbar.readEntry("EndTask", false);
    if (endTask != m_endTask) {
        m_endTask = endTask;
        Q_EMIT endTaskChanged();
    }
    static const QStringList edges = {QStringLiteral("bottom"), QStringLiteral("top"), QStringLiteral("left"), QStringLiteral("right")};
    QString edge = taskbar.readEntry("Position", QStringLiteral("bottom"));
    if (!edges.contains(edge)) {
        edge = QStringLiteral("bottom");
    }
    if (edge != m_edge) {
        m_edge = edge;
        Q_EMIT edgeChanged();
    }
    const int size = validSize(taskbar.readEntry("Size", int(Standard)));
    const bool dragEdge = taskbar.readEntry("EdgeResize", true);
    const bool shrink = taskbar.readEntry("ShrinkWhenFull", false);
    const bool first = !m_loaded;
    m_loaded = true;
    if (size != m_size || dragEdge != m_edgeResize || shrink != m_shrinkWhenFull) {
        m_size = size;
        m_edgeResize = dragEdge;
        m_shrinkWhenFull = shrink;
        Q_EMIT sizeChanged();
    }
    if (first) {
        // At start-up the bar is simply at its size.
        m_shown = m_size;
        setHeight(m_size);
    }
    updateShown();
}

void TaskbarStyle::setHeight(qreal height)
{
    if (!qFuzzyCompare(height, m_height)) {
        m_height = height;
        Q_EMIT heightChanged();
    }
}

void TaskbarStyle::moveTo(int size)
{
    if (m_dragging) {
        return;
    }
    m_motion.stop();
    if (qFuzzyCompare(m_height, qreal(size))) {
        return;
    }
    m_motion.setStartValue(m_height);
    m_motion.setEndValue(qreal(size));
    m_motion.start();
}

// The size the bar is at: the chosen one, or smaller while its apps don't
// fit and ShrinkWhenFull is on. It goes back up only once the apps would
// fit with a little room to spare, so it doesn't flick between two sizes.
void TaskbarStyle::updateShown()
{
    int shown = m_size;
    if (m_shrinkWhenFull) {
        qreal need = 0;
        for (const qreal n : std::as_const(m_crowding)) {
            need = std::max(need, n);
        }
        // The chosen size first, then each of the three below it.
        QList<int> candidates = {m_size};
        for (int i = int(std::size(sizes)) - 1; i >= 0; --i) {
            if (sizes[i] < m_size) {
                candidates.append(sizes[i]);
            }
        }
        for (const int candidate : std::as_const(candidates)) {
            shown = candidate;
            const qreal slack = candidate > m_shown ? 0.92 : 1.0;
            if (need * candidate / Standard <= slack) {
                break;
            }
        }
    }
    if (shown != m_shown) {
        m_shown = shown;
        Q_EMIT sizeChanged();
    }
    moveTo(m_shown);
}

void TaskbarStyle::setSize(int size)
{
    size = validSize(size);
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    KConfigGroup taskbar = config->group(QStringLiteral("Taskbar"));
    if (taskbar.readEntry("Size", int(Standard)) == size && size == m_size) {
        updateShown();
        return;
    }
    taskbar.writeEntry("Size", size, KConfig::Notify);
    config->sync();
    read();
}

void TaskbarStyle::startDrag()
{
    m_motion.stop();
    if (!m_dragging) {
        m_dragging = true;
        Q_EMIT draggingChanged();
    }
}

void TaskbarStyle::dragTo(qreal height)
{
    if (m_dragging) {
        setHeight(std::clamp(std::round(height), qreal(Small), qreal(Largest)));
    }
}

void TaskbarStyle::endDrag()
{
    if (!m_dragging) {
        return;
    }
    m_dragging = false;
    Q_EMIT draggingChanged();
    const int size = int(std::lround(m_height));
    // A drag picks a size outright, so the bar shows it even if its apps
    // would have it smaller.
    m_crowding.clear();
    setSize(size);
    moveTo(m_shown);
}

void TaskbarStyle::setEdge(const QString &edge)
{
    static const QStringList edges = {QStringLiteral("bottom"), QStringLiteral("top"), QStringLiteral("left"), QStringLiteral("right")};
    if (!edges.contains(edge)) {
        return;
    }
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    config->group(QStringLiteral("Taskbar")).writeEntry("Position", edge, KConfig::Notify);
    config->sync();
    read();
}

QPointF TaskbarStyle::popupPosition(QQuickItem *item, qreal width, qreal height, qreal localX, qreal localY) const
{
    if (!item || !item->window()) {
        return QPointF(localX, localY);
    }
    const QPointF scene = item->mapToScene(QPointF(0, 0));
    const qreal windowWidth = item->window()->width();
    const qreal windowHeight = item->window()->height();
    constexpr qreal gap = 12;
    constexpr qreal margin = 8;
    // Along the bar: centred on the point, kept inside the screen, which
    // the bar's window spans.
    const auto along = [](qreal centre, qreal size, qreal start, qreal length) {
        return std::clamp(centre - size / 2, start + margin, std::max(start + margin, start + length - size - margin));
    };
    if (m_edge == QLatin1String("left")) {
        return QPointF(windowWidth - scene.x() + gap, along(localY, height, -scene.y(), windowHeight));
    }
    if (m_edge == QLatin1String("right")) {
        return QPointF(-scene.x() - gap - width, along(localY, height, -scene.y(), windowHeight));
    }
    if (m_edge == QLatin1String("top")) {
        return QPointF(along(localX, width, -scene.x(), windowWidth), windowHeight - scene.y() + gap);
    }
    return QPointF(along(localX, width, -scene.x(), windowWidth), -scene.y() - gap - height);
}

QString TaskbarStyle::sizeName(int size) const
{
    switch (size) {
    case Small:
        return tr("Small");
    case Large:
        return tr("Large");
    default:
        return tr("Standard");
    }
}

void TaskbarStyle::reportCrowding(QObject *reporter, qreal needAtStandard)
{
    if (!reporter) {
        return;
    }
    if (!m_crowding.contains(reporter)) {
        connect(reporter, &QObject::destroyed, this, [this, reporter] {
            m_crowding.remove(reporter);
            updateShown();
        });
    }
    const qreal old = m_crowding.value(reporter, -1);
    if (std::abs(old - needAtStandard) < 0.005) {
        return;
    }
    m_crowding.insert(reporter, needAtStandard);
    if (m_shrinkWhenFull && !m_dragging) {
        updateShown();
    }
}
