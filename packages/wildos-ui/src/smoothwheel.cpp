// Smooth mouse-wheel scrolling in every Wild OS app, as Windows has it.
//
// Qt Quick moves a list a whole step at each notch of a mouse wheel. Here a
// notch on a wheel (not a touchpad, which already scrolls smoothly) over a
// list or page that can scroll that way is eased there instead, in the time
// Windows takes, and notches that come quickly add up. Anything that does
// its own thing with the wheel is left alone: a slider, a combo box, a web
// view, a WheelHandler or a MouseArea with onWheel, and the wheel with Ctrl
// or Shift held, which apps use for zoom and sideways scrolling. Text and
// text being edited take no wheel of their own, so the page under them
// scrolls the same eased way as the rest of it. A list at its end lets the
// wheel go on to the page around it, as before.
//
// A touchpad moves the list with the fingers, as before, but nothing on
// Wayland carries the movement on once they lift, and Qt Quick stops dead.
// A Precision touchpad on Windows glides on; so here a flick that is still
// moving when the fingers lift glides on and slows to a stop (exponential
// decay, never past the end), and touching the touchpad again, a click or
// a key stops it.
//
// Installed once per app by WildOS.UI, which every Wild OS app loads.

#include <QCoreApplication>
#include <algorithm>
#include <cmath>
#include <QEasingCurve>
#include <QGuiApplication>
#include <QHash>
#include <QList>
#include <QMetaMethod>
#include <QPointer>
#include <QPointF>
#include <QPropertyAnimation>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStyleHints>
#include <QTimer>
#include <QVariantAnimation>
#include <QWheelEvent>

#include "itemsunder.h"

namespace
{

// Windows scrolls three lines a notch, about 100 px of a list.
constexpr qreal pixelsPerLine = 33;
constexpr int duration = 220;

// The touchpad glide. Its speed is read from the movement over the last
// tenth of a second before the fingers lifted; slower than minimumSpeed
// (px/s) it does not glide. It then slows by a factor of e every tau
// seconds, the decay iOS and Chromium use, and is cut off below
// stopSpeed or after maximumGlide ms.
constexpr qint64 speedWindow = 100;
constexpr qint64 stillTime = 60;
constexpr qreal minimumSpeed = 250;
constexpr qreal stopSpeed = 20;
constexpr qreal tau = 0.325;
constexpr int maximumGlide = 2500;

// QObject keeps isSignalConnected to itself and its subclasses; MouseArea
// asks the same question before it takes the wheel.
struct SignalPeek : QObject {
    using QObject::isSignalConnected;
};

bool wheelConnected(QObject *object)
{
    const QMetaObject *meta = object->metaObject();
    const int index = meta->indexOfSignal("wheel(QQuickWheelEvent*)");
    return index >= 0 && static_cast<SignalPeek *>(object)->isSignalConnected(meta->method(index));
}

// Something between the pointer and the list that wants the wheel itself.
bool takesWheel(QQuickItem *item, Qt::KeyboardModifiers modifiers)
{
    for (const char *type : {"QQuickSlider", "QQuickRangeSlider", "QQuickDial", "QQuickSpinBox", "QQuickComboBox",
                             "QQuickTumbler", "QQuickWebEngineView"}) {
        if (item->inherits(type)) {
            return true;
        }
    }
    if (item->inherits("QQuickMouseArea") && item->isEnabled() && wheelConnected(item)) {
        return true;
    }
    // Pointer handlers sit among the item's children as plain objects.
    for (QObject *child : item->children()) {
        if (!child->inherits("QQuickWheelHandler") || !child->property("enabled").toBool()) {
            continue;
        }
        const auto wanted = Qt::KeyboardModifiers(child->property("acceptedModifiers").toInt());
        // Qt::KeyboardModifierMask means any modifiers at all.
        if (wanted == Qt::KeyboardModifierMask || wanted == modifiers) {
            return true;
        }
    }
    return false;
}

// The range contentY can take, false when there is nothing to scroll.
bool verticalRange(QQuickItem *flickable, qreal *top, qreal *bottom)
{
    const qreal height = flickable->height();
    const qreal contentHeight = flickable->property("contentHeight").toReal();
    *top = flickable->property("originY").toReal() - flickable->property("topMargin").toReal();
    *bottom = flickable->property("originY").toReal() + contentHeight + flickable->property("bottomMargin").toReal() - height;
    // Flickable.HorizontalFlick only.
    return *bottom > *top && flickable->property("flickableDirection").toInt() != 1;
}

class SmoothWheel : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::TouchBegin:
        case QEvent::TabletPress:
        case QEvent::KeyPress:
            stopGlide();
            return false;
        case QEvent::Wheel:
            break;
        default:
            return false;
        }
        auto *window = qobject_cast<QQuickWindow *>(watched);
        if (!window) {
            return false;
        }
        auto *wheel = static_cast<QWheelEvent *>(event);
        // Fingers moving slowly move less than a pixel between events, and
        // Wayland sends those with no pixels, only an angle. Qt Quick takes
        // such an event for a mouse wheel and flicks the list on from it;
        // the next event, with pixels again, drags the list back to the
        // fingers, and a flick that reached the end also forgets where the
        // drag was, so the page jumped back to where the fingers first
        // touched (#246). The part of a pixel is not lost: Wayland carries
        // it into the next event's pixels, so these are dropped.
        if (wheel->phase() == Qt::ScrollUpdate && wheel->pixelDelta().isNull() && !wheel->angleDelta().isNull()
            && wheel->source() != Qt::MouseEventNotSynthesized) {
            return true;
        }
        // A touchpad sends pixels and phases and already moves smoothly.
        if (!wheel->pixelDelta().isNull() || wheel->phase() != Qt::NoScrollPhase) {
            touchpad(window, wheel);
            return false;
        }
        stopGlide();
        if (wheel->modifiers() != Qt::NoModifier || wheel->angleDelta().y() == 0 || wheel->angleDelta().x() != 0) {
            return false;
        }
        const QPointF scenePos = wheel->position();
        const qreal step = -wheel->angleDelta().y() / 120.0 * QGuiApplication::styleHints()->wheelScrollLines() * pixelsPerLine;
        for (QQuickItem *item : itemsUnder(window, scenePos)) {
            if (takesWheel(item, wheel->modifiers())) {
                return false;
            }
            if (item->inherits("QQuickFlickable") && item->property("interactive").toBool() && scroll(item, step)) {
                return true;
            }
        }
        return false;
    }

private:
    // Glides the list on from contentY at speed (px/s, contentY's way),
    // slowing exponentially.
    void glide(QQuickItem *flickable, qreal speed)
    {
        stopGlide();
        qreal top = 0;
        qreal bottom = 0;
        if (!verticalRange(flickable, &top, &bottom) || std::abs(speed) < minimumSpeed) {
            return;
        }
        const qreal start = flickable->property("contentY").toReal();
        if ((speed > 0 && start >= bottom - 0.5) || (speed < 0 && start <= top + 0.5)) {
            return;
        }
        const int length = std::min(maximumGlide, int(std::ceil(1000.0 * tau * std::log(std::abs(speed) / stopSpeed))));
        auto *animation = new QVariantAnimation(flickable);
        animation->setStartValue(0.0);
        animation->setEndValue(qreal(length));
        animation->setDuration(length);
        QPointer<QQuickItem> target(flickable);
        connect(animation, &QVariantAnimation::valueChanged, animation, [this, animation, target, start, speed](const QVariant &value) {
            if (!target) {
                animation->stop();
                return;
            }
            const qreal t = value.toReal() / 1000.0;
            qreal low = 0;
            qreal high = 0;
            if (!verticalRange(target, &low, &high)) {
                animation->stop();
                return;
            }
            const qreal wanted = start + speed * tau * (1.0 - std::exp(-t / tau));
            const qreal y = std::clamp(wanted, low, std::max(low, high));
            target->setProperty("contentY", y);
            // At the end it stops there, with no bounce past it.
            if (y != wanted) {
                animation->stop();
            }
        });
        m_glide = animation;
        animation->start(QAbstractAnimation::DeleteWhenStopped);
    }

    void stopGlide()
    {
        if (m_glide) {
            m_glide->stop();
        }
    }

    // contentY's speed (px/s) from the touchpad's last movements up to
    // `at` (ms), 0 if the fingers had come to rest before lifting.
    static qreal speedAt(const QList<QPair<qint64, qreal>> &samples, qint64 at)
    {
        // An end with no time of its own cannot tell whether the fingers
        // rested first, and is taken as lifting straight away.
        if (samples.size() < 2 || (at > 0 && at - samples.last().first > stillTime)) {
            return 0;
        }
        const qint64 from = samples.last().first - speedWindow;
        qsizetype first = samples.size() - 1;
        while (first > 0 && samples.at(first - 1).first >= from) {
            --first;
        }
        if (first == samples.size() - 1) {
            first = samples.size() - 2;
        }
        const qint64 span = samples.last().first - samples.at(first).first;
        if (span <= 0) {
            return 0;
        }
        // Each delta is the movement since the sample before it, so the
        // first one in the window is left out.
        qreal moved = 0;
        for (qsizetype i = first + 1; i < samples.size(); ++i) {
            moved += samples.at(i).second;
        }
        // Fingers moving down move the content down: contentY goes up.
        return -moved * 1000.0 / span;
    }

    void touchpad(QQuickWindow *window, QWheelEvent *wheel)
    {
        switch (wheel->phase()) {
        case Qt::ScrollBegin:
            stopGlide();
            ++m_gesture;
            forget();
            break;
        case Qt::ScrollUpdate:
            if (wheel->modifiers() != Qt::NoModifier || wheel->pixelDelta().y() == 0) {
                break;
            }
            stopGlide();
            if (!m_located) {
                m_located = true;
                m_lists = touchpadLists(window, wheel->position());
            }
            m_samples.append({qint64(wheel->timestamp()), qreal(wheel->pixelDelta().y())});
            while (m_samples.size() > 64) {
                m_samples.removeFirst();
            }
            break;
        case Qt::ScrollEnd: {
            const qreal speed = speedAt(m_samples, qint64(wheel->timestamp()));
            // The list the fingers moved: the one Qt Quick is dragging, not
            // a list under the pointer that was already at its end and
            // passed the movement on to the page around it.
            QPointer<QQuickItem> target;
            for (const QPointer<QQuickItem> &list : std::as_const(m_lists)) {
                if (list && list->property("draggingVertically").toBool()) {
                    target = list;
                    break;
                }
            }
            forget();
            if (!target || std::abs(speed) < minimumSpeed) {
                break;
            }
            // After Qt Quick has had the end of the gesture, in case it
            // ever starts a flick of its own. On a busy PC (a page drawn
            // for the first time) the fingers' next gesture can already be
            // queued behind this end. Qt Quick drags that one from where it
            // began, so a glide started now would be undone by its next
            // movement and the page would jump back up.
            QTimer::singleShot(0, this, [this, target, speed, gesture = m_gesture] {
                if (gesture == m_gesture && target && !target->property("flicking").toBool() && !target->property("dragging").toBool()) {
                    glide(target, speed);
                }
            });
            break;
        }
        case Qt::ScrollMomentum:
            // The platform glides by itself (macOS).
            stopGlide();
            forget();
            break;
        case Qt::NoScrollPhase:
            break;
        }
    }

    void forget()
    {
        m_samples.clear();
        m_lists.clear();
        m_located = false;
    }

    // The lists a touchpad gesture can move, innermost first, up to
    // anything on the way that takes the wheel itself.
    static QList<QPointer<QQuickItem>> touchpadLists(QQuickWindow *window, const QPointF &scenePos)
    {
        QList<QPointer<QQuickItem>> lists;
        for (QQuickItem *item : itemsUnder(window, scenePos)) {
            if (takesWheel(item, Qt::NoModifier)) {
                break;
            }
            qreal top = 0;
            qreal bottom = 0;
            if (item->inherits("QQuickFlickable") && item->property("interactive").toBool() && verticalRange(item, &top, &bottom)) {
                lists.append(item);
            }
        }
        return lists;
    }

    // Eases the list by step, adding to where a scroll still under way is
    // heading. False when it cannot move that way, so the wheel goes on.
    bool scroll(QQuickItem *flickable, qreal step)
    {
        qreal top = 0;
        qreal bottom = 0;
        if (!verticalRange(flickable, &top, &bottom)) {
            return false;
        }
        QPointer<QPropertyAnimation> &animation = m_animations[flickable];
        const qreal now = flickable->property("contentY").toReal();
        const bool running = animation && animation->state() == QAbstractAnimation::Running;
        const qreal from = running ? m_targets.value(flickable, now) : now;
        if ((step > 0 && from >= bottom - 0.5) || (step < 0 && from <= top + 0.5)) {
            return running;
        }
        const qreal target = std::clamp(from + step, top, bottom);
        m_targets[flickable] = target;
        if (!animation) {
            animation = new QPropertyAnimation(flickable, "contentY", flickable);
            // Style.easeOut, cubic-bezier(.22, 1, .3, 1).
            QEasingCurve curve(QEasingCurve::BezierSpline);
            curve.addCubicBezierSegment(QPointF(0.22, 1.0), QPointF(0.3, 1.0), QPointF(1.0, 1.0));
            animation->setEasingCurve(curve);
            connect(flickable, &QObject::destroyed, this, [this, flickable] {
                m_animations.remove(flickable);
                m_targets.remove(flickable);
            });
        }
        animation->stop();
        animation->setDuration(duration);
        animation->setStartValue(now);
        animation->setEndValue(target);
        animation->start();
        return true;
    }

    QHash<QObject *, QPointer<QPropertyAnimation>> m_animations;
    QHash<QObject *, qreal> m_targets;
    QPointer<QVariantAnimation> m_glide;
    QList<QPointer<QQuickItem>> m_lists;
    bool m_located = false;
    // Counts touchpad gestures, so a glide due from one is dropped once
    // the next has begun.
    quint64 m_gesture = 0;
    QList<QPair<qint64, qreal>> m_samples;
};

void installSmoothWheel()
{
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        return;
    }
    // Plasma's own widgets keep Qt's wheel; this is for Wild OS's apps.
    if (QCoreApplication::applicationName() == QLatin1String("plasmashell")) {
        return;
    }
    // QML loads this library on its loading thread; the filter belongs to
    // the app's own thread, where the events are.
    QCoreApplication *app = QCoreApplication::instance();
    QMetaObject::invokeMethod(
        app,
        [app] {
            app->installEventFilter(new SmoothWheel(app));
        },
        Qt::QueuedConnection);
}

}

Q_COREAPP_STARTUP_FUNCTION(installSmoothWheel)
