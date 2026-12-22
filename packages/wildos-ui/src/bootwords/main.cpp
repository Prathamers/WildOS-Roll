// boot-words FOLDER: the sentences of the start-up screen and the disk
// unlock prompt in the computer's language, as pictures.
//
// Plymouth draws neither text nor most of the world's scripts inside the
// initramfs, so wildos-branding ships its words drawn at package build
// (tools/render-boot-assets.py), in English. Doing the same for every
// language would add 12 MB, and the build has no fonts for half of them, so
// this draws the one in use on the PC itself, when the language changes.
// Canvases, baselines and colours are the ones in render-boot-assets.py;
// change them there and here together.
//
// Writes FOLDER/s080 ... FOLDER/s240, and nothing for English.

#include "uilanguage.h"

#include <QDir>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QTranslator>

#include <cstdio>

namespace
{
struct Words {
    const char *file;
    const char *text;
    QRectF canvas;
    qreal size;
    qreal top;
    qreal opacity;
    bool lock;
};

const QRectF prompt(-200, -35, 400, 25);

const Words sentences[] = {
    {"status-i", QT_TRANSLATE_NOOP("BootScreen", "Starting securely"), {-100, 100, 200, 25}, 14, 102, 0.85, false},
    {"status-u", QT_TRANSLATE_NOOP("BootScreen", "Starting securely"), {-100, 95, 200, 25}, 14, 98, 0.85, false},
    {"prompt", QT_TRANSLATE_NOOP("BootScreen", "Enter your disk password to start"), prompt, 14, -31, 0.85, false},
    {"prompt-retry", QT_TRANSLATE_NOOP("BootScreen", "That password did not work. Try again."), prompt, 14, -31, 0.85, false},
    {"prompt-pin", QT_TRANSLATE_NOOP("BootScreen", "Enter your PIN to start"), prompt, 14, -31, 0.85, false},
    {"prompt-pin-retry", QT_TRANSLATE_NOOP("BootScreen", "That PIN did not work. Try again."), prompt, 14, -31, 0.85, false},
    {"prompt-key", QT_TRANSLATE_NOOP("BootScreen", "Enter your security key's PIN"), prompt, 14, -31, 0.85, false},
    {"prompt-key-retry", QT_TRANSLATE_NOOP("BootScreen", "That PIN did not work. Try again."), prompt, 14, -31, 0.85, false},
    {"prompt-touch", QT_TRANSLATE_NOOP("BootScreen", "Touch your security key"), prompt, 14, -31, 0.85, false},
    {"prompt-lockdown", QT_TRANSLATE_NOOP("BootScreen", "Enter your lockdown password"), prompt, 14, -31, 0.85, false},
    {"prompt-lockdown-retry", QT_TRANSLATE_NOOP("BootScreen", "That password did not work. Try again."), prompt, 14, -31, 0.85, false},
    {"hint", QT_TRANSLATE_NOOP("BootScreen", "Your files are encrypted until this is entered"), {-200, 70, 400, 20}, 12, 74, 0.786, true},
    {"caps", QT_TRANSLATE_NOOP("BootScreen", "Caps Lock is on"), {-200, 95, 400, 20}, 12, 98, 0.786, false},
    {"tab-show", QT_TRANSLATE_NOOP("BootScreen", "Press Tab to show what you typed"), {-200, 120, 400, 20}, 12, 123, 0.786, false},
    {"tab-hide", QT_TRANSLATE_NOOP("BootScreen", "Press Tab to hide what you typed"), {-200, 120, 400, 20}, 12, 123, 0.786, false},
};

constexpr qreal scales[] = {0.8, 1.0, 1.2, 1.6, 2.0, 2.4};

// The padlock before the hint, 14 pixels of a 24 unit icon.
constexpr qreal lockWidth = 22;

void drawLock(QPainter &p, qreal x, qreal y)
{
    p.save();
    p.translate(x, y);
    p.scale(14.0 / 24, 14.0 / 24);
    p.setPen(QPen(QColor(0x8f, 0xb4, 0xff), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(5, 11, 14, 10), 2, 2);
    QPainterPath shackle(QPointF(8, 11));
    shackle.lineTo(8, 8);
    shackle.arcTo(QRectF(8, 4, 8, 8), 180, -180);
    shackle.lineTo(16, 11);
    p.drawPath(shackle);
    p.restore();
}

QImage draw(const Words &words, const QString &text, qreal scale)
{
    QImage image(qRound(words.canvas.width() * scale), qRound(words.canvas.height() * scale), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    p.scale(scale, scale);
    p.translate(-words.canvas.topLeft());

    QFont font(QStringLiteral("Albert Sans"));
    font.setHintingPreference(QFont::PreferNoHinting);
    font.setLetterSpacing(QFont::AbsoluteSpacing, -0.006 * words.size);
    const qreal before = words.lock ? lockWidth : 0;
    // A sentence longer than its canvas is set smaller rather than cut.
    qreal size = words.size;
    qreal width = 0;
    for (;; size -= 0.5) {
        // Painted at the scale, so the size stays in artboard pixels.
        font.setPixelSize(100);
        width = QFontMetricsF(font).horizontalAdvance(text) * size / 100;
        if (before + width <= words.canvas.width() - 2 || size <= 7)
            break;
    }
    const qreal baseline = words.top + words.size * 0.95 + (qRound(words.size * 1.2) - words.size * 1.2) / 2;
    const bool rightToLeft = text.isRightToLeft();
    const qreal left = -(before + width) / 2;
    if (words.lock)
        drawLock(p, rightToLeft ? left + width + before - 14 : left, words.top + (qRound(words.size * 1.2) - 14) / 2.0);

    p.setPen(QColor::fromRgbF(1, 1, 1, words.opacity));
    p.translate(rightToLeft ? left : left + before, baseline);
    p.scale(size / 100, size / 100);
    p.setFont(font);
    p.drawText(QPointF(0, 0), text);
    return image;
}
}

int main(int argc, char *argv[])
{
    if (argc != 2) {
        std::fputs("usage: boot-words FOLDER\n", stderr);
        return 2;
    }
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);

    const QString translations = UiLanguage::directory();
    QTranslator translator;
    bool found = false;
    for (const QString &code : UiLanguage::codes(UiLanguage::chosen())) {
        if (translator.load(translations + QStringLiteral("/wildos-ui_") + code + QStringLiteral(".qm"))) {
            found = true;
            break;
        }
    }
    if (!found)
        return 0;

    const QDir out(QString::fromLocal8Bit(argv[1]));
    for (const qreal scale : scales) {
        const QString folder = out.filePath(QStringLiteral("s%1").arg(qRound(scale * 100), 3, 10, QLatin1Char('0')));
        if (!QDir().mkpath(folder))
            return 1;
        for (const Words &words : sentences) {
            const QString text = translator.translate("BootScreen", words.text);
            if (text.isEmpty())
                continue;
            if (!draw(words, text, scale).save(folder + QLatin1Char('/') + QLatin1String(words.file) + QStringLiteral(".png"))) {
                std::fprintf(stderr, "boot-words: could not write %s\n", qPrintable(folder));
                return 1;
            }
        }
    }
    return 0;
}
