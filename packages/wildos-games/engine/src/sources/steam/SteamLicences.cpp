// Copyright 2026 Wild OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sources/steam/SteamLicences.h"

#include "sources/steam/ValveKeyValues.h"

#include <QDir>
#include <QFile>
#include <QVariantMap>
#include <QtEndian>

#include <array>

namespace {
constexpr qint64 kLargestFile = 256LL * 1024 * 1024;
constexpr quint32 kPackageInfo39 = 0x06565527;
constexpr quint32 kPackageInfo40 = 0x06565528;
constexpr quint32 kAppInfoShard = 0x0756442a;
constexpr int kShardHeader = 44;
constexpr int kShardEntry = 80;
constexpr int kDigest = 20;
constexpr int kDeepest = 32;
// Valve's sample app, which every developer account and many others hold.
constexpr quint32 kSpacewar = 480;

// The generator Steam scrambles the file with, as in the Source SDK's vstdlib.
class RandomStream {
public:
  explicit RandomStream(quint32 seed) : m_state(-qAbs(qint64(qint32(seed)))) {}

  char next() {
    constexpr qint64 kLow = 32, kRange = 126 - 32 + 1;
    constexpr qint64 kLimit = 0x7fffffff - (0x80000000LL % kRange);
    qint64 value = 0;
    do value = draw();
    while (value > kLimit);
    return char(kLow + value % kRange);
  }

private:
  void step() {
    const qint64 k = m_state / 127773;
    m_state = 16807 * (m_state - k * 127773) - 2836 * k;
    if (m_state < 0) m_state += 2147483647;
  }
  qint64 draw() {
    if (m_state <= 0 || m_last == 0) {
      m_state = qMax<qint64>(1, -m_state);
      for (int at = 39; at >= 0; --at) {
        step();
        if (at < 32) m_table[size_t(at)] = m_state;
      }
      m_last = m_table[0];
    }
    step();
    const size_t slot = size_t(m_last / (1 + 2147483646 / 32));
    m_last = m_table[slot];
    m_table[slot] = m_state;
    return m_last;
  }

  qint64 m_state;
  qint64 m_last = 0;
  std::array<qint64, 32> m_table{};
};

// Reads forward and remembers when it ran out, so callers check once at the end.
class Reader {
public:
  explicit Reader(const QByteArray& bytes, qsizetype at = 0) : m_bytes(bytes), m_at(at) {
    if (at < 0 || at > bytes.size()) fail();
  }
  [[nodiscard]] bool ok() const { return m_ok; }
  [[nodiscard]] bool atEnd() const { return !m_ok || m_at >= m_bytes.size(); }
  void fail() {
    m_ok = false;
    m_at = m_bytes.size();
  }
  void skip(quint64 count) {
    if (count > quint64(m_bytes.size() - m_at)) return fail();
    m_at += qsizetype(count);
  }
  quint8 byte() {
    if (atEnd()) {
      fail();
      return 0;
    }
    return quint8(m_bytes.at(m_at++));
  }
  quint32 number() {
    if (m_bytes.size() - m_at < 4) {
      fail();
      return 0;
    }
    const auto value = qFromLittleEndian<quint32>(m_bytes.constData() + m_at);
    m_at += 4;
    return value;
  }
  QByteArray text() {
    const qsizetype end = m_bytes.indexOf('\0', m_at);
    if (!m_ok || end < 0) {
      fail();
      return {};
    }
    const QByteArray value = m_bytes.mid(m_at, end - m_at);
    m_at = end + 1;
    return value;
  }
  quint64 varint() {
    quint64 value = 0;
    for (int shift = 0; shift < 64; shift += 7) {
      const quint8 part = byte();
      value |= quint64(part & 0x7f) << shift;
      if ((part & 0x80) == 0) return value;
    }
    fail();
    return 0;
  }
  QByteArray bytes(quint64 count) {
    const qsizetype from = m_at;
    skip(count);
    return m_ok ? m_bytes.mid(from, qsizetype(count)) : QByteArray{};
  }

private:
  const QByteArray& m_bytes;
  qsizetype m_at;
  bool m_ok = true;
};

// Valve's binary key values. Newer files name keys by their place in a word list.
QVariantMap keyValues(Reader& in, const QList<QByteArray>* words, int depth = 0) {
  QVariantMap result;
  if (depth > kDeepest) in.fail();
  while (in.ok()) {
    const quint8 type = in.byte();
    if (type == 8 || !in.ok()) break;
    QByteArray key;
    if (words == nullptr) {
      key = in.text();
    } else {
      const quint32 word = in.number();
      if (word >= quint32(words->size())) {
        in.fail();
        break;
      }
      key = words->at(word);
    }
    const QString name = QString::fromUtf8(key).toLower();
    switch (type) {
    case 0: result.insert(name, keyValues(in, words, depth + 1)); break;
    case 1: result.insert(name, QString::fromUtf8(in.text())); break;
    case 2: result.insert(name, in.number()); break;
    case 3:
    case 4:
    case 6: in.skip(4); break;
    case 7:
    case 10: in.skip(8); break;
    default: in.fail(); break;
    }
  }
  return result;
}

// Calls back with each field of a protocol buffer: its number, and its value or contents.
template <typename Field> bool fields(const QByteArray& message, Field field) {
  Reader in(message);
  while (!in.atEnd()) {
    const quint64 tag = in.varint();
    quint64 value = 0;
    QByteArray contents;
    switch (tag & 7) {
    case 0: value = in.varint(); break;
    case 1: in.skip(8); break;
    case 2: contents = in.bytes(in.varint()); break;
    case 5: in.skip(4); break;
    default: in.fail(); break;
    }
    if (in.ok()) field(tag >> 3, value, contents);
  }
  return in.ok();
}

QByteArray contentsOf(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) && file.size() <= kLargestFile ? file.readAll()
                                                                       : QByteArray{};
}

QString picture(const QVariantMap& common, const QString& kind) {
  const QVariantMap sizes = common.value(QStringLiteral("library_assets_full"))
                                .toMap()
                                .value(kind)
                                .toMap();
  for (const QString& size : {QStringLiteral("image2x"), QStringLiteral("image")}) {
    const QString path = sizes.value(size).toMap().value(QStringLiteral("english")).toString();
    if (!path.isEmpty()) return path;
  }
  return {};
}

// The accounts signed in to this Steam last, or every one it has seen.
QList<quint32> accounts(const QString& steamRoot) {
  constexpr quint64 kFirstAccount = 76561197960265728ULL;
  ValveKeyValues users;
  if (ValveKeyValuesParser::parseFile(steamRoot + QStringLiteral("/config/loginusers.vdf"), &users)) {
    if (const ValveKeyValues* list = users.object(QStringLiteral("users"))) {
      for (auto user = list->objects.cbegin(); user != list->objects.cend(); ++user) {
        const quint64 id = user.key().toULongLong();
        if (id > kFirstAccount && user.value().value(QStringLiteral("MostRecent")).toInt() == 1)
          return {quint32(id - kFirstAccount)};
      }
    }
  }
  QList<quint32> all;
  for (const QString& name :
       QDir(steamRoot + QStringLiteral("/userdata")).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (const quint32 id = name.toUInt(); id > 0) all.append(id);
  }
  return all;
}
} // namespace

QByteArray SteamLicences::scramble(QByteArray contents, quint32 accountId) {
  RandomStream random(accountId);
  for (char& byte : contents) byte = char(byte ^ random.next());
  return contents;
}

QSet<quint32> SteamLicences::packages(const QByteArray& licenceFile, quint32 accountId) {
  // The last four bytes are a checksum.
  if (licenceFile.size() < 8) return {};
  const QByteArray list = scramble(licenceFile, accountId).chopped(4);
  QSet<quint32> found;
  const bool whole = fields(list, [&found](quint64 field, quint64, const QByteArray& licence) {
    if (field != 2) return;
    fields(licence, [&found](quint64 part, quint64 value, const QByteArray&) {
      if (part == 1) found.insert(quint32(value));
    });
  });
  return whole ? found : QSet<quint32>{};
}

QSet<quint32> SteamLicences::apps(const QByteArray& packageInfo, const QSet<quint32>& packages) {
  Reader in(packageInfo);
  const quint32 version = in.number();
  if (version != kPackageInfo39 && version != kPackageInfo40) return {};
  in.skip(4);
  QSet<quint32> found;
  while (in.ok()) {
    const quint32 package = in.number();
    if (package == 0xffffffff || !in.ok()) break;
    in.skip(kDigest + 4 + (version == kPackageInfo40 ? 8 : 0));
    const QVariantMap entry = keyValues(in, nullptr);
    if (!in.ok() || !packages.contains(package) || entry.isEmpty()) continue;
    const QVariantMap ids = entry.first().toMap().value(QStringLiteral("appids")).toMap();
    for (const QVariant& id : ids) found.insert(id.toUInt());
  }
  return found;
}

QHash<quint32, SteamAppInfo> SteamLicences::describe(const QByteArray& appInfo,
                                                     const QSet<quint32>& wanted) {
  Reader header(appInfo);
  if (header.number() != kAppInfoShard) return {};
  header.skip(12);
  const quint32 count = header.number();
  const quint32 entriesSize = header.number();
  const quint32 wordCount = header.number();
  const quint32 wordsSize = header.number();
  if (!header.ok() || quint64(count) * kShardEntry != entriesSize ||
      quint64(kShardHeader) + entriesSize + wordsSize > quint64(appInfo.size()) ||
      wordCount > wordsSize)
    return {};

  QHash<quint32, SteamAppInfo> found;
  QList<QByteArray> words;
  const qsizetype data = qsizetype(kShardHeader) + entriesSize + wordsSize;
  for (quint32 at = 0; at < count; ++at) {
    Reader entry(appInfo, kShardHeader + qsizetype(at) * kShardEntry);
    const quint32 appId = entry.number();
    const quint32 offset = entry.number();
    if (!entry.ok() || !wanted.contains(appId)) continue;
    if (words.isEmpty()) {
      Reader list(appInfo, qsizetype(kShardHeader) + entriesSize);
      for (quint32 word = 0; word < wordCount && list.ok(); ++word) words.append(list.text());
    }
    Reader in(appInfo, data + offset + kDigest);
    const QVariantMap common = keyValues(in, &words)
                                   .value(QStringLiteral("appinfo"))
                                   .toMap()
                                   .value(QStringLiteral("common"))
                                   .toMap();
    if (!in.ok() || common.isEmpty()) continue;
    found.insert(appId, {.title = common.value(QStringLiteral("name")).toString().trimmed().left(300),
                         .type = common.value(QStringLiteral("type")).toString().toLower(),
                         .art = {.cover = picture(common, QStringLiteral("library_capsule")),
                                 .hero = picture(common, QStringLiteral("library_hero")),
                                 .logo = picture(common, QStringLiteral("library_logo"))}});
  }
  return found;
}

SteamLicences::Library SteamLicences::read(const QString& steamRoot,
                                           const QSet<quint32>& alsoDescribe) {
  QSet<quint32> licensed;
  for (const quint32 account : accounts(steamRoot))
    licensed.unite(packages(contentsOf(QStringLiteral("%1/userdata/%2/config/licensecache")
                                           .arg(steamRoot)
                                           .arg(account)),
                            account));
  const QSet<quint32> held =
      licensed.isEmpty()
          ? QSet<quint32>{}
          : apps(contentsOf(steamRoot + QStringLiteral("/appcache/packageinfo.vdf")), licensed);

  Library library;
  QSet<quint32> wanted = held;
  wanted.unite(alsoDescribe);
  if (wanted.isEmpty()) return library;
  const QDir folder(steamRoot + QStringLiteral("/appcache/appinfo"));
  for (const QString& name : folder.entryList({QStringLiteral("appinfo_*.vdf")}, QDir::Files))
    library.info.insert(describe(contentsOf(folder.absoluteFilePath(name)), wanted));
  for (const quint32 appId : held) {
    const auto app = library.info.constFind(appId);
    if (app != library.info.cend() && app->type == QLatin1String("game") &&
        !app->title.isEmpty() && appId != kSpacewar)
      library.owned.insert(appId);
  }
  return library;
}
