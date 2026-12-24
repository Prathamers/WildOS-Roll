#include "edgewidgets.h"

#include <KConfigGroup>
#include <QDBusPendingCall>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QFile>

namespace
{
const QString unit = QStringLiteral("wildos-edgewidgets.service");
const QString general = QStringLiteral("General");
}

EdgeWidgets::EdgeWidgets(QObject *parent)
    : QObject(parent)
    , m_config(KSharedConfig::openConfig(QStringLiteral("wildosedgewidgetsrc"), KConfig::SimpleConfig))
    , m_watcher(KConfigWatcher::create(m_config))
{
    read();
    // Edit widgets on the desktop turns them on behind this page's back.
    connect(m_watcher.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == general) {
            read();
        }
    });
}

bool EdgeWidgets::installed() const
{
    return QFile::exists(QStringLiteral("/usr/bin/wildos-edgewidgets"));
}

void EdgeWidgets::read()
{
    const KConfigGroup group = m_config->group(general);
    const bool enabled = group.readEntry("Enabled", false);
    const QString style = group.readEntry("Style", QStringLiteral("cards")) == QLatin1String("bare") ? QStringLiteral("bare") : QStringLiteral("cards");
    const QString colours = group.readEntry("Colours", QStringLiteral("lively")) == QLatin1String("theme") ? QStringLiteral("theme") : QStringLiteral("lively");
    const bool reserve = group.readEntry("Reserve", false);
    if (enabled != m_enabled || style != m_style || colours != m_colours || reserve != m_reserve) {
        m_enabled = enabled;
        m_style = style;
        m_colours = colours;
        m_reserve = reserve;
        Q_EMIT changed();
    }
}

void EdgeWidgets::write(const char *key, const QVariant &value)
{
    m_config->group(general).writeEntry(key, value, KConfig::Notify);
    m_config->sync();
}

void EdgeWidgets::startService(bool on)
{
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.systemd1"), QStringLiteral("/org/freedesktop/systemd1"),
                                                  QStringLiteral("org.freedesktop.systemd1.Manager"),
                                                  on ? QStringLiteral("StartUnit") : QStringLiteral("StopUnit"));
    message << unit << QStringLiteral("replace");
    QDBusConnection::sessionBus().asyncCall(message);
}

void EdgeWidgets::setEnabled(bool on)
{
    if (on == m_enabled) {
        return;
    }
    // Written before the service starts: its start condition reads it.
    write("Enabled", on);
    m_enabled = on;
    // Docked windows fill the screen, so widgets that windows cover would
    // stay under them; with docking on, windows stop at the widgets.
    if (on && !m_reserve && KSharedConfig::openConfig(QStringLiteral("kwinrc"))->group(QStringLiteral("Plugins")).readEntry("wildos_dockedEnabled", false)) {
        m_config->reparseConfiguration();
        write("Reserve", true);
        m_config->group(general).writeEntry("ReserveForDocked", true);
        m_config->sync();
        m_reserve = true;
    }
    Q_EMIT changed();
    startService(on);
}

void EdgeWidgets::setStyle(const QString &style)
{
    const QString value = style == QLatin1String("bare") ? QStringLiteral("bare") : QStringLiteral("cards");
    if (value == m_style) {
        return;
    }
    write("Style", value);
    m_style = value;
    Q_EMIT changed();
}

void EdgeWidgets::setColours(const QString &colours)
{
    const QString value = colours == QLatin1String("theme") ? QStringLiteral("theme") : QStringLiteral("lively");
    if (value == m_colours) {
        return;
    }
    write("Colours", value);
    m_colours = value;
    Q_EMIT changed();
}

void EdgeWidgets::setReserve(bool on)
{
    if (on == m_reserve) {
        return;
    }
    write("Reserve", on);
    // Chosen here, so turning docked windows off later leaves it alone.
    m_config->group(general).deleteEntry("ReserveForDocked");
    m_config->sync();
    m_reserve = on;
    Q_EMIT changed();
}

void EdgeWidgets::edit()
{
    if (!m_enabled) {
        write("Enabled", true);
        m_enabled = true;
        Q_EMIT changed();
    }
    // The app's D-Bus activation file starts its service if it is not
    // running yet.
    QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(QStringLiteral("org.wildos.EdgeWidgets"),
                                                                           QStringLiteral("/org/wildos/EdgeWidgets"),
                                                                           QStringLiteral("org.wildos.EdgeWidgets"), QStringLiteral("Edit")));
}
