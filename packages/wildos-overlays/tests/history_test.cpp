#include "filethumbs.h"
#include "history.h"
#include "panelapp.h"
#include "pins.h"

#include <KConfig>
#include <KConfigGroup>
#include <KSystemClipboard>

#include <QApplication>
#include <QBuffer>
#include <QDirIterator>
#include <QImage>
#include <QMimeData>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

// The clipboard page on Klipper's own history model, which it needs
// Plasma's clipboard module for (plasma-workspace). It fills and empties the
// clipboard, so it only runs on a display started for it, in a home folder
// of its own:
//   Xvfb :9 & WILDOS_TEST_DISPLAY=:9 dbus-run-session history-test
class HistoryTest : public QObject
{
    Q_OBJECT

private:
    static void put(QMimeData *mime)
    {
        KSystemClipboard::instance()->setMimeData(mime, QClipboard::Clipboard);
        QTest::qWait(150);
    }
    static void putText(const QString &text)
    {
        auto *mime = new QMimeData;
        mime->setText(text);
        put(mime);
    }
    static QImage picture(int width, int height, QRgb colour)
    {
        QImage image(width, height, QImage::Format_RGB32);
        image.fill(colour);
        return image;
    }
    // Pictures from other programs come as Qt's own type and as this one.
    static QByteArray png(const QImage &image)
    {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        return bytes;
    }
    static const QMimeData *clipboard()
    {
        return KSystemClipboard::instance()->mimeData(QClipboard::Clipboard);
    }

    QVariantList items() const
    {
        return m_page->property("items").value<QJSValue>().toVariant().toList();
    }
    QVariantMap item(int row) const
    {
        return items().value(row).toMap();
    }
    QString shown(int row) const
    {
        QString result;
        QMetaObject::invokeMethod(m_page, "pathText", Q_RETURN_ARG(QString, result), Q_ARG(QString, item(row).value(QStringLiteral("text")).toString()));
        return result;
    }
    void call(const char *what, int row)
    {
        QMetaObject::invokeMethod(m_page, what, Q_ARG(QVariant, QVariant(item(row))));
        QTest::qWait(150);
    }

    // Klipper's folder, database and log and all.
    static bool onDisk(const QByteArray &text)
    {
        QDirIterator files(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/klipper"), QDir::Files,
                           QDirIterator::Subdirectories);
        while (files.hasNext()) {
            QFile file(files.next());
            if (file.open(QIODevice::ReadOnly) && file.readAll().contains(text)) {
                return true;
            }
        }
        return false;
    }

    PanelApp m_panel;
    QQuickView m_view;
    QObject *m_page = nullptr;
    History *m_history = nullptr;

private Q_SLOTS:
    void initTestCase()
    {
        m_view.rootContext()->setContextProperty(QStringLiteral("PanelApp"), &m_panel);
        m_view.engine()->addImageProvider(QStringLiteral("clipboardfile"), new FileThumbs);
        m_view.setInitialProperties({{QStringLiteral("activeApp"), QStringLiteral("Test")}, {QStringLiteral("terminal"), false}, {QStringLiteral("pastes"), true}});
        m_view.loadFromModule("WildOS.Clipboard", "ClipboardPage");
        m_view.setResizeMode(QQuickView::SizeRootObjectToView);
        m_view.resize(360, 500);
        m_view.show();
        m_page = m_view.rootObject();
        QVERIFY(m_page);
        m_history = m_view.engine()->singletonInstance<History *>("WildOS.Clipboard", "History");
        QVERIFY(m_history);
    }

    void init()
    {
        m_history->setOn(true);
        QMetaObject::invokeMethod(m_page, "clearAll");
        QTest::qWait(100);
        QCOMPARE(items().size(), 0);
    }

    void pictures()
    {
        // From Chromium's Copy image: the picture with HTML.
        auto *chromium = new QMimeData;
        chromium->setImageData(picture(40, 30, qRgb(1, 2, 3)));
        chromium->setHtml(QStringLiteral("<img src=\"https://a.test/x.png\">"));
        put(chromium);
        QCOMPARE(item(0).value(QStringLiteral("kind")).toString(), QStringLiteral("image"));
        QVERIFY(QFile::exists(QUrl(item(0).value(QStringLiteral("image")).toString()).toLocalFile()));

        // From Firefox's, which adds the address as text.
        auto *firefox = new QMimeData;
        firefox->setImageData(picture(50, 30, qRgb(4, 5, 6)));
        firefox->setData(QStringLiteral("image/png"), png(picture(50, 30, qRgb(4, 5, 6))));
        firefox->setHtml(QStringLiteral("<img src=\"https://a.test/y.png\">"));
        firefox->setText(QStringLiteral("https://a.test/y.png"));
        put(firefox);
        QTRY_COMPARE(item(0).value(QStringLiteral("kind")).toString(), QStringLiteral("image"));

        // Cells from Tables come with a picture of them, and stay text.
        auto *cells = new QMimeData;
        cells->setImageData(picture(60, 30, qRgb(7, 8, 9)));
        cells->setData(QStringLiteral("image/png"), png(picture(60, 30, qRgb(7, 8, 9))));
        cells->setText(QStringLiteral("12\t34"));
        put(cells);
        QCOMPARE(item(0).value(QStringLiteral("kind")).toString(), QStringLiteral("text"));

        // Picked again, a picture is a picture, and there is one of it.
        call("paste", 1);
        QVERIFY(clipboard()->hasImage());
        QCOMPARE(qvariant_cast<QImage>(clipboard()->imageData()).size(), QSize(50, 30));
        QCOMPARE(items().size(), 3);
        QCOMPARE(item(0).value(QStringLiteral("kind")).toString(), QStringLiteral("image"));
    }

    void largePicture()
    {
        // Noise, so that its PNG is over the 16 MB Klipper can put back.
        QImage noise(3000, 2000, QImage::Format_RGB32);
        for (int y = 0; y < noise.height(); ++y) {
            QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(noise.scanLine(y)), noise.width());
        }
        noise = noise.convertToFormat(QImage::Format_RGB888).convertToFormat(QImage::Format_RGB32);
        auto *mime = new QMimeData;
        mime->setImageData(noise);
        put(mime);
        QTRY_VERIFY(QFile::exists(QUrl(item(0).value(QStringLiteral("image")).toString()).toLocalFile()));
        QTest::qWait(500);
        putText(QStringLiteral("after it"));
        call("paste", 1);
        QVERIFY(clipboard()->hasImage());
        QCOMPARE(qvariant_cast<QImage>(clipboard()->imageData()).size(), noise.size());
    }

    void files()
    {
        auto *mime = new QMimeData;
        mime->setUrls({QUrl::fromLocalFile(QStringLiteral("/pictures/holiday beach.jpg")), QUrl::fromLocalFile(QStringLiteral("/etc/hosts")),
                       QUrl::fromLocalFile(QStringLiteral("/etc/passwd"))});
        put(mime);
        QCOMPARE(shown(0), QStringLiteral("holiday beach.jpg and 2 more"));
        call("paste", 0);
        QCOMPARE(clipboard()->urls().size(), 3);
    }

    void pinnedPicture()
    {
        auto *mime = new QMimeData;
        mime->setImageData(picture(70, 30, qRgb(10, 11, 12)));
        put(mime);
        putText(QStringLiteral("newer"));
        call("togglePin", 1);
        // Known as pinned, not shown a second time as a pin of its own.
        QCOMPARE(items().size(), 2);
        call("togglePin", 1);
        QCOMPARE(items().size(), 2);
    }

    void newestWhileAPasswordIsCopied()
    {
        putText(QStringLiteral("newest"));
        auto *secret = new QMimeData;
        secret->setText(QStringLiteral("hunter2"));
        secret->setData(QStringLiteral("x-kde-passwordManagerHint"), "secret");
        put(secret);
        QCOMPARE(items().size(), 1);
        QVERIFY(!onDisk("hunter2"));
        call("paste", 0);
        QCOMPARE(clipboard()->text(), QStringLiteral("newest"));
    }

    void removing()
    {
        putText(QStringLiteral("REMOVED-FIRST"));
        putText(QStringLiteral("kept"));
        putText(QStringLiteral("REMOVED-NEWEST"));
        QTest::qWait(200);
        QVERIFY(onDisk("REMOVED-NEWEST"));
        call("remove", 0);
        QCOMPARE(clipboard()->text(), QStringLiteral("kept"));
        call("remove", 1);
        QCOMPARE(items().size(), 1);
        QCOMPARE(clipboard()->text(), QStringLiteral("kept"));
        QTRY_VERIFY(!onDisk("REMOVED-"));
        call("remove", 0);
        QVERIFY(!clipboard() || !clipboard()->hasText());
        QCOMPARE(items().size(), 0);
    }

    void off()
    {
        putText(QStringLiteral("OLD-ONE"));
        putText(QStringLiteral("current"));
        m_history->setOn(false);
        // What is on the clipboard can still be pasted.
        QTRY_COMPARE(items().size(), 1);
        QCOMPARE(clipboard()->text(), QStringLiteral("current"));
        putText(QStringLiteral("OLD-TWO"));
        putText(QStringLiteral("next"));
        QTRY_COMPARE(items().size(), 1);
        QCOMPARE(item(0).value(QStringLiteral("text")).toString(), QStringLiteral("next"));
        QCOMPARE(clipboard()->text(), QStringLiteral("next"));
        QTRY_VERIFY(!onDisk("OLD-"));
    }

    void offUnannounced()
    {
        putText(QStringLiteral("before"));
        KConfig config(QStringLiteral("wildosclipboardrc"));
        config.group(QStringLiteral("History")).writeEntry("Enabled", false);
        config.sync();
        putText(QStringLiteral("after"));
        QTRY_VERIFY(!m_history->on());
        QTRY_COMPARE(items().size(), 1);
    }

    void search()
    {
        putText(QStringLiteral("Bread and Milk"));
        putText(QStringLiteral("something else"));
        QMetaObject::invokeMethod(m_page, "start");
        for (const char key : QByteArrayLiteral("milk bre")) {
            QTest::keyClick(&m_view, key);
        }
        const auto found = m_page->property("shownItems").value<QJSValue>().toVariant().toList();
        QCOMPARE(found.size(), 1);
        QTest::keyClick(&m_view, Qt::Key_Return);
        QTest::qWait(100);
        QCOMPARE(clipboard()->text(), QStringLiteral("Bread and Milk"));
        // The arrow keys and Delete work the list from the search box.
        QMetaObject::invokeMethod(m_page, "start");
        QTest::keyClick(&m_view, Qt::Key_Down);
        QTest::keyClick(&m_view, Qt::Key_Down);
        QTest::keyClick(&m_view, Qt::Key_Delete);
        QTest::qWait(100);
        QCOMPARE(items().size(), 1);
        QCOMPARE(item(0).value(QStringLiteral("text")).toString(), QStringLiteral("Bread and Milk"));
    }
};

int main(int argc, char *argv[])
{
    const QByteArray display = qgetenv("WILDOS_TEST_DISPLAY");
    if (display.isEmpty()) {
        qInfo("Skipped: WILDOS_TEST_DISPLAY names no X display to test on");
        return 77;
    }
    qputenv("DISPLAY", display);
    qunsetenv("WAYLAND_DISPLAY");
    // Nothing of the real account is read or written.
    QTemporaryDir home;
    qputenv("HOME", home.path().toUtf8());
    for (const char *name : {"XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"}) {
        qunsetenv(name);
    }
    qputenv("QT_QPA_PLATFORM", "xcb");
    QApplication app(argc, argv);
    HistoryTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "history_test.moc"
