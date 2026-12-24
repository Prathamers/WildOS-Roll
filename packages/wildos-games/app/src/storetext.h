#pragma once

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QQueue>
#include <QTimer>
#include <QVariantMap>

// The short description and genres the Steam store shows for a Steam game, which Steam does
// not keep on the PC. Asked for only when a game is looked at, one at a time, and then kept.
// Nothing but the game's number is sent.
class StoreText final : public QObject {
  Q_OBJECT
  Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
  // An empty folder keeps it offline, for the demo library and tests.
  explicit StoreText(const QString& folder, QObject* parent = nullptr);

  [[nodiscard]] int revision() const { return m_revision; }
  // {text, genres}, or nothing yet.
  [[nodiscard]] QVariantMap known(const QString& appId);
  void want(const QString& appId);

  [[nodiscard]] static QVariantMap parse(const QByteArray& reply, const QString& appId);
  [[nodiscard]] static QString storeLanguage(const QString& localeName);

signals:
  void changed();

private:
  void next();
  [[nodiscard]] QString fileFor(const QString& appId) const;

  QString m_folder;
  QString m_language;
  QHash<QString, QVariantMap> m_known;
  QQueue<QString> m_queue;
  QNetworkAccessManager m_network;
  QTimer m_pace;
  bool m_busy = false;
  int m_revision = 0;
};
