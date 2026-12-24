// Copyright 2026 Wild OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "library/SteamArtwork.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSaveFile>
#include <QUrlQuery>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <utility>

namespace {
constexpr qint64 kLargestPicture = 24 * 1024 * 1024;
constexpr qint64 kLargestReply = 8 * 1024 * 1024;
constexpr int kAtOnce = 4;
constexpr int kCardsPerQuestion = 50;
constexpr int kMostQueued = 200;
constexpr int kKeepDays = 45;
constexpr int kShotsToCompare = 8;
constexpr QLatin1String kSmallShot(".600x338.jpg");

QString prefixOf(SteamArtwork::Kind kind) {
  switch (kind) {
  case SteamArtwork::Kind::Cover: return QStringLiteral("cover-");
  case SteamArtwork::Kind::Hero: return QStringLiteral("hero-");
  case SteamArtwork::Kind::Logo: return QStringLiteral("logo-");
  case SteamArtwork::Kind::Banner: return QStringLiteral("banner-");
  case SteamArtwork::Kind::Scene: return QStringLiteral("scene-");
  }
  return {};
}

bool isStoreApp(const QString& appId) {
  bool number = false;
  const uint id = appId.toUInt(&number);
  // The top bit marks games a person added to Steam by hand, which the store knows nothing of.
  return number && id > 0 && (id & 0x80000000U) == 0;
}

QUrl assetUrl(const QString& path) {
  return QUrl(QStringLiteral("https://shared.steamstatic.com/store_item_assets/") + path);
}

// A shooter can have all its screenshots marked as mature, and those are fine to show the
// person who owns it. Those of a game marked for nudity or sexual content (1, 3 and 4) are not,
// and neither are those of a game that does not say.
bool onlyViolent(const QJsonObject& item) {
  const QJsonArray marks = item.value(QStringLiteral("content_descriptorids")).toArray();
  return !marks.isEmpty() && std::all_of(marks.cbegin(), marks.cend(), [](const QJsonValue& mark) {
    return mark.toInt() == 2 || mark.toInt() == 5;
  });
}

// The store keeps smaller copies of a screenshot beside it.
QString smallCopy(QString shot) {
  return shot.replace(shot.lastIndexOf(QLatin1String(".jpg")), 4, kSmallShot);
}

QString asKey(const QString& appId, SteamArtwork::Kind kind) {
  return appId + QLatin1Char('/') + QString::number(int(kind));
}
} // namespace

SteamArtwork::SteamArtwork(const QString& folder, QObject* parent)
    : QObject(parent), m_folder(folder) {
  m_cardTimer.setSingleShot(true);
  m_cardTimer.setInterval(120);
  connect(&m_cardTimer, &QTimer::timeout, this, &SteamArtwork::askForCards);
}

QString SteamArtwork::fileName(Kind kind, const QString& source) {
  const QByteArray digest = QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256);
  return prefixOf(kind) + QString::fromLatin1(digest.toHex().first(12));
}

QString SteamArtwork::folderFor(const QString& appId) const {
  return m_folder + QLatin1Char('/') + appId;
}

void SteamArtwork::setSources(const QHash<QString, SteamArtSource>& sources) {
  m_sources = sources;
  const auto early = std::exchange(m_early, {});
  for (const auto& [appId, kind] : early) want(appId, kind);
}

QString SteamArtwork::path(const QString& appId, Kind kind) const {
  if (m_folder.isEmpty() || !isStoreApp(appId)) return {};
  auto known = m_paths.find(appId);
  if (known == m_paths.end()) {
    QHash<int, QString> kept;
    const QDir folder(folderFor(appId));
    // Oldest first, so the newest of a kind is the one that stays.
    for (const QString& name : folder.entryList(QDir::Files, QDir::Time | QDir::Reversed)) {
      for (const Kind each : {Kind::Cover, Kind::Hero, Kind::Logo, Kind::Banner, Kind::Scene})
        if (name.startsWith(prefixOf(each))) kept.insert(int(each), folder.absoluteFilePath(name));
    }
    known = m_paths.insert(appId, kept);
  }
  return known->value(int(kind));
}

void SteamArtwork::wantPair(const QString& appId, bool onScreen) {
  if (m_folder.isEmpty() || !isStoreApp(appId)) return;
  if (onScreen) m_onScreen = appId;
  const QString key = asKey(appId, Kind::Scene);
  if (m_asked.contains(key)) return;
  m_asked.insert(key);
  const auto fresh = [this, &appId](Kind kind) {
    const QString kept = path(appId, kind);
    return !kept.isEmpty() &&
           QFileInfo(kept).lastModified().daysTo(QDateTime::currentDateTime()) < kKeepDays;
  };
  if (fresh(Kind::Banner) && fresh(Kind::Scene)) return;
  m_cardless.append(appId);
  if (!m_cardTimer.isActive()) m_cardTimer.start();
}

void SteamArtwork::want(const QString& appId, Kind kind) {
  if (m_folder.isEmpty() || !isStoreApp(appId)) return;
  const auto source = m_sources.constFind(appId);
  if (source == m_sources.cend()) {
    if (m_sources.isEmpty() && !m_early.contains({appId, kind}) && m_early.size() < kMostQueued)
      m_early.append({appId, kind});
    return;
  }
  const QString key = asKey(appId, kind);
  if (m_asked.contains(key)) return;
  const QString kept = path(appId, kind);
  const QString asset = kind == Kind::Cover  ? source->cover
                        : kind == Kind::Hero ? source->hero
                                             : source->logo;
  if (asset.isEmpty()) return;
  m_asked.insert(key);
  if (!kept.isEmpty() && QFileInfo(kept).completeBaseName() == fileName(kind, asset)) {
    // Its time says when it was last looked at, for prune().
    QFile file(kept);
    if (file.open(QIODevice::ReadWrite))
      file.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
    return;
  }
  enqueue({appId, kind, assetUrl(QStringLiteral("steam/apps/%1/%2").arg(appId, asset))});
}

void SteamArtwork::enqueue(const Request& request) {
  // What is on screen now matters more than what was passed on the way to it.
  m_queue.prepend(request);
  while (m_queue.size() > kMostQueued) {
    const Request dropped = m_queue.takeLast();
    m_asked.remove(asKey(dropped.appId, dropped.kind));
  }
  next();
}

void SteamArtwork::fetch(const QUrl& url, qint64 largest,
                         const std::function<void(const QByteArray&)>& done) {
  QNetworkRequest request(url);
  request.setTransferTimeout(20000);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::ManualRedirectPolicy);
  request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
  QNetworkReply* reply = m_network.get(request);
  connect(reply, &QNetworkReply::downloadProgress, reply, [reply, largest](qint64 received, qint64) {
    if (received > largest) reply->abort();
  });
  connect(reply, &QNetworkReply::finished, this, [reply, done] {
    reply->deleteLater();
    const bool okay = reply->error() == QNetworkReply::NoError &&
                      reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
    done(okay ? reply->readAll() : QByteArray{});
  });
}

void SteamArtwork::next() {
  while (m_active < kAtOnce && !m_queue.isEmpty()) {
    const Request request = m_queue.takeFirst();
    ++m_active;
    fetch(request.url, kLargestPicture, [this, request](const QByteArray& contents) {
      --m_active;
      if (keep(request, contents)) emit ready(request.appId, request.kind);
      next();
    });
  }
}

bool SteamArtwork::keep(const Request& request, const QByteArray& contents) {
  QBuffer buffer;
  buffer.setData(contents);
  buffer.open(QIODevice::ReadOnly);
  QImageReader reader(&buffer);
  const QByteArray format = reader.format();
  if ((format != "jpeg" && format != "png" && format != "webp") || !reader.size().isValid())
    return false;
  const QString folder = folderFor(request.appId);
  // Named after the source without the time stamp the store puts on it.
  const bool fromAnswer = request.kind == Kind::Banner || request.kind == Kind::Scene;
  const QString source = fromAnswer ? request.url.path()
                                                    : request.url.path().section(
                                                          QStringLiteral("/steam/apps/%1/")
                                                              .arg(request.appId),
                                                          1);
  const QString path = folder + QLatin1Char('/') + fileName(request.kind, source) +
                       (format == "png" ? QStringLiteral(".png") : QStringLiteral(".jpg"));
  QDir().mkpath(folder);
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size() || !file.commit())
    return false;
  const QString before = this->path(request.appId, request.kind);
  if (!before.isEmpty() && before != path) QFile::remove(before);
  m_paths[request.appId].insert(int(request.kind), path);
  return true;
}

void SteamArtwork::askForCards() {
  QJsonArray ids;
  while (!m_cardless.isEmpty() && ids.size() < kCardsPerQuestion)
    ids.append(QJsonObject{{QStringLiteral("appid"), qint64(m_cardless.takeFirst().toUInt())}});
  if (ids.isEmpty()) return;
  const QJsonObject question{
      {QStringLiteral("ids"), ids},
      {QStringLiteral("context"), QJsonObject{{QStringLiteral("language"), QStringLiteral("english")},
                                              {QStringLiteral("country_code"), QStringLiteral("US")}}},
      {QStringLiteral("data_request"), QJsonObject{{QStringLiteral("include_assets"), true},
                                                   {QStringLiteral("include_screenshots"), true}}}};
  QUrl url(QStringLiteral("https://api.steampowered.com/IStoreBrowseService/GetItems/v1/"));
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("input_json"),
                     QString::fromLatin1(QUrl::toPercentEncoding(QString::fromUtf8(
                         QJsonDocument(question).toJson(QJsonDocument::Compact)))));
  url.setQuery(query);
  fetch(url, kLargestReply, [this, ids](const QByteArray& reply) {
    if (reply.isEmpty()) {
      // With no network now, they are asked for again when next seen.
      for (const QJsonValue& id : ids)
        m_asked.remove(asKey(QString::number(id.toObject().value(QStringLiteral("appid")).toInteger()),
                             Kind::Scene));
    }
    const QHash<QString, CardChoices> cards = parseCards(reply);
    for (auto card = cards.cbegin(); card != cards.cend(); ++card) {
      if (!card->banner.isEmpty()) enqueue({card.key(), Kind::Banner, card->banner});
      m_choices.append({card.key(), card.value()});
    }
    chooseNextScene();
    if (!m_cardless.isEmpty()) m_cardTimer.start();
  });
}

void SteamArtwork::chooseNextScene() {
  if (m_choosing || m_choices.isEmpty()) return;
  m_choosing = true;
  const auto seen = std::find_if(m_choices.cbegin(), m_choices.cend(),
                                 [this](const auto& each) { return each.first == m_onScreen; });
  const auto [appId, choices] =
      m_choices.takeAt(seen == m_choices.cend() ? 0 : seen - m_choices.cbegin());
  struct Round {
    int waiting = 0;
    QImage artwork;
    QHash<int, QImage> shots;
  };
  const auto round = std::make_shared<Round>();
  const auto done = [this, round, appId, choices] {
    if (--round->waiting > 0) return;
    int best = -1;
    double bestScore = 0;
    for (auto shot = round->shots.cbegin(); shot != round->shots.cend(); ++shot) {
      const double score = shotScore(shot.value(), round->artwork, shot.key());
      if (score > bestScore) {
        best = shot.key();
        bestScore = score;
      }
    }
    if (best >= 0)
      enqueue({appId, Kind::Scene, assetUrl(choices.shots.at(best))});
    else
      want(appId, Kind::Hero);
    m_choosing = false;
    chooseNextScene();
  };
  round->waiting = 1;
  if (!choices.shots.isEmpty() && !choices.banner.isEmpty()) {
    ++round->waiting;
    fetch(choices.banner, kLargestPicture, [round, done](const QByteArray& contents) {
      round->artwork = QImage::fromData(contents);
      done();
    });
  }
  for (int at = 0; at < choices.shots.size(); ++at) {
    ++round->waiting;
    fetch(assetUrl(smallCopy(choices.shots.at(at))), kLargestPicture,
          [round, done, at](const QByteArray& contents) {
            if (const QImage shot = QImage::fromData(contents); !shot.isNull())
              round->shots.insert(at, shot);
            done();
          });
  }
  done();
}

double SteamArtwork::shotScore(const QImage& shot, const QImage& artwork, int place) {
  constexpr int kWide = 64, kHigh = 36;
  if (shot.isNull()) return -1;
  const auto reduced = [](const QImage& picture) {
    return picture.scaled(kWide, kHigh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
        .convertToFormat(QImage::Format_RGB32);
  };
  const QImage small = reduced(shot);
  const QImage other = artwork.isNull() ? QImage{} : reduced(artwork);
  std::array<std::array<double, kWide>, kHigh> light{};
  double mean = 0, colour = 0, difference = 0;
  for (int y = 0; y < kHigh; ++y) {
    for (int x = 0; x < kWide; ++x) {
      const QRgb at = small.pixel(x, y);
      const int red = qRed(at), green = qGreen(at), blue = qBlue(at);
      light[size_t(y)][size_t(x)] = (0.2126 * red + 0.7152 * green + 0.0722 * blue) / 255;
      mean += light[size_t(y)][size_t(x)];
      colour += (std::max({red, green, blue}) - std::min({red, green, blue})) / 255.0;
      if (!other.isNull()) {
        const QRgb with = other.pixel(x, y);
        difference += (std::abs(red - qRed(with)) + std::abs(green - qGreen(with)) +
                       std::abs(blue - qBlue(with))) / 765.0;
      }
    }
  }
  constexpr double kPixels = kWide * kHigh;
  mean /= kPixels;
  colour /= kPixels;
  difference /= kPixels;
  double spread = 0, busy = 0, bars = 0;
  for (int y = 0; y < kHigh; ++y) {
    double row = 0;
    for (int x = 0; x < kWide; ++x) {
      const double here = light[size_t(y)][size_t(x)];
      row += here / kWide;
      spread += (here - mean) * (here - mean) / kPixels;
      if (x > 0) busy += std::abs(here - light[size_t(y)][size_t(x - 1)]) / (kHigh * (kWide - 1));
    }
    if ((y < 2 || y >= kHigh - 2) && row < 0.01) bars += 0.25;
  }
  // The same picture again, or a film still with black bars.
  if ((!other.isNull() && difference < 0.08) || bars >= 1) return -1;
  double score = 1 - std::min(1.0, std::abs(mean - 0.42) / 0.42);
  score += 0.72 * std::min(colour, 0.4) / 0.4;
  score += 0.4 * std::min(std::sqrt(spread), 0.25) / 0.25;
  score += 0.7 * std::min(difference, 0.25) / 0.25;
  // Review scores, menus and collages are full of hard edges, and come first in the list.
  score -= 8 * std::max(0.0, busy - 0.06);
  if (place == 0) score -= 0.35;
  return score;
}

QHash<QString, SteamArtwork::CardChoices> SteamArtwork::parseCards(const QByteArray& reply) {
  QHash<QString, CardChoices> cards;
  const QJsonArray items = QJsonDocument::fromJson(reply)
                               .object()
                               .value(QStringLiteral("response"))
                               .toObject()
                               .value(QStringLiteral("store_items"))
                               .toArray();
  for (const QJsonValue& item : items) {
    const QJsonObject assets = item.toObject().value(QStringLiteral("assets")).toObject();
    const qint64 appId = item.toObject().value(QStringLiteral("appid")).toInteger();
    if (appId <= 0) continue;
    CardChoices choices;
    const QString format = assets.value(QStringLiteral("asset_url_format")).toString();
    QString name;
    for (const char* kind : {"main_capsule_2x", "main_capsule", "header_2x", "header"})
      if (name.isEmpty()) name = assets.value(QLatin1String(kind)).toString();
    if (!name.isEmpty() && format.contains(QStringLiteral("${FILENAME}")) &&
        !format.contains(QStringLiteral("..")) && !name.contains(QStringLiteral("..")))
      choices.banner = assetUrl(QString(format).replace(QStringLiteral("${FILENAME}"), name));
    const QJsonObject every = item.toObject().value(QStringLiteral("screenshots")).toObject();
    QJsonArray shots = every.value(QStringLiteral("all_ages_screenshots")).toArray();
    if (shots.isEmpty() && onlyViolent(item.toObject()))
      shots = every.value(QStringLiteral("mature_content_screenshots")).toArray();
    for (const QJsonValue& shot : shots) {
      const QString file = shot.toObject().value(QStringLiteral("filename")).toString();
      if (choices.shots.size() < kShotsToCompare && file.contains(QStringLiteral(".jpg")) &&
          !file.contains(QStringLiteral("..")))
        choices.shots.append(file);
    }
    if (!choices.banner.isEmpty() || !choices.shots.isEmpty())
      cards.insert(QString::number(appId), choices);
  }
  return cards;
}

void SteamArtwork::prune(qint64 limitBytes) {
  if (m_folder.isEmpty()) return;
  QList<QFileInfo> files;
  qint64 total = 0;
  QDirIterator each(m_folder, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
  while (each.hasNext()) {
    files.append(QFileInfo(each.next()));
    total += files.last().size();
  }
  std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) {
    return a.lastModified() < b.lastModified();
  });
  for (const QFileInfo& file : std::as_const(files)) {
    if (total <= limitBytes) break;
    if (QFile::remove(file.absoluteFilePath())) total -= file.size();
  }
  m_paths.clear();
}
