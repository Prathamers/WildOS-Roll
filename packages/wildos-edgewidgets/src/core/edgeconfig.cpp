#include "edgeconfig.h"

#include <KConfigGroup>

namespace
{
const QString fileName = QStringLiteral("wildosedgewidgetsrc");
const QString general = QStringLiteral("General");
const QString displays = QStringLiteral("Display");
const QString widgets = QStringLiteral("Widget");

// Config keys and the names QML uses for the same edges.
const QList<std::pair<QString, QString>> edges = {
    {QStringLiteral("Top"), QStringLiteral("top")},
    {QStringLiteral("Bottom"), QStringLiteral("bottom")},
    {QStringLiteral("Left"), QStringLiteral("left")},
    {QStringLiteral("Right"), QStringLiteral("right")},
};

// Kept apart from the ids, so a version without sizes still reads the
// layout and shows every widget.
const QString sizesKey = QStringLiteral("Sizes");
const QString sizesName = QStringLiteral("sizes");

const QStringList defaultRight = {
    QStringLiteral("clock"), QStringLiteral("weather"), QStringLiteral("calendar"), QStringLiteral("processor"), QStringLiteral("memory"),
};
}

EdgeConfig *EdgeConfig::instance()
{
    static EdgeConfig *config = new EdgeConfig;
    return config;
}

EdgeConfig *EdgeConfig::create(QQmlEngine *, QJSEngine *)
{
    auto *config = instance();
    QJSEngine::setObjectOwnership(config, QJSEngine::CppOwnership);
    return config;
}

bool EdgeConfig::readEnabled()
{
    return KSharedConfig::openConfig(fileName, KConfig::SimpleConfig)->group(general).readEntry("Enabled", false);
}

EdgeConfig::EdgeConfig(QObject *parent)
    : QObject(parent)
    , m_config(KSharedConfig::openConfig(fileName, KConfig::SimpleConfig))
    , m_watcher(KConfigWatcher::create(m_config))
{
    readGeneral();
    connect(m_watcher.data(), &KConfigWatcher::configChanged, this, &EdgeConfig::reread);
}

void EdgeConfig::readGeneral()
{
    const KConfigGroup group = m_config->group(general);
    const bool enabled = group.readEntry("Enabled", false);
    const bool bare = group.readEntry("Style", QStringLiteral("cards")) == QLatin1String("bare");
    const bool lively = group.readEntry("Colours", QStringLiteral("lively")) != QLatin1String("theme");
    const bool reserve = group.readEntry("Reserve", false);
    if (enabled != m_enabled || bare != m_bare || lively != m_lively || reserve != m_reserve) {
        m_enabled = enabled;
        m_bare = bare;
        m_lively = lively;
        m_reserve = reserve;
        Q_EMIT settingsChanged();
    }
}

void EdgeConfig::setEnabled(bool on)
{
    if (on == m_enabled) {
        return;
    }
    m_config->group(general).writeEntry("Enabled", on, KConfig::Notify);
    m_config->sync();
    m_enabled = on;
    Q_EMIT settingsChanged();
}

void EdgeConfig::reread(const KConfigGroup &group, const QByteArrayList &names)
{
    // The watcher has already reparsed the file by the time it calls.
    if (group.name() == general) {
        readGeneral();
        return;
    }
    if (group.parent().name() == widgets) {
        for (const QByteArray &key : names) {
            Q_EMIT widgetSettingChanged(group.name(), QString::fromUtf8(key));
        }
        return;
    }
    const QStringList known = m_layouts.keys();
    for (const QString &display : known) {
        const QVariantMap now = readLayout(display);
        if (now != m_layouts.value(display)) {
            m_layouts.insert(display, now);
            Q_EMIT layoutChanged(display);
        }
    }
}

QVariantMap EdgeConfig::readLayout(const QString &display) const
{
    const KConfigGroup group = m_config->group(displays).group(display);
    QVariantMap layout;
    for (const auto &[key, edge] : edges) {
        layout.insert(edge, group.readEntry(key, QStringList()));
    }
    QVariantMap sizes;
    const QStringList entries = group.readEntry(sizesKey, QStringList());
    for (const QString &entry : entries) {
        const qsizetype colon = entry.lastIndexOf(QLatin1Char(':'));
        if (colon > 0) {
            sizes.insert(entry.left(colon), entry.mid(colon + 1));
        }
    }
    layout.insert(sizesName, sizes);
    return layout;
}

QVariantMap EdgeConfig::layout(const QString &display)
{
    const QVariantMap now = readLayout(display);
    m_layouts.insert(display, now);
    return now;
}

void EdgeConfig::setLayout(const QString &display, const QVariantMap &layout)
{
    if (display.isEmpty()) {
        return;
    }
    KConfigGroup group = m_config->group(displays).group(display);
    QVariantMap clean;
    QStringList placed;
    for (const auto &[key, edge] : edges) {
        const QStringList ids = layout.value(edge).toStringList();
        // Always written, even when empty, so a display that has been set up
        // is never mistaken for a new one.
        group.writeEntry(key, ids, KConfig::Notify);
        clean.insert(edge, ids);
        placed << ids;
    }
    const QVariantMap wanted = layout.value(sizesName).toMap();
    QVariantMap sizes;
    QStringList entries;
    for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
        const QString size = it.value().toString();
        if (placed.contains(it.key()) && (size == QLatin1String("small") || size == QLatin1String("large"))) {
            sizes.insert(it.key(), size);
            entries << it.key() + QLatin1Char(':') + size;
        }
    }
    if (entries.isEmpty()) {
        group.deleteEntry(sizesKey, KConfig::Notify);
    } else {
        group.writeEntry(sizesKey, entries, KConfig::Notify);
    }
    clean.insert(sizesName, sizes);
    m_config->sync();
    if (clean != m_layouts.value(display)) {
        m_layouts.insert(display, clean);
        Q_EMIT layoutChanged(display);
    }
}

QVariant EdgeConfig::widgetSetting(const QString &id, const QString &key, const QVariant &fallback) const
{
    const KConfigGroup group = m_config->group(widgets).group(id);
    if (!group.hasKey(key)) {
        return fallback;
    }
    return fallback.isValid() ? group.readEntry(key, fallback) : QVariant(group.readEntry(key, QString()));
}

void EdgeConfig::setWidgetSetting(const QString &id, const QString &key, const QVariant &value)
{
    KConfigGroup group = m_config->group(widgets).group(id);
    group.writeEntry(key, value, KConfig::Notify);
    m_config->sync();
    Q_EMIT widgetSettingChanged(id, key);
}

void EdgeConfig::seedFirstRun(const QString &display)
{
    if (display.isEmpty() || m_config->group(displays).exists()) {
        return;
    }
    setLayout(display,
              {{QStringLiteral("top"), QStringList()},
               {QStringLiteral("bottom"), QStringList()},
               {QStringLiteral("left"), QStringList()},
               {QStringLiteral("right"), defaultRight}});
}
