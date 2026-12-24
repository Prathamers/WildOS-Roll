#pragma once

#include "steamwatch.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class AchievementModel;
class GameLauncher;
class GameMetadata;
class GameStopService;
class HighlightClips;
class PlaySessionStore;
class SteamArtwork;
class StoreText;
class UnifiedGameModel;

// The library as the interface shows it: Home's rows, the sources with games, what is
// running, and the facts on a game's Details page. It reads the engine's models and keeps
// only one thing of its own, when each game was first seen installed.
class GameShelves final : public QObject {
  Q_OBJECT
  // [{key, title, games: [game]}], each game a map made by cardFor().
  Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged)
  Q_PROPERTY(int gameCount READ gameCount NOTIFY rowsChanged)
  Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY hiddenCountChanged)
  // Changes when any game's own details did, for bindings on game() and details().
  Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
  Q_PROPERTY(QStringList running READ running NOTIFY runningChanged)
  // Being set up by Steam, on the way to running.
  Q_PROPERTY(QStringList preparing READ preparing NOTIFY runningChanged)
  Q_PROPERTY(QString userName READ userName CONSTANT)

public:
  // An empty path keeps first-seen times in memory.
  GameShelves(UnifiedGameModel* games, const QString& firstSeenPath, StoreText* store,
              QObject* parent = nullptr);

  void setMetadata(GameMetadata* metadata);
  void setArtwork(SteamArtwork* artwork);
  void setClips(HighlightClips* clips);
  void setAchievements(AchievementModel* achievements);
  void setPlayState(GameLauncher* launcher, PlaySessionStore* sessions, GameStopService* stopper);
  void setSteamRoots(const QStringList& roots) { m_steamRoots = roots; }
  // Stands in for running games in tests.
  void setRunningForTest(const QStringList& keys);

  [[nodiscard]] QVariantList rows() const { return m_rows; }
  [[nodiscard]] int gameCount() const { return m_gameCount; }
  [[nodiscard]] int hiddenCount() const { return m_hiddenCount; }
  [[nodiscard]] int revision() const { return m_revision; }
  [[nodiscard]] QStringList running() const { return m_running; }
  [[nodiscard]] QStringList preparing() const { return m_preparing; }
  [[nodiscard]] QString userName() const;

  [[nodiscard]] static QString keyFor(const QString& source, const QString& runner,
                                      const QString& appId);
  Q_INVOKABLE QString keyOf(const QVariantMap& game) const;
  Q_INVOKABLE QVariantMap game(const QString& key) const;
  // The wide text under a game's title and on its Details page: {tagline, description}.
  Q_INVOKABLE QVariantMap words(const QString& key) const;
  // {size, runsWith, captures: [{path, image, video}]}.
  Q_INVOKABLE QVariantMap details(const QString& key) const;
  // The last few unlocked of the game the achievement model has loaded: [{title, when}].
  Q_INVOKABLE QVariantList latestAchievements() const;
  // The copy of the game that Play starts.
  Q_INVOKABLE QVariantMap installation(const QString& key) const;
  // Looks up what is missing for a game that is being looked at.
  Q_INVOKABLE void lookAt(const QString& key, bool everything);
  // Fetches the full size picture of a game coming into view: "card", "cover" or "background".
  Q_INVOKABLE void want(const QString& key, const QString& picture) const;
  Q_INVOKABLE void toggleFavourite(const QString& key);
  Q_INVOKABLE void toggleHidden(const QString& key);
  Q_INVOKABLE bool stop(const QString& key);

  [[nodiscard]] static QString firstSentence(const QString& text);
  [[nodiscard]] static QStringList steamScreenshots(const QStringList& roots, const QString& appId);
  [[nodiscard]] static QString protonVersion(const QString& installPath, const QString& appId);

signals:
  void rowsChanged();
  void hiddenCountChanged();
  void revisionChanged();
  void runningChanged();
  // A stop was tried and some of the game is still going.
  void stopFailed();

private:
  void schedule();
  void rebuild();
  void fetchScenes();
  void refreshRunning();
  void loadFirstSeen();
  void saveFirstSeen();
  [[nodiscard]] qint64 firstSeen(int row, const QString& key, const QString& source);
  [[nodiscard]] QVariantMap cardFor(int row) const;
  void touched();

  UnifiedGameModel* m_games;
  StoreText* m_store;
  GameMetadata* m_metadata = nullptr;
  SteamArtwork* m_artwork = nullptr;
  HighlightClips* m_clips = nullptr;
  AchievementModel* m_achievements = nullptr;
  GameLauncher* m_launcher = nullptr;
  PlaySessionStore* m_sessions = nullptr;
  GameStopService* m_stopper = nullptr;
  QStringList m_steamRoots;
  QString m_firstSeenPath;
  QHash<QString, qint64> m_firstSeen;
  QSet<QString> m_seenSources;
  bool m_firstSeenChanged = false;
  QTimer m_settle;
  QTimer m_touch;
  QTimer m_ahead;
  QHash<QString, int> m_rowForKey;
  QVariantList m_rows;
  QStringList m_running;
  QStringList m_preparing;
  SteamWatch m_steam;
  int m_gameCount = 0;
  int m_hiddenCount = 0;
  int m_revision = 0;
};
