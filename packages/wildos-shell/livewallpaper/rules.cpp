#include "rules.h"

#include <QRegion>

namespace LiveRules
{
namespace
{
// Windows side by side can be a pixel or so apart at a fractional scale.
constexpr int slack = 3;
}

Show decide(const Now &now)
{
    if (now.software || now.reducedMotion) {
        return Show::Still;
    }
    if (now.splash || now.locked || now.screenOff || now.covered || now.gaming) {
        return Show::Unseen;
    }
    if (now.pauseOnBattery && (now.onBattery || now.powerSaver)) {
        return Show::Held;
    }
    return Show::Playing;
}

bool covered(const QList<QRect> &windows, const QRect &screen)
{
    if (screen.isEmpty()) {
        return false;
    }
    QRegion region;
    for (const QRect &window : windows) {
        region += window.intersected(screen);
    }
    const QRect bounds = region.boundingRect();
    if (bounds.width() < screen.width() - slack || bounds.height() < screen.height() * 0.85) {
        return false;
    }
    qint64 area = 0;
    for (const QRect &rect : region) {
        area += qint64(rect.width()) * rect.height();
    }
    return area >= qint64(bounds.width() - slack) * bounds.height();
}
}
