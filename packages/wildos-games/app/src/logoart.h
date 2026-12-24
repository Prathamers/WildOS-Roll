// Copyright 2026 Wild OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QUrl>

// Games put their logos on dark artwork here. Some logos are black lettering made for a light
// picture, and those are given a light copy: greys turned over, colours left as they are.
class LogoArt final : public QObject {
  Q_OBJECT
  // Changes whenever a light copy was made, so a binding on of() asks again.
  Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
  // An empty folder leaves every logo as it is.
  explicit LogoArt(const QString& folder, QObject* parent = nullptr);

  [[nodiscard]] int revision() const { return m_revision; }
  Q_INVOKABLE QUrl of(const QUrl& logo);

  [[nodiscard]] static bool isDark(const QImage& logo);
  [[nodiscard]] static QImage lightCopy(const QImage& logo);

signals:
  void changed();

private:
  QString m_folder;
  QHash<QUrl, QUrl> m_known;
  QSet<QUrl> m_reading;
  int m_revision = 0;
};
