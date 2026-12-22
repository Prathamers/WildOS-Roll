#pragma once

#include <QQmlEngine>
#include <QQuickItem>

// How many of the screen's real pixels one of its parent's pixels covers.
// QML's Screen.devicePixelRatio is the whole-number Wayland scale in
// Settings, 2 at 150%.
class DeviceScale : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    // 1 until it is in a window.
    Q_PROPERTY(qreal ratio READ ratio NOTIFY ratioChanged)

public:
    using QQuickItem::QQuickItem;

    qreal ratio() const { return m_ratio; }

Q_SIGNALS:
    void ratioChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    qreal m_ratio = 1;
};
