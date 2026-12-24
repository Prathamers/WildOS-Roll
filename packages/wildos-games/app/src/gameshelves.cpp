#include "gameshelves.h"

#include "achievements/AchievementModel.h"
#include "highlights/HighlightClips.h"
#include "launch/GameLauncher.h"
#include "library/GameRoles.h"
#include "library/GameStopService.h"
#include "library/SteamArtwork.h"
#include "library/UnifiedGameModel.h"
#include "metadata/GameMetadata.h"
#include "storetext.h"
#include "tracking/PlaySessionStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUrl>

#include <algorithm>
#include <pwd.h>
#include <unistd.h>

namespace {
constexpr int kRecentCount = 12;
constexpr int kNewCount = 12;
constexpr int kRowCount = 40;
constexpr qint64 kNewForSeconds = qint64(60) * 24 * 60 * 60;
constexpr int kCaptureCount = 5;
constexpr int kAchievementCount = 3;
constexpr int kScenesAhead = 40;
constexpr QChar kSeparator(0x1f);

// When the game's folder was made, which is close to when it was installed.
qint64 folderTime(const QString& path) {
  if (path.isEmpty()) return 0;
  const QFileInfo info(path);
  if (!info.exists()) return 0;
  const QDateTime born = info.birthTime();
  return (born.isValid() ? born : info.lastModified()).toSecsSinceEpoch();
}
} // namespace

GameShelves::GameShelves(UnifiedGameModel* games, const QString& firstSeenPath, StoreText* store,
                         QObject* parent)
    : QObject(parent), m_games(games), m_store(store), m_firstSeenPath(firstSeenPath) {
  loadFirstSeen();
  m_settle.setSingleShot(true);
  m_settle.setInterval(120);
  connect(&m_settle, &QTimer::timeout, this, &GameShelves::rebuild);
  // Once the library has stopped changing and the first screen has its pictures.
  m_ahead.setSingleShot(true);
  m_ahead.setInterval(2500);
  connect(&m_ahead, &QTimer::timeout, this, &GameShelves::fetchScenes);
  m_touch.setSingleShot(true);
  m_touch.setInterval(60);
  connect(&m_touch, &QTimer::timeout, this, [this] {
    ++m_revision;
    emit revisionChanged();
  });
  connect(games, &QAbstractItemModel::modelReset, this, &GameShelves::schedule);
  connect(games, &QAbstractItemModel::rowsInserted, this, &GameShelves::schedule);
  connect(games, &QAbstractItemModel::rowsRemoved, this, &GameShelves::schedule);
  connect(games, &QAbstractItemModel::layoutChanged, this, &GameShelves::schedule);
  connect(games, &QAbstractItemModel::dataChanged, this, &GameShelves::schedule);
  connect(store, &StoreText::changed, this, &GameShelves::touched);
  rebuild();
}

void GameShelves::setMetadata(GameMetadata* metadata) {
  m_metadata = metadata;
  if (metadata != nullptr)
    connect(metadata, &GameMetadata::entryChanged, this, &GameShelves::touched);
}

void GameShelves::setArtwork(SteamArtwork* artwork) {
  m_artwork = artwork;
  connect(artwork, &SteamArtwork::ready, this, [this](const QString&, SteamArtwork::Kind kind) {
    // The other kinds change the library's own rows, which are watched already.
    if (kind == SteamArtwork::Kind::Banner) schedule();
    if (kind == SteamArtwork::Kind::Scene) touched();
  });
}

void GameShelves::want(const QString& key, const QString& picture) const {
  const QStringList parts = key.split(kSeparator);
  if (m_artwork == nullptr || parts.size() != 3 || parts.first() != QLatin1String("Steam")) return;
  if (picture == QLatin1String("card")) m_artwork->wantPair(parts.last());
  if (picture == QLatin1String("cover")) m_artwork->want(parts.last(), SteamArtwork::Kind::Cover);
  if (picture == QLatin1String("background")) {
    m_artwork->want(parts.last(), SteamArtwork::Kind::Logo);
    m_artwork->wantPair(parts.last(), true);
  }
}

// Fetched before they are looked at, so that a game does not show its main artwork twice while
// its scene is on the way. The most recent come first, and a very large library not at all.
void GameShelves::fetchScenes() {
  if (m_artwork == nullptr) return;
  QList<QPair<qint64, QString>> games;
  for (int row = 0; row < m_games->rowCount(); ++row) {
    const QModelIndex index = m_games->index(row);
    if (index.data(GameRoles::Source).toString() == QLatin1String("Steam") &&
        !index.data(GameRoles::Hidden).toBool())
      games.append({index.data(GameRoles::LastPlayed).toLongLong(),
                    index.data(GameRoles::AppId).toString()});
  }
  std::stable_sort(games.begin(), games.end(),
                   [](const auto& a, const auto& b) { return a.first > b.first; });
  if (games.size() > kScenesAhead) games.resize(kScenesAhead);
  for (const auto& [played, appId] : std::as_const(games)) m_artwork->wantPair(appId);
}

void GameShelves::setClips(HighlightClips* clips) {
  m_clips = clips;
  connect(clips, &HighlightClips::changed, this, &GameShelves::touched);
}

void GameShelves::setAchievements(AchievementModel* achievements) {
  m_achievements = achievements;
  connect(achievements, &AchievementModel::summaryChanged, this, &GameShelves::touched);
  connect(achievements, &QAbstractItemModel::modelReset, this, &GameShelves::touched);
}

QVariantList GameShelves::latestAchievements() const {
  if (m_achievements == nullptr) return {};
  QList<QPair<qint64, QString>> unlocked;
  for (int row = 0; row < m_achievements->rowCount(); ++row) {
    const QModelIndex index = m_achievements->index(row);
    if (index.data(AchievementModel::UnlockedRole).toBool())
      unlocked.append({index.data(AchievementModel::UnlockTimeRole).toLongLong(),
                       index.data(AchievementModel::TitleRole).toString()});
  }
  std::stable_sort(unlocked.begin(), unlocked.end(),
                   [](const auto& a, const auto& b) { return a.first > b.first; });
  QVariantList latest;
  for (const auto& [when, title] : unlocked.mid(0, kAchievementCount))
    latest.append(QVariantMap{{QStringLiteral("title"), title}, {QStringLiteral("when"), when}});
  return latest;
}

void GameShelves::setPlayState(GameLauncher* launcher, PlaySessionStore* sessions,
                               GameStopService* stopper) {
  m_launcher = launcher;
  m_sessions = sessions;
  m_stopper = stopper;
  connect(launcher, &GameLauncher::trackedGamesChanged, this, &GameShelves::refreshRunning);
  connect(&m_steam, &SteamWatch::changed, this, &GameShelves::refreshRunning);
  m_steam.start();
  if (sessions != nullptr)
    connect(sessions, &PlaySessionStore::nowPlayingChanged, this, &GameShelves::refreshRunning);
  connect(stopper, &GameStopService::finished, this, [this](bool okay) {
    if (!okay) emit stopFailed();
    if (m_sessions != nullptr) m_sessions->refreshNowPlaying();
    m_steam.look();
    refreshRunning();
  });
  refreshRunning();
}

QString GameShelves::userName() const {
  const passwd* user = getpwuid(getuid());
  if (user == nullptr) return {};
  const QString full = QString::fromLocal8Bit(user->pw_gecos).section(QLatin1Char(','), 0, 0).trimmed();
  return full.isEmpty() ? QString::fromLocal8Bit(user->pw_name) : full.section(QLatin1Char(' '), 0, 0);
}

QString GameShelves::keyFor(const QString& source, const QString& runner, const QString& appId) {
  return source + kSeparator + runner + kSeparator + appId;
}

QString GameShelves::keyOf(const QVariantMap& game) const {
  return keyFor(game.value(QStringLiteral("source")).toString(),
                game.value(QStringLiteral("runner")).toString(),
                game.value(QStringLiteral("appId")).toString());
}

void GameShelves::schedule() {
  // Not restarted by every change: a long scan would hold the rows back until its end.
  if (!m_settle.isActive()) m_settle.start();
}

void GameShelves::touched() {
  if (!m_touch.isActive()) m_touch.start();
}

QVariantMap GameShelves::cardFor(int row) const {
  static const QList<QPair<int, QString>> kept = {
      {GameRoles::Title, QStringLiteral("title")},
      {GameRoles::Source, QStringLiteral("source")},
      {GameRoles::Runner, QStringLiteral("runner")},
      {GameRoles::AppId, QStringLiteral("appId")},
      {GameRoles::System, QStringLiteral("system")},
      {GameRoles::Installed, QStringLiteral("installed")},
      {GameRoles::Favorite, QStringLiteral("favourite")},
      {GameRoles::Hidden, QStringLiteral("hidden")},
      {GameRoles::LastPlayed, QStringLiteral("lastPlayed")},
      {GameRoles::PlaytimeSeconds, QStringLiteral("playedSeconds")},
      {GameRoles::AchievementsUnlocked, QStringLiteral("achievementsUnlocked")},
      {GameRoles::AchievementsTotal, QStringLiteral("achievementsTotal")},
      {GameRoles::CoverPath, QStringLiteral("cover")},
      {GameRoles::HeroPath, QStringLiteral("hero")},
      {GameRoles::LogoPath, QStringLiteral("logo")},
      {GameRoles::MetadataKey, QStringLiteral("metadataKey")},
  };
  const QModelIndex index = m_games->index(row);
  QVariantMap card;
  for (const auto& [role, name] : kept) card.insert(name, index.data(role));
  const QString key = keyFor(card.value(QStringLiteral("source")).toString(),
                             card.value(QStringLiteral("runner")).toString(),
                             card.value(QStringLiteral("appId")).toString());
  card.insert(QStringLiteral("key"), key);
  if (m_artwork != nullptr && card.value(QStringLiteral("source")) == QLatin1String("Steam")) {
    const QString appId = card.value(QStringLiteral("appId")).toString();
    const QString banner = m_artwork->path(appId, SteamArtwork::Kind::Banner);
    if (!banner.isEmpty())
      card.insert(QStringLiteral("banner"), QUrl::fromLocalFile(banner).toString());
  }
  card.insert(QStringLiteral("added"), m_firstSeen.value(key));
  if (card.value(QStringLiteral("hero")).toString().isEmpty() && m_metadata != nullptr) {
    // Omakade falls back to a screenshot from IGDB when a source has no wide picture.
    const QVariantMap entry = m_metadata->entry(card.value(QStringLiteral("metadataKey")).toString());
    if (!entry.value(QStringLiteral("identityAmbiguous")).toBool() &&
        !entry.value(QStringLiteral("rejected")).toBool())
      card.insert(QStringLiteral("hero"), entry.value(QStringLiteral("heroUrl")));
  }
  return card;
}

qint64 GameShelves::firstSeen(int row, const QString& key, const QString& source) {
  if (const auto known = m_firstSeen.constFind(key); known != m_firstSeen.cend()) return *known;
  qint64 when = folderTime(m_games->index(row).data(GameRoles::InstallPath).toString());
  // The first look at a source finds games that may have been there for years.
  if (when == 0 && m_seenSources.contains(source)) when = QDateTime::currentSecsSinceEpoch();
  m_firstSeen.insert(key, when);
  m_firstSeenChanged = true;
  return when;
}

void GameShelves::rebuild() {
  struct Entry {
    int row = 0;
    QString title, source;
    qint64 played = 0, added = 0;
    bool installed = false, favourite = false;
  };
  QVector<Entry> entries;
  QSet<QString> sources;
  int hidden = 0;
  m_rowForKey.clear();
  const int count = m_games->rowCount();
  entries.reserve(count);
  for (int row = 0; row < count; ++row) {
    const QModelIndex index = m_games->index(row);
    if (index.data(GameRoles::IsPortal).toBool()) continue;
    if (index.data(GameRoles::Hidden).toBool()) {
      // On no row, but Library can still show it.
      m_rowForKey.insert(keyFor(index.data(GameRoles::Source).toString(),
                                index.data(GameRoles::Runner).toString(),
                                index.data(GameRoles::AppId).toString()),
                         row);
      ++hidden;
      continue;
    }
    Entry entry;
    entry.row = row;
    entry.title = index.data(GameRoles::Title).toString();
    entry.source = index.data(GameRoles::Source).toString();
    entry.played = index.data(GameRoles::LastPlayed).toLongLong();
    entry.installed = index.data(GameRoles::Installed).toBool();
    entry.favourite = index.data(GameRoles::Favorite).toBool();
    const QString key = keyFor(entry.source, index.data(GameRoles::Runner).toString(),
                               index.data(GameRoles::AppId).toString());
    m_rowForKey.insert(key, row);
    if (entry.installed) entry.added = firstSeen(row, key, entry.source);
    sources.insert(entry.source);
    entries.append(entry);
  }
  if (!sources.subtract(m_seenSources).isEmpty()) {
    m_seenSources.unite(sources);
    m_firstSeenChanged = true;
  }
  saveFirstSeen();
  m_ahead.start();

  const auto byTitle = [](const Entry& a, const Entry& b) {
    return a.title.localeAwareCompare(b.title) < 0;
  };
  const auto byPlayed = [byTitle](const Entry& a, const Entry& b) {
    if (a.played != b.played) return a.played > b.played;
    if (a.installed != b.installed) return a.installed;
    return byTitle(a, b);
  };
  const auto shelf = [this, &entries](const QString& key, const QString& title, int most,
                                      const std::function<bool(const Entry&)>& belongs,
                                      const std::function<bool(const Entry&, const Entry&)>& before) {
    QVector<Entry> chosen;
    std::copy_if(entries.cbegin(), entries.cend(), std::back_inserter(chosen), belongs);
    std::stable_sort(chosen.begin(), chosen.end(), before);
    if (chosen.size() > most) chosen.resize(most);
    QVariantList games;
    for (const Entry& entry : std::as_const(chosen)) games.append(cardFor(entry.row));
    return QVariantMap{{QStringLiteral("key"), key},
                       {QStringLiteral("title"), title},
                       {QStringLiteral("games"), games}};
  };
  QVariantList rows;
  const auto add = [&rows](const QVariantMap& row) {
    if (!row.value(QStringLiteral("games")).toList().isEmpty()) rows.append(row);
  };
  const qint64 newSince = QDateTime::currentSecsSinceEpoch() - kNewForSeconds;
  add(shelf(QStringLiteral("recent"), tr("Jump back in"), kRecentCount,
            [](const Entry& e) { return e.played > 0 && e.installed; }, byPlayed));
  add(shelf(QStringLiteral("new"), tr("New in your library"), kNewCount,
            [newSince](const Entry& e) { return e.installed && e.added > newSince; },
            [byTitle](const Entry& a, const Entry& b) {
              return a.added != b.added ? a.added > b.added : byTitle(a, b);
            }));
  add(shelf(QStringLiteral("favourites"), tr("Favourites"), kRowCount,
            [](const Entry& e) { return e.favourite; }, byPlayed));
  QHash<QString, int> sizes;
  for (const Entry& entry : std::as_const(entries)) ++sizes[entry.source];
  QStringList order = sizes.keys();
  std::sort(order.begin(), order.end(), [&sizes](const QString& a, const QString& b) {
    return sizes[a] != sizes[b] ? sizes[a] > sizes[b] : a.localeAwareCompare(b) < 0;
  });
  for (const QString& source : std::as_const(order))
    add(shelf(QStringLiteral("source:") + source, tr("From %1").arg(source), kRowCount,
              [&source](const Entry& e) { return e.source == source; }, byPlayed));

  m_gameCount = int(entries.size());
  if (hidden != m_hiddenCount) {
    m_hiddenCount = hidden;
    emit hiddenCountChanged();
  }
  if (rows != m_rows || count == 0) {
    m_rows = rows;
    emit rowsChanged();
  }
  refreshRunning();
  touched();
}

QVariantMap GameShelves::game(const QString& key) const {
  const auto row = m_rowForKey.constFind(key);
  if (row == m_rowForKey.cend()) return {};
  QVariantMap card = cardFor(*row);
  // Not on the cards in the rows, which would all change each time a scene arrives.
  if (m_artwork != nullptr && card.value(QStringLiteral("source")) == QLatin1String("Steam")) {
    const QString scene = m_artwork->path(card.value(QStringLiteral("appId")).toString(),
                                          SteamArtwork::Kind::Scene);
    if (!scene.isEmpty())
      card.insert(QStringLiteral("scene"), QUrl::fromLocalFile(scene).toString());
  }
  return card;
}

QString GameShelves::firstSentence(const QString& text) {
  constexpr int kShortest = 24;
  constexpr int kLongest = 150;
  constexpr int kShortestAlone = 12;
  for (int at = kShortest; at + 1 < text.size() && at < kLongest; ++at) {
    if ((text.at(at) == QLatin1Char('.') || text.at(at) == QLatin1Char('!') ||
         text.at(at) == QLatin1Char('?')) &&
        text.at(at + 1).isSpace())
      return text.left(at + 1);
    if (QStringLiteral("。！？").contains(text.at(at))) return text.left(at + 1);
  }
  if (text.size() <= kLongest) return text;
  // A short opening on its own reads better than a long sentence cut off.
  for (int at = kShortestAlone; at < kShortest && at + 1 < text.size(); ++at)
    if (QStringLiteral(".!?").contains(text.at(at)) && text.at(at + 1).isSpace())
      return text.left(at + 1);
  // At a comma it still reads as a whole thought.
  if (const auto comma = text.lastIndexOf(QStringLiteral(", "), kLongest); comma > kLongest / 2)
    return text.left(comma) + QChar(0x2026);
  const int space = int(text.lastIndexOf(QLatin1Char(' '), kLongest));
  return text.left(space > kShortest ? space : kLongest).trimmed() + QChar(0x2026);
}

QVariantMap GameShelves::words(const QString& key) const {
  const auto row = m_rowForKey.constFind(key);
  if (row == m_rowForKey.cend()) return {};
  const QModelIndex index = m_games->index(*row);
  QString text;
  QStringList genres = index.data(GameRoles::Genres).toStringList();
  if (m_metadata != nullptr)
    text = m_metadata->entry(index.data(GameRoles::MetadataKey).toString())
               .value(QStringLiteral("summary"))
               .toString();
  const QString source = index.data(GameRoles::Source).toString();
  if (source == QLatin1String("Steam")) {
    const QVariantMap store = m_store->known(index.data(GameRoles::AppId).toString());
    if (const QString words = store.value(QStringLiteral("text")).toString(); !words.isEmpty())
      text = words;
    if (genres.isEmpty()) genres = store.value(QStringLiteral("genres")).toStringList();
  } else if (source == QLatin1String("Demo") && text.isEmpty()) {
    text = index.data(GameRoles::Description).toString();
  }
  if (genres.isEmpty() && source == QLatin1String("Demo"))
    genres = {index.data(GameRoles::Subtitle).toString()};
  const QString tagline = firstSentence(text);
  // Details shows both, one above the buttons and one below, so the second carries on.
  const QString rest = text.startsWith(tagline) ? text.mid(tagline.size()).trimmed() : text;
  // A second genre is worth its room, a third is not.
  return {{QStringLiteral("tagline"), tagline},
          {QStringLiteral("description"), rest},
          {QStringLiteral("genre"), genres.mid(0, 2).join(QStringLiteral(", "))}};
}

QString GameShelves::protonVersion(const QString& installPath, const QString& appId) {
  // <library>/steamapps/common/<game> and <library>/steamapps/compatdata/<app id>.
  const QString apps = QDir::cleanPath(installPath + QStringLiteral("/../.."));
  QFile version(apps + QStringLiteral("/compatdata/") + appId + QStringLiteral("/version"));
  if (installPath.isEmpty() || !version.open(QIODevice::ReadOnly)) return {};
  const QString text = QString::fromUtf8(version.readLine(128)).trimmed();
  if (text.isEmpty()) return {};
  // 10.0-203 is Proton 10.0; a build of someone's own names itself, as in GE-Proton10-4.
  return text.at(0).isDigit() ? QStringLiteral("Proton ") + text.section(QLatin1Char('-'), 0, 0)
                              : text;
}

QStringList GameShelves::steamScreenshots(const QStringList& roots, const QString& appId) {
  QFileInfoList found;
  QSet<QString> seen;
  for (const QString& root : roots) {
    const QDir accounts(root + QStringLiteral("/userdata"));
    for (const QString& account : accounts.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      const QDir shots(accounts.filePath(account + QStringLiteral("/760/remote/") + appId +
                                         QStringLiteral("/screenshots")));
      for (const QFileInfo& shot :
           shots.entryInfoList({QStringLiteral("*.jpg"), QStringLiteral("*.png")}, QDir::Files)) {
        const QString real = shot.canonicalFilePath();
        if (seen.contains(real)) continue;
        seen.insert(real);
        found.append(shot);
      }
    }
  }
  std::sort(found.begin(), found.end(), [](const QFileInfo& a, const QFileInfo& b) {
    return a.lastModified() > b.lastModified();
  });
  QStringList paths;
  for (const QFileInfo& shot : found.mid(0, kCaptureCount)) paths.append(shot.absoluteFilePath());
  return paths;
}

QVariantMap GameShelves::details(const QString& key) const {
  const auto row = m_rowForKey.constFind(key);
  if (row == m_rowForKey.cend()) return {};
  const QModelIndex index = m_games->index(*row);
  const QVariantMap copy = m_games->preferredInstallation(*row);
  const QString source = copy.value(QStringLiteral("source")).toString();
  const QString appId = copy.value(QStringLiteral("appId")).toString();
  const QString runner = copy.value(QStringLiteral("runner")).toString();
  const bool installed = index.data(GameRoles::Installed).toBool();

  QString runsWith;
  if (source == QLatin1String("Steam")) {
    runsWith = protonVersion(copy.value(QStringLiteral("installPath")).toString(), appId);
    if (runsWith.isEmpty()) runsWith = installed ? tr("Linux") : QStringLiteral("Steam");
  } else {
    static const QHash<QString, QString> names = {
        {QStringLiteral("legendary"), QStringLiteral("Heroic")},
        {QStringLiteral("gog"), QStringLiteral("Heroic")},
        {QStringLiteral("nile"), QStringLiteral("Heroic")},
        {QStringLiteral("sideload"), QStringLiteral("Heroic")},
        {QStringLiteral("gog-direct"), QStringLiteral("Wine")},
        {QStringLiteral("wine"), QStringLiteral("Wine")},
        {QStringLiteral("linux"), tr("Linux")},
    };
    // An emulator's runner can be a core's path or a Flatpak name, which say little here.
    const bool plain = !runner.isEmpty() && !runner.contains(QLatin1Char('/')) &&
                       runner.count(QLatin1Char('.')) < 2;
    runsWith = names.value(runner, plain ? runner : source);
  }

  QVariantList captures;
  if (m_clips != nullptr) {
    for (const QVariant& item : m_clips->mediaFor(m_games->installations(*row))) {
      const QVariantMap media = item.toMap();
      const QString image = media.value(QStringLiteral("image")).toString();
      const QString path = media.value(QStringLiteral("path")).toString();
      captures.append(QVariantMap{{QStringLiteral("path"), path}, {QStringLiteral("image"), image}});
    }
  }
  if (source == QLatin1String("Steam")) {
    for (const QString& path : steamScreenshots(m_steamRoots, appId))
      captures.append(QVariantMap{{QStringLiteral("path"), path},
                                  {QStringLiteral("image"), QUrl::fromLocalFile(path)}});
  }
  return {{QStringLiteral("size"), installed ? index.data(GameRoles::InstallSizeText).toString() : QString()},
          {QStringLiteral("runsWith"), runsWith},
          {QStringLiteral("captures"), captures.mid(0, kCaptureCount)}};
}

QVariantMap GameShelves::installation(const QString& key) const {
  const auto row = m_rowForKey.constFind(key);
  return row == m_rowForKey.cend() ? QVariantMap{} : m_games->preferredInstallation(*row);
}

void GameShelves::lookAt(const QString& key, bool everything) {
  const auto row = m_rowForKey.constFind(key);
  if (row == m_rowForKey.cend()) return;
  const QModelIndex index = m_games->index(*row);
  if (index.data(GameRoles::Source).toString() == QLatin1String("Steam"))
    m_store->want(index.data(GameRoles::AppId).toString());
  want(key, QStringLiteral("background"));
  if (everything && index.data(GameRoles::Installed).toBool()) m_games->requestDiskUsage(*row);
}

void GameShelves::toggleFavourite(const QString& key) {
  if (const auto row = m_rowForKey.constFind(key); row != m_rowForKey.cend())
    m_games->toggleFavorite(*row);
}

void GameShelves::toggleHidden(const QString& key) {
  if (const auto row = m_rowForKey.constFind(key); row != m_rowForKey.cend())
    m_games->toggleHidden(*row);
}

bool GameShelves::stop(const QString& key) {
  const auto row = m_rowForKey.constFind(key);
  if (row == m_rowForKey.cend() || m_stopper == nullptr) return false;
  for (const QVariant& copy : m_games->installations(*row))
    if (m_stopper->stop(copy.toMap())) return true;
  return false;
}

void GameShelves::setRunningForTest(const QStringList& keys) {
  m_running = keys;
  emit runningChanged();
}

void GameShelves::refreshRunning() {
  if (m_launcher == nullptr) return;
  QStringList running, preparing;
  const auto add = [this](QStringList& list, const QString& source, const QString& appId) {
    const int row = m_games->rowForGame(source, appId);
    if (row < 0) return;
    const QModelIndex index = m_games->index(row);
    const QString key = keyFor(index.data(GameRoles::Source).toString(),
                               index.data(GameRoles::Runner).toString(),
                               index.data(GameRoles::AppId).toString());
    if (!list.contains(key)) list.append(key);
  };
  for (const QVariant& game : m_launcher->trackedGames()) {
    const QVariantMap map = game.toMap();
    add(running, map.value(QStringLiteral("source")).toString(), map.value(QStringLiteral("appId")).toString());
  }
  for (const QString& appId : m_steam.games().running) add(running, QStringLiteral("Steam"), appId);
  for (const QString& appId : m_steam.games().preparing)
    add(preparing, QStringLiteral("Steam"), appId);
  if (m_sessions != nullptr) {
    // The recorder names a game by the path the library knows it by.
    QSet<QString> paths;
    for (const QVariant& session : m_sessions->nowPlaying())
      paths.insert(session.toMap().value(QStringLiteral("path")).toString());
    paths.remove(QString());
    if (!paths.isEmpty()) {
      for (int row = 0; row < m_games->rowCount(); ++row) {
        const QModelIndex index = m_games->index(row);
        const QString source = index.data(GameRoles::Source).toString();
        // It is seconds behind on these, both when they start and when they end.
        if (m_steam.ready() && source == QLatin1String("Steam")) continue;
        const QString appId = index.data(GameRoles::AppId).toString();
        if (paths.contains(index.data(GameRoles::InstallPath).toString()) || paths.contains(appId))
          add(running, source, appId);
      }
    }
  }
  // From sets, whose order means nothing.
  running.sort();
  preparing.sort();
  if (running == m_running && preparing == m_preparing) return;
  m_running = running;
  m_preparing = preparing;
  emit runningChanged();
}

void GameShelves::loadFirstSeen() {
  QFile file(m_firstSeenPath);
  if (m_firstSeenPath.isEmpty() || !file.open(QIODevice::ReadOnly)) return;
  const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
  const QJsonObject games = saved.value(QStringLiteral("games")).toObject();
  for (auto game = games.begin(); game != games.end(); ++game)
    m_firstSeen.insert(game.key(), game.value().toInteger());
  for (const auto& source : saved.value(QStringLiteral("sources")).toArray())
    m_seenSources.insert(source.toString());
}

void GameShelves::saveFirstSeen() {
  if (!m_firstSeenChanged || m_firstSeenPath.isEmpty()) return;
  QJsonObject games;
  for (auto game = m_firstSeen.cbegin(); game != m_firstSeen.cend(); ++game)
    games.insert(game.key(), game.value());
  QDir().mkpath(QFileInfo(m_firstSeenPath).absolutePath());
  QSaveFile file(m_firstSeenPath);
  if (!file.open(QIODevice::WriteOnly)) return;
  file.write(QJsonDocument(QJsonObject{{QStringLiteral("games"), games},
                                       {QStringLiteral("sources"),
                                        QJsonArray::fromStringList(m_seenSources.values())}})
                 .toJson(QJsonDocument::Compact));
  if (file.commit()) m_firstSeenChanged = false;
}
