#include "storetext.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkReply>
#include <QSaveFile>
#include <QTextDocumentFragment>
#include <QUrlQuery>

namespace {
constexpr int kBetweenRequestsMs = 1500;
constexpr int kAfterRefusalMs = 5 * 60 * 1000;
constexpr qint64 kKeepDays = 60;
constexpr qint64 kLargestReply = 2 * 1024 * 1024;

bool isAppId(const QString& appId) {
  bool number = false;
  return appId.size() <= 10 && appId.toUInt(&number) > 0 && number;
}
} // namespace

StoreText::StoreText(const QString& folder, QObject* parent)
    : QObject(parent), m_folder(folder), m_language(storeLanguage(QLocale().name())) {
  m_pace.setSingleShot(true);
  connect(&m_pace, &QTimer::timeout, this, &StoreText::next);
}

QString StoreText::storeLanguage(const QString& localeName) {
  static const QHash<QString, QString> names = {
      {"ar", "arabic"},     {"bg", "bulgarian"}, {"cs", "czech"},     {"da", "danish"},
      {"de", "german"},     {"el", "greek"},     {"es", "spanish"},   {"fi", "finnish"},
      {"fr", "french"},     {"hu", "hungarian"}, {"id", "indonesian"}, {"it", "italian"},
      {"ja", "japanese"},   {"ko", "koreana"},   {"nb", "norwegian"}, {"nl", "dutch"},
      {"pl", "polish"},     {"pt", "portuguese"}, {"ro", "romanian"}, {"ru", "russian"},
      {"sv", "swedish"},    {"th", "thai"},      {"tr", "turkish"},   {"uk", "ukrainian"},
      {"vi", "vietnamese"},
  };
  if (localeName == QLatin1String("pt_BR")) return QStringLiteral("brazilian");
  if (localeName.startsWith(QLatin1String("zh")))
    return localeName.contains(QLatin1String("TW")) || localeName.contains(QLatin1String("HK"))
               ? QStringLiteral("tchinese")
               : QStringLiteral("schinese");
  return names.value(localeName.section(QLatin1Char('_'), 0, 0), QStringLiteral("english"));
}

QString StoreText::fileFor(const QString& appId) const {
  return m_folder + QLatin1Char('/') + m_language + QLatin1Char('-') + appId +
         QStringLiteral(".json");
}

QVariantMap StoreText::known(const QString& appId) {
  if (const auto text = m_known.constFind(appId); text != m_known.cend()) return *text;
  if (m_folder.isEmpty() || !isAppId(appId)) return {};
  QFile file(fileFor(appId));
  if (!file.open(QIODevice::ReadOnly)) return {};
  const QVariantMap text = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
  m_known.insert(appId, text);
  return text;
}

void StoreText::want(const QString& appId) {
  if (m_folder.isEmpty() || !isAppId(appId) || m_queue.contains(appId)) return;
  const QFileInfo kept(fileFor(appId));
  if (kept.exists() && kept.lastModified().daysTo(QDateTime::currentDateTime()) < kKeepDays) return;
  // The game being looked at now matters more than ones passed on the way to it.
  m_queue.prepend(appId);
  while (m_queue.size() > 6) m_queue.removeLast();
  if (!m_busy && !m_pace.isActive()) next();
}

void StoreText::next() {
  if (m_busy || m_queue.isEmpty()) return;
  const QString appId = m_queue.dequeue();
  QUrl url(QStringLiteral("https://store.steampowered.com/api/appdetails"));
  url.setQuery(QUrlQuery{{QStringLiteral("appids"), appId}, {QStringLiteral("l"), m_language}});
  QNetworkRequest request(url);
  request.setTransferTimeout(15000);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::SameOriginRedirectPolicy);
  request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
  m_busy = true;
  auto* reply = m_network.get(request);
  connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64) {
    if (received > kLargestReply) reply->abort();
  });
  connect(reply, &QNetworkReply::finished, this, [this, reply, appId] {
    reply->deleteLater();
    m_busy = false;
    if (reply->error() != QNetworkReply::NoError) {
      // Too many requests, or no connection: leave the store alone for a while.
      m_pace.start(kAfterRefusalMs);
      return;
    }
    const QVariantMap text = parse(reply->readAll(), appId);
    m_known.insert(appId, text);
    QDir().mkpath(m_folder);
    QSaveFile file(fileFor(appId));
    if (file.open(QIODevice::WriteOnly)) {
      file.write(QJsonDocument(QJsonObject::fromVariantMap(text)).toJson(QJsonDocument::Compact));
      file.commit();
    }
    ++m_revision;
    emit changed();
    m_pace.start(kBetweenRequestsMs);
  });
}

QVariantMap StoreText::parse(const QByteArray& reply, const QString& appId) {
  const QJsonObject data = QJsonDocument::fromJson(reply)
                               .object()
                               .value(appId)
                               .toObject()
                               .value(QStringLiteral("data"))
                               .toObject();
  QStringList genres;
  for (const auto& genre : data.value(QStringLiteral("genres")).toArray())
    genres.append(genre.toObject().value(QStringLiteral("description")).toString());
  genres.removeAll(QString());
  const QString text =
      QTextDocumentFragment::fromHtml(data.value(QStringLiteral("short_description")).toString())
          .toPlainText()
          .simplified();
  return {{QStringLiteral("text"), text.left(1200)}, {QStringLiteral("genres"), genres.mid(0, 3)}};
}
