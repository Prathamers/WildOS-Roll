#include <KConfigGroup>
#include <KSharedConfig>

#include <QColor>
#include <QMetaProperty>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QTest>

#include <memory>

// Every glass colour in Style is solid while Transparency effects are off,
// and glass again the moment they are turned on (#456).
class TransparencyTest : public QObject
{
    Q_OBJECT

private:
    // As Settings writes it.
    static void setTransparency(bool on)
    {
        auto config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
        config->group(QStringLiteral("Plugins")).writeEntry("blurEnabled", on, KConfig::Notify);
        config->sync();
    }

    static QStringList seeThrough(const QObject *style)
    {
        QStringList names;
        const QMetaObject *meta = style->metaObject();
        for (int i = 0; i < meta->propertyCount(); ++i) {
            const QMetaProperty property = meta->property(i);
            const QString name = QString::fromLatin1(property.name());
            if ((name.startsWith(QLatin1String("glass")) || name == QLatin1String("taskbarDocked") || name == QLatin1String("taskbarFloating"))
                && name != QLatin1String("glassTint") && name != QLatin1String("glassReference")
                && property.metaType() == QMetaType::fromType<QColor>() && property.read(style).value<QColor>().alphaF() < 1) {
                names << name;
            }
        }
        return names;
    }

private Q_SLOTS:
    void glassFollowsTheSwitch_data()
    {
        QTest::addColumn<QString>("scheme");
        QTest::newRow("dark") << QStringLiteral("dark");
        QTest::newRow("light") << QStringLiteral("light");
    }

    void glassFollowsTheSwitch()
    {
        QFETCH(QString, scheme);
        QStandardPaths::setTestModeEnabled(true);
        setTransparency(false);

        QQmlEngine engine;
        engine.addImportPath(QStringLiteral(WILDOS_UI_QML_DIR));
        QQmlComponent component(&engine);
        component.setData("import QtQml\nimport WildOS.UI\nQtObject { property QtObject style: Style; property QtObject theme: Theme }", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        root->property("theme").value<QObject *>()->setProperty("appScheme", scheme);
        const QObject *style = root->property("style").value<QObject *>();
        QVERIFY(style);

        QCOMPARE(seeThrough(style), QStringList());
        setTransparency(true);
        QTRY_VERIFY(seeThrough(style).contains(QLatin1String("glassMenu")));
        QVERIFY(seeThrough(style).size() > 10);
        setTransparency(false);
        QTRY_COMPARE(seeThrough(style), QStringList());
    }
};

QTEST_MAIN(TransparencyTest)
#include "transparency_test.moc"
