#pragma once

#include "strandfield.h"

#include <QColor>
#include <QQmlEngine>
#include <QQuickItem>

// Draws Drift's strands. The design keeps the last picture and fades it a
// little each frame, which in 8 bits never gets back to the background and
// leaves a grey film behind. Here each strand draws the whole of its trail
// every frame, already faded, so nothing is left over and only the pixels
// under a trail cost anything.
class Strands : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    // Seconds; the strands move by how much it goes up.
    Q_PROPERTY(qreal time READ time WRITE setTime NOTIFY timeChanged)
    Q_PROPERTY(qreal speed MEMBER m_speed NOTIFY speedChanged)
    // How many on a whole screen. A preview gets fewer, as its strands can't
    // be as fine.
    Q_PROPERTY(int amount READ amount WRITE setAmount NOTIFY amountChanged)
    // A strand's colour goes from the first to the last with its heading.
    Q_PROPERTY(QColor first MEMBER m_first NOTIFY coloursChanged)
    Q_PROPERTY(QColor middle MEMBER m_middle NOTIFY coloursChanged)
    Q_PROPERTY(QColor last MEMBER m_last NOTIFY coloursChanged)

public:
    explicit Strands(QQuickItem *parent = nullptr);

    qreal time() const { return m_time; }
    void setTime(qreal time);
    int amount() const { return m_amount; }
    void setAmount(int amount);

Q_SIGNALS:
    void timeChanged();
    void speedChanged();
    void amountChanged();
    void coloursChanged();

protected:
    void geometryChange(const QRectF &geometry, const QRectF &old) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    void updatePolish() override;
    QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *) override;

private:
    qreal ratio() const;
    // A strand's width in the item's pixels.
    qreal thickness() const;

    StrandField m_field;
    // The size the strands were last laid out for, in units.
    QSizeF m_laid;
    qreal m_time = 0;
    qreal m_speed = 1;
    int m_amount = 1600;
    QColor m_first;
    QColor m_middle;
    QColor m_last;
};
