#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>

// Which Steam games are running right now, read from Steam's own processes. The recorder
// also knows, but it waits until a game has run for a while before it counts as a play, and
// the button on screen has to change as soon as the game is up.
class SteamWatch final : public QObject {
  Q_OBJECT

public:
  struct Games {
    QSet<QString> running;
    // Steam is still setting these up, as it does before a first start.
    QSet<QString> preparing;
    bool operator==(const Games&) const = default;
  };

  explicit SteamWatch(QObject* parent = nullptr);

  void start();
  void look();
  // False until the first look has finished.
  [[nodiscard]] bool ready() const { return m_ready; }
  [[nodiscard]] const Games& games() const { return m_games; }

  [[nodiscard]] static Games read(const QString& processes);
  static void add(const QStringList& arguments, Games* games);

signals:
  void changed();

private:
  void setPace();

  QTimer m_timer;
  QFutureWatcher<Games> m_reading;
  Games m_games;
  bool m_ready = false;
};
