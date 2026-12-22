#pragma once

#include <algorithm>
#include <QList>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>

// The items under the pointer in the order Qt Quick offers them the wheel
// or a click:
// topmost first, each item's children before the item itself. An item
// drawn over a page that does nothing with the wheel (Settings'
// navigation pane, a window's resize grips) is passed by, as Qt Quick
// passes it by, rather than hiding the page under it.
inline void itemsUnder(QQuickItem *item, const QPointF &scenePos, QList<QQuickItem *> *order)
{
    if (!item->isVisible() || !item->isEnabled()) {
        return;
    }
    const bool inside = item->contains(item->mapFromScene(scenePos));
    // Children can lie outside an item that does not clip.
    if (item->clip() && !inside) {
        return;
    }
    auto children = item->childItems();
    std::stable_sort(children.begin(), children.end(), [](QQuickItem *a, QQuickItem *b) {
        return a->z() < b->z();
    });
    for (auto it = children.crbegin(); it != children.crend(); ++it) {
        itemsUnder(*it, scenePos, order);
    }
    if (inside) {
        order->append(item);
    }
}

inline QList<QQuickItem *> itemsUnder(QQuickWindow *window, const QPointF &scenePos)
{
    QList<QQuickItem *> order;
    itemsUnder(window->contentItem(), scenePos, &order);
    return order;
}
