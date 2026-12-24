#pragma once

#include <KConfigWatcher>

#include <QHash>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QVariantAnimation>

// The taskbar style chosen in Settings > Personalisation: docked along the
// bottom of the screen (the default, as Windows does it) or floating glass
// panels. Settings writes wildosrc [Taskbar] Style; the panel follows the
// change straight away. The same group holds the show desktop sliver at the
// bar's right end (ShowDesktop) and whether hovering it peeks (PeekDesktop),
// the clock and battery choices (ClockSeconds, ClockLongDate,
// BatteryPercent), the input indicator (InputIndicator, off unless turned
// on, as it is an option on Windows 11 too), the Task view button and the
// line between it and the apps (TaskView, AppsDivider, both on unless turned
// off, as Windows 11 lets Task view be hidden), the built-in corner icons
// (SecurityIcon, UpdatesIcon, PhoneIcon, ArrangeIcon, all on unless turned
// off, as Windows 11 lets its own corner icons be hidden), and whether an
// app's taskbar menu offers End task
// (EndTask, off by default as on Windows 11, where it sits in the developer
// settings: ending an app loses whatever it had unsaved).
//
// Position is the screen edge the taskbar sits on: bottom (the default),
// top, left or right (edge). On the left or right (vertical) it is a narrow
// rail of icons whose width is the size; popupPosition places a menu or
// flyout beside the bar, or above it, level with what was clicked.
class TaskbarStyle : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool floating READ floating NOTIFY floatingChanged)
    Q_PROPERTY(bool showDesktop READ showDesktop NOTIFY showDesktopChanged)
    Q_PROPERTY(bool peek READ peek NOTIFY showDesktopChanged)
    Q_PROPERTY(bool clockSeconds READ clockSeconds NOTIFY itemsChanged)
    Q_PROPERTY(bool clockLongDate READ clockLongDate NOTIFY itemsChanged)
    Q_PROPERTY(bool batteryPercent READ batteryPercent NOTIFY itemsChanged)
    Q_PROPERTY(bool inputIndicator READ inputIndicator NOTIFY itemsChanged)
    Q_PROPERTY(bool taskView READ taskView NOTIFY itemsChanged)
    // Search beside Start: "off", "icon" or "box".
    Q_PROPERTY(QString search READ search NOTIFY itemsChanged)
    Q_PROPERTY(bool appsDivider READ appsDivider NOTIFY itemsChanged)
    Q_PROPERTY(bool securityIcon READ securityIcon NOTIFY itemsChanged)
    Q_PROPERTY(bool updatesIcon READ updatesIcon NOTIFY itemsChanged)
    Q_PROPERTY(bool phoneIcon READ phoneIcon NOTIFY itemsChanged)
    Q_PROPERTY(bool arrangeIcon READ arrangeIcon NOTIFY itemsChanged)
    Q_PROPERTY(bool endTask READ endTask NOTIFY endTaskChanged)
    Q_PROPERTY(int size READ size NOTIFY sizeChanged)
    Q_PROPERTY(int shownSize READ shownSize NOTIFY sizeChanged)
    Q_PROPERTY(qreal height READ height NOTIFY heightChanged)
    Q_PROPERTY(qreal scale READ scale NOTIFY heightChanged)
    Q_PROPERTY(bool small READ small NOTIFY heightChanged)
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)
    Q_PROPERTY(bool edgeResize READ edgeResize NOTIFY sizeChanged)
    Q_PROPERTY(bool shrinkWhenFull READ shrinkWhenFull NOTIFY sizeChanged)
    Q_PROPERTY(QString edge READ edge NOTIFY edgeChanged)
    Q_PROPERTY(bool vertical READ vertical NOTIFY edgeChanged)
    // Settings > Power > Memory is on Save memory. Read once, as the
    // taskbar loads: what it changes is how the taskbar starts.
    Q_PROPERTY(bool saveMemory READ saveMemory CONSTANT)

public:
    explicit TaskbarStyle(QObject *parent = nullptr);
    static TaskbarStyle *create(QQmlEngine *, QJSEngine *);

    static constexpr int Small = 40;
    static constexpr int Standard = 52;
    static constexpr int Large = 64;
    // Dragging the edge picks any whole px from Small up to Largest.
    static constexpr int Largest = 2 * Standard;

    bool saveMemory() const;
    bool floating() const { return m_floating; }
    bool showDesktop() const { return m_showDesktop; }
    bool peek() const { return m_peek; }
    bool clockSeconds() const { return m_clockSeconds; }
    bool clockLongDate() const { return m_clockLongDate; }
    bool batteryPercent() const { return m_batteryPercent; }
    bool inputIndicator() const { return m_inputIndicator; }
    bool taskView() const { return m_taskView; }
    QString search() const { return m_search; }
    bool appsDivider() const { return m_appsDivider; }
    bool securityIcon() const { return m_securityIcon; }
    bool updatesIcon() const { return m_updatesIcon; }
    bool phoneIcon() const { return m_phoneIcon; }
    bool arrangeIcon() const { return m_arrangeIcon; }
    bool endTask() const { return m_endTask; }
    int size() const { return m_size; }
    int shownSize() const { return m_shown; }
    qreal height() const { return m_height; }
    qreal scale() const { return m_height / Standard; }
    bool small() const { return m_height < 46; }
    bool dragging() const { return m_dragging; }
    bool edgeResize() const { return m_edgeResize; }
    bool shrinkWhenFull() const { return m_shrinkWhenFull; }
    QString edge() const { return m_edge; }
    bool vertical() const { return m_edge == QLatin1String("left") || m_edge == QLatin1String("right"); }

    // Saves the edge; every taskbar moves to it.
    Q_INVOKABLE void setEdge(const QString &edge);
    // Where a popup width by height should go, in item's coordinates, for
    // something at (localX, localY) in item: 12 px above the bar (below it
    // at the top), or 12 px beside it on the left or right, centred on that
    // point along the bar and kept 8 px inside the screen. For popups made
    // as windows of their own (popupType Window) that take x and y relative
    // to their parent item.
    Q_INVOKABLE QPointF popupPosition(QQuickItem *item, qreal width, qreal height, qreal localX, qreal localY) const;

    // Saves the size (one of the three, or what the edge was dragged to)
    // and moves the bar to it.
    Q_INVOKABLE void setSize(int size);
    // The edge drag: the bar follows height, in whole px from Small to
    // Largest, and the height it ends at is saved as the size.
    Q_INVOKABLE void startDrag();
    Q_INVOKABLE void dragTo(qreal height);
    Q_INVOKABLE void endDrag();
    Q_INVOKABLE QString sizeName(int size) const;
    // Each taskbar's apps say how much room they need, as a share of the
    // room they have, drawn at Standard. With ShrinkWhenFull on, the bar
    // drops a size while any of them would not fit at the chosen one.
    Q_INVOKABLE void reportCrowding(QObject *reporter, qreal needAtStandard);

Q_SIGNALS:
    void floatingChanged();
    void showDesktopChanged();
    void itemsChanged();
    void endTaskChanged();
    void sizeChanged();
    void heightChanged();
    void draggingChanged();
    void edgeChanged();

private:
    void read();
    void updateShown();
    void moveTo(int size);
    void setHeight(qreal height);

    KConfigWatcher::Ptr m_watcher;
    bool m_floating = false;
    bool m_showDesktop = true;
    bool m_peek = false;
    bool m_clockSeconds = false;
    bool m_clockLongDate = false;
    bool m_batteryPercent = false;
    bool m_inputIndicator = false;
    bool m_taskView = true;
    QString m_search = QStringLiteral("off");
    bool m_appsDivider = true;
    bool m_securityIcon = true;
    bool m_updatesIcon = true;
    bool m_phoneIcon = true;
    bool m_arrangeIcon = true;
    bool m_endTask = false;
    int m_size = Standard;
    int m_shown = Standard;
    qreal m_height = Standard;
    bool m_dragging = false;
    bool m_loaded = false;
    bool m_edgeResize = true;
    bool m_shrinkWhenFull = false;
    QString m_edge = QStringLiteral("bottom");
    QVariantAnimation m_motion;
    QHash<QObject *, qreal> m_crowding;
};
