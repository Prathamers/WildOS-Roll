#include "devicescale.h"

#include <QQuickWindow>

void DeviceScale::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickItem::itemChange(change, value);
    qreal ratio = m_ratio;
    if (change == ItemSceneChange && value.window) {
        ratio = value.window->effectiveDevicePixelRatio();
    } else if (change == ItemDevicePixelRatioHasChanged) {
        ratio = value.realValue;
    }
    if (ratio > 0 && !qFuzzyCompare(ratio, m_ratio)) {
        m_ratio = ratio;
        Q_EMIT ratioChanged();
    }
}
