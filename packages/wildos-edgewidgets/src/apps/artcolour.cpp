#include "artcolour.h"

#include <array>
#include <cmath>

ArtColour::ArtColour(QObject *parent)
    : QObject(parent)
{
}

QColor ArtColour::pick(const QImage &art)
{
    struct Hue {
        double weight = 0;
        double red = 0;
        double green = 0;
        double blue = 0;
    };
    constexpr int count = 24;
    std::array<Hue, count> hues;
    double total = 0;
    for (int y = 0; y < art.height(); ++y) {
        for (int x = 0; x < art.width(); ++x) {
            const QColor pixel = art.pixelColor(x, y);
            // Vivid and bright pixels speak for the art; near blacks, near
            // whites and greys, usually most of it, hardly do.
            const double weight = std::pow(pixel.hsvSaturationF(), 2) * pixel.valueF() * pixel.alphaF();
            const double hue = pixel.hsvHueF();
            if (hue < 0 || weight < 0.02) {
                continue;
            }
            Hue &bin = hues[int(hue * count) % count];
            bin.weight += weight;
            bin.red += pixel.redF() * weight;
            bin.green += pixel.greenF() * weight;
            bin.blue += pixel.blueF() * weight;
            total += weight;
        }
    }
    // A hundredth of the art being vivid is enough to call it its colour.
    if (total < 0.01 * art.width() * art.height()) {
        return QColor(0xc9, 0xcd, 0xd6);
    }
    // A hue on the line between two bins counts with its neighbours.
    int best = 0;
    double most = -1;
    for (int i = 0; i < count; ++i) {
        const double weight = hues[i].weight + 0.5 * (hues[(i + 1) % count].weight + hues[(i + count - 1) % count].weight);
        if (weight > most && hues[i].weight > 0) {
            most = weight;
            best = i;
        }
    }
    const Hue &bin = hues[best];
    return QColor::fromRgbF(float(bin.red / bin.weight), float(bin.green / bin.weight), float(bin.blue / bin.weight));
}
