#include "artcolour.h"

#include <QFutureWatcher>
#include <QImageReader>
#include <QtConcurrent/QtConcurrentRun>

#include <array>
#include <cmath>

namespace {
constexpr int kHues = 24;

double luminance(const QColor& colour) {
  const auto channel = [](double value) {
    return value <= 0.03928 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * channel(colour.redF()) + 0.7152 * channel(colour.greenF()) +
         0.0722 * channel(colour.blueF());
}
} // namespace

QColor ArtColour::pick(const QImage& picture) {
  if (picture.isNull()) return standIn();
  const QImage small = picture.scaled(64, 64, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_RGB32);
  struct Bin {
    double weight = 0, red = 0, green = 0, blue = 0;
  };
  std::array<Bin, kHues> bins;
  double total = 0;
  for (int y = 0; y < small.height(); ++y) {
    for (int x = 0; x < small.width(); ++x) {
      const QColor colour = small.pixelColor(x, y);
      const double saturation = colour.hsvSaturationF();
      const double value = colour.valueF();
      if (saturation < 0.18 || value < 0.15) continue;
      // Vivid pixels count for more than the large dull areas most artwork is made of.
      const double weight = saturation * saturation * value;
      Bin& bin = bins[int(colour.hsvHueF() * kHues) % kHues];
      bin.weight += weight;
      bin.red += colour.redF() * weight;
      bin.green += colour.greenF() * weight;
      bin.blue += colour.blueF() * weight;
      total += weight;
    }
  }
  // A black and white picture has a few stray tinted pixels, which are not its colour.
  if (total < small.width() * small.height() * 0.004) return standIn();
  int best = 0;
  double bestWeight = -1;
  for (int hue = 0; hue < kHues; ++hue) {
    // A colour that falls across two bins still wins over a smaller one inside a single bin.
    const double weight = bins[hue].weight + 0.5 * (bins[(hue + 1) % kHues].weight +
                                                    bins[(hue + kHues - 1) % kHues].weight);
    if (bins[hue].weight > 0 && weight > bestWeight) {
      best = hue;
      bestWeight = weight;
    }
  }
  const Bin& bin = bins[best];
  const QColor mean = QColor::fromRgbF(float(bin.red / bin.weight), float(bin.green / bin.weight),
                                       float(bin.blue / bin.weight));
  const float saturation = std::clamp(mean.hslSaturationF(), 0.35F, 0.85F);
  float lightness = std::max(mean.lightnessF(), 0.62F);
  QColor result = QColor::fromHslF(std::max(0.F, mean.hslHueF()), saturation, lightness);
  while (luminance(result) < 0.38 && lightness < 0.9F) {
    lightness += 0.02F;
    result = QColor::fromHslF(std::max(0.F, mean.hslHueF()), saturation, lightness);
  }
  return result.toRgb();
}

QColor ArtColour::of(const QUrl& picture, const QString& game) {
  if (!picture.isLocalFile()) return standIn();
  if (const auto known = m_colours.constFind(picture); known != m_colours.cend()) {
    if (!game.isEmpty()) m_lastOf.insert(game, *known);
    return *known;
  }
  // A sharper copy of the same picture must not flash another colour while it is read.
  const QColor meanwhile = m_lastOf.value(game, standIn());
  if (m_reading.contains(picture)) return meanwhile;
  m_reading.insert(picture);
  auto* watcher = new QFutureWatcher<QColor>(this);
  connect(watcher, &QFutureWatcher<QColor>::finished, this, [this, watcher, picture] {
    m_colours.insert(picture, watcher->result());
    m_reading.remove(picture);
    watcher->deleteLater();
    ++m_revision;
    emit changed();
  });
  watcher->setFuture(QtConcurrent::run([path = picture.toLocalFile()] {
    QImageReader reader(path);
    const QSize size = reader.size();
    if (size.isValid()) reader.setScaledSize(size.scaled(128, 128, Qt::KeepAspectRatio));
    return pick(reader.read());
  }));
  return meanwhile;
}
