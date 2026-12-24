#include "steamwatch.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QtConcurrent/QtConcurrentRun>

#include <unistd.h>

namespace {
constexpr int kOnScreenMs = 1000;
constexpr int kBehindMs = 4000;
} // namespace

SteamWatch::SteamWatch(QObject* parent) : QObject(parent) {
  connect(&m_timer, &QTimer::timeout, this, &SteamWatch::look);
  connect(&m_reading, &QFutureWatcher<Games>::finished, this, [this] {
    const Games found = m_reading.result();
    const bool first = !m_ready;
    m_ready = true;
    if (!first && found == m_games) return;
    m_games = found;
    emit changed();
  });
}

void SteamWatch::start() {
  if (m_timer.isActive()) return;
  connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this] {
    setPace();
    look();
  });
  setPace();
  look();
}

// A game has the screen while it runs, and needs the processor more than this does.
void SteamWatch::setPace() {
  m_timer.start(QGuiApplication::applicationState() == Qt::ApplicationActive ? kOnScreenMs
                                                                             : kBehindMs);
}

void SteamWatch::look() {
  if (m_reading.isRunning()) return;
  m_reading.setFuture(QtConcurrent::run([] { return read(QStringLiteral("/proc")); }));
}

SteamWatch::Games SteamWatch::read(const QString& processes) {
  Games games;
  const QStringList names = QDir(processes).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  for (const QString& name : names) {
    if (!name.at(0).isDigit()) continue;
    const QString folder = processes + QLatin1Char('/') + name;
    if (QFileInfo(folder).ownerId() != ::geteuid()) continue;
    QFile file(folder + QStringLiteral("/cmdline"));
    if (!file.open(QIODevice::ReadOnly)) continue;
    // What is looked for comes first, and some command lines are very long.
    const QByteArray line = file.read(4096);
    if (!line.contains("SteamLaunch")) continue;
    QStringList arguments;
    for (const QByteArray& argument : line.split('\0'))
      if (!argument.isEmpty()) arguments.append(QString::fromLocal8Bit(argument));
    add(arguments, &games);
  }
  games.preparing.subtract(games.running);
  return games;
}

// `reaper SteamLaunch AppId=<id> -- <the game>`, which can have Steam's wrapper before it.
void SteamWatch::add(const QStringList& arguments, Games* games) {
  constexpr qsizetype kFurthest = 3;
  qsizetype at = 0;
  while (at < kFurthest && !(QFileInfo(arguments.value(at)).fileName() == QLatin1String("reaper") &&
                             arguments.value(at + 1) == QLatin1String("SteamLaunch")))
    ++at;
  if (at == kFurthest) return;
  QString appId;
  bool preparing = false;
  for (at += 2; at < arguments.size() && arguments.at(at) != QLatin1String("--"); ++at) {
    if (arguments.at(at) == QLatin1String("Install=1")) preparing = true;
    if (arguments.at(at).startsWith(QLatin1String("AppId="))) appId = arguments.at(at).mid(6);
  }
  bool number = false;
  if (appId.toULongLong(&number) == 0 || !number) return;
  (preparing ? games->preparing : games->running).insert(appId);
}
