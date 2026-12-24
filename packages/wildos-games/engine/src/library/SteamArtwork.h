// Copyright 2026 Wild OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sources/steam/SteamLicences.h"

#include <QHash>
#include <QImage>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QTimer>

#include <functional>

// The full size pictures the Steam store has for a game. The Steam client keeps small ones on
// the PC, half as wide as a large screen. They are fetched as games come into view, then kept.
// Only the numbers of games are sent.
class SteamArtwork final : public QObject {
  Q_OBJECT

public:
  // A banner is the store's landscape picture with the game's name on it, for a card. A scene
  // is a screenshot to go behind it, so that the two are not the same picture. A game with no
  // screenshot to show has its hero there.
  enum class Kind { Cover, Hero, Logo, Banner, Scene };

  struct CardChoices {
    QUrl banner;
    // Small copies to choose from, in the store's order.
    QStringList shots;
  };

  explicit SteamArtwork(const QString& folder, QObject* parent = nullptr);

  void setSources(const QHash<QString, SteamArtSource>& sources);
  // The kept picture, or nothing yet.
  [[nodiscard]] QString path(const QString& appId, Kind kind) const;
  void want(const QString& appId, Kind kind);
  // The banner and the scene of a game, or its hero.
  // The game on screen is seen to before the rest.
  void wantPair(const QString& appId, bool onScreen = false);
  // Removes the pictures not looked at for longest until the rest fit.
  void prune(qint64 limitBytes);

  [[nodiscard]] static QHash<QString, CardChoices> parseCards(const QByteArray& reply);
  // How well a screenshot suits the background: neither dark nor busy, and unlike the main artwork.
  // Below zero it does not suit at all.
  [[nodiscard]] static double shotScore(const QImage& shot, const QImage& artwork, int place);
  [[nodiscard]] static QString fileName(Kind kind, const QString& source);

signals:
  void ready(const QString& appId, SteamArtwork::Kind kind);

private:
  struct Request {
    QString appId;
    Kind kind;
    QUrl url;
    bool operator==(const Request&) const = default;
  };

  [[nodiscard]] QString folderFor(const QString& appId) const;
  void enqueue(const Request& request);
  void next();
  void askForCards();
  void chooseNextScene();
  void fetch(const QUrl& url, qint64 largest, const std::function<void(const QByteArray&)>& done);
  bool keep(const Request& request, const QByteArray& contents);

  QString m_folder;
  QHash<QString, SteamArtSource> m_sources;
  mutable QHash<QString, QHash<int, QString>> m_paths;
  QList<Request> m_queue;
  // Asked for since the app started, so a picture that cannot be had is not tried again.
  QSet<QString> m_asked;
  // Wanted before Steam's own list had been read.
  QList<QPair<QString, Kind>> m_early;
  QStringList m_cardless;
  QTimer m_cardTimer;
  QList<QPair<QString, CardChoices>> m_choices;
  bool m_choosing = false;
  QString m_onScreen;
  QNetworkAccessManager m_network;
  int m_active = 0;
};
