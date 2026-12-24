#pragma once

#include <QColor>
#include <QImage>
#include <QObject>
#include <QQmlEngine>

// The one colour Now playing takes from an album's art: its strongest hue,
// or a grey for art that has none.
class ArtColour : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit ArtColour(QObject *parent = nullptr);

    // `art` is best small, as every pixel is read.
    Q_INVOKABLE static QColor pick(const QImage &art);
};
