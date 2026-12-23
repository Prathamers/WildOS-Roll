#pragma once

#include <QPainter>
#include <QPainterPath>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

// The wavy line under a misspelt word. Qt Quick draws text underlines
// straight whatever the text asks for.
class Squiggle : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QColor color MEMBER m_color NOTIFY colorChanged)

public:
    explicit Squiggle(QQuickItem *parent = nullptr)
        : QQuickPaintedItem(parent)
    {
        setAntialiasing(true);
        connect(this, &Squiggle::colorChanged, this, [this]() {
            update();
        });
    }

    void paint(QPainter *painter) override
    {
        const qreal low = height() - 0.8;
        const qreal high = 0.8;
        QPainterPath wave(QPointF(0, low));
        bool up = true;
        for (qreal x = 2; x < width() + 2; x += 2) {
            wave.lineTo(x, up ? high : low);
            up = !up;
        }
        QPen pen(m_color, 1.1);
        pen.setJoinStyle(Qt::RoundJoin);
        painter->setPen(pen);
        painter->drawPath(wave);
    }

Q_SIGNALS:
    void colorChanged();

private:
    QColor m_color;
};
