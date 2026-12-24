// Copyright 2026 Wild OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>

// Where the store keeps a game's pictures, each a path below its own asset folder.
struct SteamArtSource {
  QString cover;
  QString hero;
  QString logo;
  bool operator==(const SteamArtSource&) const = default;
};

struct SteamAppInfo {
  QString title;
  QString type;
  SteamArtSource art;
};

// What an account owns, from the files the Steam client keeps for itself: the licences of
// the account, the apps in each package, and the details of each app. Nothing is asked of
// Steam's servers, so it needs no key and works offline.
namespace SteamLicences {
// The packages an account has a licence for. The file is scrambled with the account's number.
[[nodiscard]] QSet<quint32> packages(const QByteArray& licenceFile, quint32 accountId);
[[nodiscard]] QSet<quint32> apps(const QByteArray& packageInfo, const QSet<quint32>& packages);
// One file of appcache/appinfo. An empty set of wanted apps reads none.
[[nodiscard]] QHash<quint32, SteamAppInfo> describe(const QByteArray& appInfo,
                                                    const QSet<quint32>& wanted);

struct Library {
  // Games the signed-in account owns.
  QSet<quint32> owned;
  // Details of those and of every app asked about.
  QHash<quint32, SteamAppInfo> info;
};
[[nodiscard]] Library read(const QString& steamRoot, const QSet<quint32>& alsoDescribe);

[[nodiscard]] QByteArray scramble(QByteArray contents, quint32 accountId);
} // namespace SteamLicences
