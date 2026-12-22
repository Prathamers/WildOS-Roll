#include "clipboardhistory.h"

#include <KConfigGroup>
#include <QProcess>

namespace
{
const QString groupName = QStringLiteral("History");
}

ClipboardHistory::ClipboardHistory(QObject *parent)
    : QObject(parent)
    , m_config(KSharedConfig::openConfig(QStringLiteral("wildosclipboardrc")))
    , m_watcher(KConfigWatcher::create(m_config))
{
    read();
    connect(m_watcher.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == groupName) {
            read();
        }
    });
}

void ClipboardHistory::read()
{
    const bool on = m_config->group(groupName).readEntry("Enabled", true);
    if (on != m_on) {
        m_on = on;
        Q_EMIT changed();
    }
}

void ClipboardHistory::setOn(bool on)
{
    if (on == m_on) {
        return;
    }
    m_on = on;
    m_config->group(groupName).writeEntry("Enabled", on, KConfig::Notify);
    m_config->sync();
    Q_EMIT changed();
}

void ClipboardHistory::clear()
{
    QProcess::startDetached(QStringLiteral("wildos-clipboard"), {QStringLiteral("--clear-history")});
}
