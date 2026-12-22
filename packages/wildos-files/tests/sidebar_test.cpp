#include "foldertree.h"
#include "placesmodel.h"

#include <QApplication>
#include <QDir>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

// Drags the pins in the real sidebar, on the real models, with mouse events.
// The home folder is a temporary one.
class SidebarTest : public QObject
{
    Q_OBJECT

private:
    QQmlEngine m_engine;
    std::unique_ptr<QQuickView> m_view;
    QQuickItem *m_sidebar = nullptr;
    QQuickItem *m_list = nullptr;

    static PlacesModel *places() { return PlacesModel::create(nullptr, nullptr); }

    static QStringList pins()
    {
        QStringList names;
        for (int i = 0; i < places()->pinCount(); ++i) {
            names.append(places()->get(places()->firstPinRow() + i).value(QStringLiteral("name")).toString());
        }
        return names;
    }

    static QUrl folder(const QString &name) { return QUrl::fromLocalFile(QDir::homePath() + QLatin1Char('/') + name); }

    void open(int height)
    {
        m_view = std::make_unique<QQuickView>(&m_engine, nullptr);
        QQmlComponent component(&m_engine);
        component.setData("import QtQuick\nimport WildOS.Files\n"
                          "Item { id: root; width: 700\n"
                          "Sidebar { height: root.height; folder: QtObject { property url url: \"wildos:home\"; signal sortChanged() }\n"
                          "view: QtObject { property bool keyboardUsed: false; property var tabs: []; function newTab(url) { tabs = tabs.concat([url]) } } } }",
                          QUrl(QStringLiteral("qrc:/sidebar_test.qml")));
        QObject *root = component.create();
        QVERIFY2(root, qPrintable(component.errorString()));
        m_view->setResizeMode(QQuickView::SizeRootObjectToView);
        m_view->setContent({}, nullptr, root);
        m_view->resize(700, height);
        m_view->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_view.get()));
        m_sidebar = m_view->rootObject()->childItems().constFirst();
        m_list = nullptr;
        for (QQuickItem *child : m_sidebar->childItems()) {
            if (child->inherits("QQuickListView")) {
                m_list = child;
            }
        }
        QVERIFY(m_list);
        QTRY_VERIFY(pin(0));
    }

    QQuickItem *row(const char *property, const QVariant &value) const
    {
        for (QQuickItem *item : m_list->property("contentItem").value<QQuickItem *>()->childItems()) {
            if (item->isVisible() && item->property(property) == value && (item->property("depth").toInt() == 0)) {
                return item;
            }
        }
        return nullptr;
    }
    QQuickItem *place(const QString &name) const { return row("name", name); }
    QQuickItem *pin(int index) const { return place(pins().value(index)); }

    // The middle of a place, or so far down from there.
    QPoint at(QQuickItem *item, qreal down = 0) const { return item->mapToScene(QPointF(60, item->height() / 2 + down)).toPoint(); }

    void press(const QPoint &from)
    {
        QTest::mouseMove(m_view.get(), from);
        QTest::mousePress(m_view.get(), Qt::LeftButton, {}, from);
    }

    // As a hand moves it: a few pixels at a time.
    void move(const QPoint &from, const QPoint &to)
    {
        const int steps = qMax(1, (to - from).manhattanLength() / 6);
        for (int i = 1; i <= steps; ++i) {
            QTest::mouseMove(m_view.get(), from + (to - from) * i / steps);
            QTest::qWait(1);
        }
    }

    void release(const QPoint &where)
    {
        QTest::mouseRelease(m_view.get(), Qt::LeftButton, {}, where);
        // Two clicks close together would be a double click.
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 10);
    }

    void drag(const QPoint &from, const QPoint &to)
    {
        press(from);
        move(from, to);
        release(to);
    }

    int gap() const { return m_sidebar->property("insertGap").toInt(); }
    int moving() const { return m_sidebar->property("movingPin").toInt(); }

private Q_SLOTS:
    void init()
    {
        const QStringList names{QStringLiteral("Desktop"), QStringLiteral("Downloads"), QStringLiteral("Documents"), QStringLiteral("Pictures"), QStringLiteral("Music"), QStringLiteral("Videos")};
        QList<QUrl> urls;
        for (const QString &name : names) {
            urls.append(folder(name));
        }
        for (const QString &name : pins()) {
            places()->unpin(folder(name));
        }
        places()->pinAt(urls, 0);
        QCOMPARE(pins(), names);
        open(700);
    }

    void cleanup() { m_view.reset(); }

    // Every pin to every other place, one drag after another in the same
    // window: each takes the pin under the pointer and leaves it where the
    // line was.
    void everyMove()
    {
        for (int from = 0; from < 6; ++from) {
            for (int to = 0; to < 6; ++to) {
                if (from == to) {
                    continue;
                }
                QStringList expected = pins();
                const QString name = expected.at(from);
                expected.move(from, to);
                const QPoint start = at(pin(from));
                const QPoint end = at(pin(to), to > from ? 6 : -6);
                press(start);
                move(start, end);
                QCOMPARE(moving(), from);
                QCOMPARE(place(name)->property("moving").toBool(), true);
                QCOMPARE(gap(), to > from ? to + 1 : to);
                release(end);
                QCOMPARE(pins(), expected);
                QCOMPARE(moving(), -1);
                QCOMPARE(gap(), -1);
                // The rows on screen follow, not only the list behind them.
                QTRY_VERIFY(pin(0)->y() < pin(1)->y() && pin(1)->y() < pin(2)->y() && pin(2)->y() < pin(3)->y() && pin(3)->y() < pin(4)->y() && pin(4)->y() < pin(5)->y());
            }
        }
    }

    void pastTheEnds()
    {
        drag(at(place(QStringLiteral("Music"))), at(place(QStringLiteral("Home"))));
        QCOMPARE(pins().constFirst(), QStringLiteral("Music"));
        drag(at(place(QStringLiteral("Downloads"))), at(place(QStringLiteral("Recycle Bin"))));
        QCOMPARE(pins().constLast(), QStringLiteral("Downloads"));
        // The empty space under everything.
        drag(at(place(QStringLiteral("Desktop"))), QPoint(60, 690));
        QCOMPARE(pins().constLast(), QStringLiteral("Desktop"));
    }

    void smallMoveStays()
    {
        const QStringList before = pins();
        for (const int down : {-24, 24}) {
            const QPoint start = at(place(QStringLiteral("Documents")));
            drag(start, start + QPoint(0, down));
            QCOMPARE(pins(), before);
        }
    }

    void calledOffSideways()
    {
        const QStringList before = pins();
        const QPoint start = at(place(QStringLiteral("Videos")));
        const QPoint over = at(place(QStringLiteral("Desktop")));
        press(start);
        move(start, over);
        QCOMPARE(gap(), 0);
        move(over, over + QPoint(300, 0));
        QCOMPARE(gap(), -1);
        release(over + QPoint(300, 0));
        QCOMPARE(pins(), before);
    }

    void otherPlacesStay()
    {
        const QStringList before = pins();
        for (const char *name : {"Home", "Gallery", "This computer", "Recycle Bin"}) {
            drag(at(place(QLatin1String(name))), at(place(QStringLiteral("Documents"))));
            QCOMPARE(moving(), -1);
            QCOMPARE(pins(), before);
        }
    }

    void afterUnpinning()
    {
        places()->unpin(folder(QStringLiteral("Downloads")));
        QTRY_VERIFY(!place(QStringLiteral("Downloads")));
        drag(at(place(QStringLiteral("Videos"))), at(place(QStringLiteral("Documents")), -6));
        QCOMPARE(pins(), QStringList({QStringLiteral("Desktop"), QStringLiteral("Videos"), QStringLiteral("Documents"), QStringLiteral("Pictures"), QStringLiteral("Music")}));
        drag(at(place(QStringLiteral("Videos"))), at(place(QStringLiteral("Music")), 6));
        QCOMPARE(pins(), QStringList({QStringLiteral("Desktop"), QStringLiteral("Documents"), QStringLiteral("Pictures"), QStringLiteral("Music"), QStringLiteral("Videos")}));
        places()->pinAt({folder(QStringLiteral("Downloads"))}, 1);
        QTRY_VERIFY(place(QStringLiteral("Downloads")));
        drag(at(place(QStringLiteral("Downloads"))), at(place(QStringLiteral("Videos")), 6));
        QCOMPARE(pins().constLast(), QStringLiteral("Downloads"));
    }

    // Pictures open with its folders showing: the gap under it is under the
    // last of them, and it takes them along.
    void openPin()
    {
        auto *tree = qobject_cast<FolderTree *>(m_list->property("model").value<QObject *>());
        QVERIFY(tree);
        tree->expand(tree->rowFor(folder(QStringLiteral("Pictures"))));
        QTRY_VERIFY(tree->rowFor(folder(QStringLiteral("Music"))) == tree->rowFor(folder(QStringLiteral("Pictures"))) + 4);
        QTRY_VERIFY(place(QStringLiteral("Music"))->y() > place(QStringLiteral("Pictures"))->y() + 100);

        const QPoint start = at(place(QStringLiteral("Desktop")));
        const QPoint under = at(place(QStringLiteral("Music")), -10);
        drag(start, under);
        QCOMPARE(pins(), QStringList({QStringLiteral("Downloads"), QStringLiteral("Documents"), QStringLiteral("Pictures"), QStringLiteral("Desktop"), QStringLiteral("Music"), QStringLiteral("Videos")}));
        drag(at(place(QStringLiteral("Pictures"))), at(place(QStringLiteral("Downloads")), -6));
        QCOMPARE(pins().constFirst(), QStringLiteral("Pictures"));
        QCOMPARE(tree->rowFor(folder(QStringLiteral("Downloads"))), tree->rowFor(folder(QStringLiteral("Pictures"))) + 4);
        drag(at(place(QStringLiteral("Videos"))), at(place(QStringLiteral("Downloads")), -6));
        QCOMPARE(pins().at(1), QStringLiteral("Videos"));

        // Dropping a folder in goes by the same gaps.
        const QVariant urls = QVariant::fromValue(QList<QUrl>{folder(QStringLiteral("Other"))});
        const int pictures = tree->rowFor(folder(QStringLiteral("Pictures")));
        const auto dropGap = [&](int row, qreal y) {
            QVariant result;
            QMetaObject::invokeMethod(m_sidebar, "dropGap", Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, row), Q_ARG(QVariant, y), Q_ARG(QVariant, 32), Q_ARG(QVariant, urls));
            return result.toInt();
        };
        QCOMPARE(dropGap(pictures - 1, 31), 0);
        QCOMPARE(dropGap(pictures, 1), 0);
        QCOMPARE(dropGap(pictures, 16), -1);
        QCOMPARE(dropGap(pictures, 31), -1);
        QCOMPARE(dropGap(pictures + 3, 31), 1);
        QCOMPARE(dropGap(pictures + 4, 1), 1);
        QCOMPARE(dropGap(pictures + 4, 31), 2);
        QCOMPARE(dropGap(tree->rowForPlace(places()->firstPinRow() + 6), 8), 6);
        tree->collapse(pictures);
    }

    // A window too short for the pins: held near an edge the list scrolls as
    // far as the pins go, and the drop is where the line ended up.
    void scrolls()
    {
        cleanup();
        QList<QUrl> urls;
        for (int i = 0; i < 24; ++i) {
            urls.append(folder(QStringLiteral("Extra %1").arg(i)));
        }
        places()->pinAt(urls, 6);
        open(260);
        QCOMPARE(m_list->property("contentY").toReal(), 0);

        QPoint start = at(place(QStringLiteral("Desktop")));
        QPoint edge(60, 240);
        press(start);
        move(start, edge);
        // The pointer rests while the list goes by under it.
        QTRY_COMPARE_WITH_TIMEOUT(gap(), 30, 10000);
        QTest::qWait(300);
        const qreal end = m_list->property("contentY").toReal();
        QTest::qWait(300);
        QCOMPARE(m_list->property("contentY").toReal(), end);
        QCOMPARE(moving(), 0);
        release(edge);
        QCOMPARE(pins().constLast(), QStringLiteral("Desktop"));
        QTRY_VERIFY(place(QStringLiteral("Desktop")));
        QVERIFY(at(place(QStringLiteral("Desktop"))).y() < 260);

        // Let go halfway up, it lands under the pointer.
        start = at(place(QStringLiteral("Desktop")));
        edge = QPoint(60, 20);
        press(start);
        move(start, edge);
        QTRY_VERIFY_WITH_TIMEOUT(gap() < 16, 10000);
        const int landed = gap();
        release(edge);
        QCOMPARE(pins().indexOf(QStringLiteral("Desktop")), landed);
        QTRY_VERIFY(place(QStringLiteral("Desktop")));
        QVERIFY(qAbs(at(place(QStringLiteral("Desktop"))).y() - edge.y()) < 40);

        start = at(place(QStringLiteral("Desktop")));
        press(start);
        move(start, start + QPoint(0, 60));
        move(start + QPoint(0, 60), edge);
        QTRY_COMPARE_WITH_TIMEOUT(gap(), 0, 10000);
        release(edge);
        QCOMPARE(pins().constFirst(), QStringLiteral("Desktop"));
    }

    // On a place and on the words in it; not on the empty space below.
    void middleClickOpensTab()
    {
        const auto tabs = [this] { return m_sidebar->property("view").value<QObject *>()->property("tabs").toList(); };
        QTest::mouseClick(m_view.get(), Qt::MiddleButton, {}, at(place(QStringLiteral("Downloads"))));
        QCOMPARE(tabs(), QVariantList{folder(QStringLiteral("Downloads"))});
        QTest::mouseClick(m_view.get(), Qt::MiddleButton, {}, QPoint(60, 690));
        QCOMPARE(tabs().size(), 1);
    }

    // A drive plugged in while a pin is held makes the rows again.
    void rowsMadeAgain()
    {
        const QStringList before = pins();
        const QPoint start = at(place(QStringLiteral("Videos")));
        const QPoint over = at(place(QStringLiteral("Downloads")));
        press(start);
        move(start, over);
        QVERIFY(moving() >= 0);
        places()->pinAt({folder(QStringLiteral("Other"))}, 6);
        QCOMPARE(moving(), -1);
        move(over, over + QPoint(0, 40));
        release(over + QPoint(0, 40));
        QCOMPARE(pins(), before + QStringList{QStringLiteral("Other")});
        QCOMPARE(moving(), -1);
    }
};

int main(int argc, char **argv)
{
    // Before anything reads where the settings and folders are.
    QTemporaryDir home;
    qputenv("HOME", home.path().toUtf8());
    for (const char *name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"}) {
        qputenv(name, (home.path() + QLatin1String("/.") + QLatin1String(name)).toUtf8());
    }
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
    QStringList folders{QStringLiteral("Desktop"), QStringLiteral("Downloads"), QStringLiteral("Documents"), QStringLiteral("Music"), QStringLiteral("Videos"), QStringLiteral("Other"),
                        QStringLiteral("Pictures/One"), QStringLiteral("Pictures/Two"), QStringLiteral("Pictures/Three")};
    for (int i = 0; i < 24; ++i) {
        folders.append(QStringLiteral("Extra %1").arg(i));
    }
    for (const QString &folder : std::as_const(folders)) {
        QDir(home.path()).mkpath(folder);
    }
    QApplication app(argc, argv);
    SidebarTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "sidebar_test.moc"
