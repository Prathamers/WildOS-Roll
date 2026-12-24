// Copyright 2026 Wild OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "logoart.h"

#include <QColor>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImageReader>
#include <QSaveFile>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace {
constexpr int kDarkBelow = 70;
constexpr double kMostlyDark = 0.45;
constexpr double kGreySaturation = 0.3;
constexpr int kLongestSide = 1280;
} // namespace

LogoArt::LogoArt(const QString& folder, QObject* parent) : QObject(parent), m_folder(folder) {}

bool LogoArt::isDark(const QImage& logo) {
  const QImage small = logo.scaled(160, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_ARGB32);
  int solid = 0;
  int dark = 0;
  for (int y = 0; y < small.height(); ++y) {
    const auto* line = reinterpret_cast<const QRgb*>(small.constScanLine(y));
    for (int x = 0; x < small.width(); ++x) {
      if (qAlpha(line[x]) <= 128) continue;
      ++solid;
      if (std::max({qRed(line[x]), qGreen(line[x]), qBlue(line[x])}) < kDarkBelow) ++dark;
    }
  }
  return solid > 0 && dark > solid * kMostlyDark;
}

QImage LogoArt::lightCopy(const QImage& logo) {
  QImage copy = logo.convertToFormat(QImage::Format_ARGB32);
  for (int y = 0; y < copy.height(); ++y) {
    auto* line = reinterpret_cast<QRgb*>(copy.scanLine(y));
    for (int x = 0; x < copy.width(); ++x) {
      const int high = std::max({qRed(line[x]), qGreen(line[x]), qBlue(line[x])});
      const int low = std::min({qRed(line[x]), qGreen(line[x]), qBlue(line[x])});
      // A nearly black pixel can count as saturated while looking black.
      if (high >= kDarkBelow && high - low > high * kGreySaturation) continue;
      const int grey = 255 - (high + low) / 2;
      line[x] = qRgba(grey, grey, grey, qAlpha(line[x]));
    }
  }
  return copy;
}

QUrl LogoArt::of(const QUrl& logo) {
  if (m_folder.isEmpty() || !logo.isLocalFile()) return logo;
  if (const auto known = m_known.constFind(logo); known != m_known.cend()) return *known;
  if (m_reading.contains(logo)) return logo;
  m_reading.insert(logo);
  auto* watcher = new QFutureWatcher<QUrl>(this);
  connect(watcher, &QFutureWatcher<QUrl>::finished, this, [this, watcher, logo] {
    const QUrl shown = watcher->result();
    m_known.insert(logo, shown);
    m_reading.remove(logo);
    watcher->deleteLater();
    if (shown == logo) return;
    ++m_revision;
    emit changed();
  });
  watcher->setFuture(QtConcurrent::run([logo, folder = m_folder]() -> QUrl {
    const QString path = logo.toLocalFile();
    const QByteArray stamp =
        (path + QString::number(QFileInfo(path).lastModified().toMSecsSinceEpoch())).toUtf8();
    const QString light =
        folder + QLatin1Char('/') +
        QString::fromLatin1(
            QCryptographicHash::hash(stamp, QCryptographicHash::Sha256).toHex().first(24)) +
        QStringLiteral(".png");
    if (QFileInfo::exists(light)) return QUrl::fromLocalFile(light);
    QImageReader reader(path);
    const QSize size = reader.size();
    if (size.isValid() && std::max(size.width(), size.height()) > kLongestSide)
      reader.setScaledSize(size.scaled(kLongestSide, kLongestSide, Qt::KeepAspectRatio));
    const QImage picture = reader.read();
    if (picture.isNull() || !isDark(picture)) return logo;
    QDir().mkpath(folder);
    QSaveFile file(light);
    return file.open(QIODevice::WriteOnly) && lightCopy(picture).save(&file, "PNG") && file.commit()
               ? QUrl::fromLocalFile(light)
               : logo;
  }));
  return logo;
}
