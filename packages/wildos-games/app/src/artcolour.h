#pragma once

#include <QColor>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QUrl>

// The one colour a game lends the screen, taken from its artwork. Reading a picture happens
// on a worker thread; until it is done, and for a picture with no colour in it, the answer
// is the stand-in.
class ArtColour final : public QObject {
  Q_OBJECT
  // Changes whenever a colour was worked out, so a binding on of() asks again.
  Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
  using QObject::QObject;

  [[nodiscard]] int revision() const { return m_revision; }
  // The game, where given, keeps its last colour while a new picture of it is read.
  Q_INVOKABLE QColor of(const QUrl& picture, const QString& game = {});

  // The picture's strongest colour, light enough to read as text on a dark picture.
  [[nodiscard]] static QColor pick(const QImage& picture);
  [[nodiscard]] static QColor standIn() { return QColor(0x8f, 0xb5, 0xff); }

signals:
  void changed();

private:
  QHash<QUrl, QColor> m_colours;
  QHash<QString, QColor> m_lastOf;
  QSet<QUrl> m_reading;
  int m_revision = 0;
};
