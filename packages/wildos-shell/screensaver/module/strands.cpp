#include "strands.h"

#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGMaterial>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
// Lines laid over their own rounded ends, as the design draws them, come to
// about this from its 55%.
constexpr float strengthAtEnd = 0.75f;

struct Vertex {
    float x;
    float y;
    // Real pixels from the middle of the strand.
    float side;
    uchar red;
    uchar green;
    uchar blue;
    uchar alpha;
};

const QSGGeometry::AttributeSet &attributes()
{
    static const QSGGeometry::Attribute list[] = {
        QSGGeometry::Attribute::create(0, 2, QSGGeometry::FloatType, true),
        QSGGeometry::Attribute::create(1, 1, QSGGeometry::FloatType),
        QSGGeometry::Attribute::create(2, 4, QSGGeometry::UnsignedByteType),
    };
    static const QSGGeometry::AttributeSet set = {3, sizeof(Vertex), list};
    return set;
}

class StrandShader : public QSGMaterialShader
{
public:
    StrandShader()
    {
        setShaderFileName(VertexStage, QStringLiteral(":/qt/qml/WildOS/ScreenSavers/shaders/strands.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/qt/qml/WildOS/ScreenSavers/shaders/strands.frag.qsb"));
    }

    bool updateUniformData(RenderState &state, QSGMaterial *material, QSGMaterial *old) override;
};

class StrandMaterial : public QSGMaterial
{
public:
    // Batched, the renderer would copy the strands once more and count them in
    // 16 bits, which loses half of them.
    StrandMaterial() { setFlag(Blending | NoBatching); }

    QSGMaterialType *type() const override
    {
        static QSGMaterialType type;
        return &type;
    }
    QSGMaterialShader *createShader(QSGRendererInterface::RenderMode) const override { return new StrandShader; }
    int compare(const QSGMaterial *other) const override
    {
        const float theirs = static_cast<const StrandMaterial *>(other)->width;
        return width < theirs ? -1 : width > theirs ? 1 : 0;
    }

    // In real pixels.
    float width = 1;
};

bool StrandShader::updateUniformData(RenderState &state, QSGMaterial *material, QSGMaterial *old)
{
    char *data = state.uniformData()->data();
    if (state.isMatrixDirty()) {
        const QMatrix4x4 matrix = state.combinedMatrix();
        std::memcpy(data, matrix.constData(), 64);
    }
    if (state.isOpacityDirty()) {
        const float opacity = state.opacity();
        std::memcpy(data + 64, &opacity, 4);
    }
    if (material != old) {
        const float width = static_cast<StrandMaterial *>(material)->width;
        std::memcpy(data + 68, &width, 4);
    }
    return true;
}

class StrandNode : public QSGGeometryNode
{
public:
    StrandNode()
        : geometry(attributes(), 0)
    {
        geometry.setDrawingMode(QSGGeometry::DrawTriangleStrip);
        geometry.setVertexDataPattern(QSGGeometry::StreamPattern);
        setGeometry(&geometry);
        setMaterial(&material);
    }

    QSGGeometry geometry;
    StrandMaterial material;
};
}

Strands::Strands(QQuickItem *parent)
    : QQuickItem(parent)
    , m_field(QRandomGenerator::global()->generate())
{
    setFlag(ItemHasContents);
    connect(this, &Strands::coloursChanged, this, &QQuickItem::update);
}

void Strands::setTime(qreal time)
{
    if (time == m_time) {
        return;
    }
    // Going back, or a long way on after a pause, is not a move.
    const qreal passed = std::clamp<qreal>(time - m_time, 0, 0.25);
    m_time = time;
    if (!m_laid.isEmpty()) {
        m_field.step(passed * m_speed);
        update();
    }
    Q_EMIT timeChanged();
}

void Strands::setAmount(int amount)
{
    if (amount == m_amount) {
        return;
    }
    m_amount = amount;
    polish();
    Q_EMIT amountChanged();
}

void Strands::geometryChange(const QRectF &geometry, const QRectF &old)
{
    QQuickItem::geometryChange(geometry, old);
    if (geometry.size() != old.size()) {
        polish();
    }
}

void Strands::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickItem::itemChange(change, value);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemSceneChange) {
        polish();
    }
}

qreal Strands::ratio() const
{
    return window() ? window()->effectiveDevicePixelRatio() : 1;
}

// 1.1 pixels on a screen 1080 high, and never finer than looks like a line.
qreal Strands::thickness() const
{
    return std::max(1.1 * std::min(width(), height()) / 1080, 0.6 / ratio());
}

void Strands::updatePolish()
{
    if (width() < 1 || height() < 1) {
        return;
    }
    const qreal unit = std::max(width(), height()) / 1400;
    const QSizeF size(width() / unit, height() / unit);
    // As many as cover the same share of the picture as the whole number
    // would at their proper width.
    const qreal proper = 1.1 * std::min(width(), height()) / 1080;
    const int count = std::max(1, int(std::lround(m_amount * proper / thickness())));
    // Another shape altogether starts again. A little change (a preview
    // finding its size) keeps the strands there are.
    const bool reshaped = m_laid.isEmpty() || std::abs(size.width() - m_laid.width()) + std::abs(size.height() - m_laid.height()) > 100;
    m_laid = size;
    if (reshaped) {
        m_field.reset(size.width(), size.height(), count);
    } else {
        m_field.resize(size.width(), size.height(), count);
    }
    update();
}

QSGNode *Strands::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<StrandNode *>(old);
    if (m_laid.isEmpty() || width() < 1 || height() < 1) {
        delete node;
        return nullptr;
    }
    if (!node) {
        node = new StrandNode;
    }

    int needed = 0;
    for (const StrandField::Trail &trail : m_field.trails()) {
        needed += trail.count > 1 ? 2 * trail.count + 2 : 0;
    }
    // The number changes a little every frame, so there is room to spare and
    // it is kept until it is far too much.
    if (needed > node->geometry.vertexCount() || needed < node->geometry.vertexCount() / 2) {
        node->geometry.allocate(needed + needed / 8);
    }

    const float real = ratio();
    const float width = thickness() * real;
    if (width != node->material.width) {
        node->material.width = width;
        node->markDirty(QSGNode::DirtyMaterial);
    }
    // Half a pixel more each side, for its soft edge.
    const float side = 0.5f * (width + 1);
    const float reach = side / real;
    const float unit = std::max(this->width(), height()) / 1400;
    const double now = m_field.now();
    const float colours[3][3] = {
        {float(m_first.redF()), float(m_first.greenF()), float(m_first.blueF())},
        {float(m_middle.redF()), float(m_middle.greenF()), float(m_middle.blueF())},
        {float(m_last.redF()), float(m_last.greenF()), float(m_last.blueF())},
    };

    auto *vertex = static_cast<Vertex *>(node->geometry.vertexData());
    for (const StrandField::Trail &trail : m_field.trails()) {
        if (trail.count < 2) {
            continue;
        }
        for (int i = 0; i < trail.count; ++i) {
            const StrandField::Point &point = trail.point(i);
            const float strength = 255 * strengthAtEnd * StrandField::strength(now - point.at);
            const float along = point.sin + 1;
            const float *from = colours[along < 1 ? 0 : 1];
            const float *to = colours[along < 1 ? 1 : 2];
            const float part = along < 1 ? along : along - 1;
            Vertex v;
            v.red = uchar(strength * (from[0] + (to[0] - from[0]) * part) + 0.5f);
            v.green = uchar(strength * (from[1] + (to[1] - from[1]) * part) + 0.5f);
            v.blue = uchar(strength * (from[2] + (to[2] - from[2]) * part) + 0.5f);
            v.alpha = uchar(strength + 0.5f);
            v.x = point.x * unit - point.sin * reach;
            v.y = point.y * unit + point.cos * reach;
            v.side = side;
            // Said twice at each end, to get from one trail to the next
            // without drawing anything between them.
            if (i == 0) {
                *vertex++ = v;
            }
            *vertex++ = v;
            v.x = point.x * unit + point.sin * reach;
            v.y = point.y * unit - point.cos * reach;
            v.side = -side;
            *vertex++ = v;
            if (i == trail.count - 1) {
                *vertex++ = v;
            }
        }
    }
    // What is left over draws nothing.
    std::fill(vertex, static_cast<Vertex *>(node->geometry.vertexData()) + node->geometry.vertexCount(), Vertex{});
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}
