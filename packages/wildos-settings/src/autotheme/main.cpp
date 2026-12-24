// wildos-auto-theme: switches between the light and dark themes at sunrise
// and sunset while Settings' theme is Automatic, and keeps the window title
// bars, the icons and the Plasma style (the glass of Start and the flyouts)
// in step with the colour scheme, the theme and stronger text on glass
// however they were changed (Settings, Welcome, the switch here). It also
// changes the wallpaper with the scheme for anyone who chose one for light
// mode and another for dark mode. Started with every session.

#include "sun.h"
#include "wallpaperpair.h"

#include <KConfig>
#include <KConfigGroup>
#include <KConfigWatcher>
#include <KSharedConfig>

#include <QColor>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

namespace
{
const QString darkScheme = QStringLiteral("WildOS");
const QString lightScheme = QStringLiteral("WildOSLight");
const QString contrastScheme = QStringLiteral("WildOSHighContrast");

const QString decorationGroup = QStringLiteral("org.kde.kdecoration2");
const QString darkDecoration = QStringLiteral("__aurorae__svg__WildOS");
const QString lightDecoration = QStringLiteral("__aurorae__svg__WildOSLight");

const QString darkIcons = QStringLiteral("WildOS-dark");
const QString lightIcons = QStringLiteral("WildOS");

const QString darkStyle = QStringLiteral("wildos");
const QString lightStyle = QStringLiteral("wildos-light");

bool hasStyle(const QString &name)
{
    return !QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("plasma/desktoptheme/%1/metadata.json").arg(name)).isEmpty();
}

// Light or dark goes by the window colour of the scheme applied, the rule
// the Wild OS apps and the Kvantum theme use: the scheme's name is only a
// label, and can be missing while its colours are there.
bool schemeIsLight(const KSharedConfigPtr &globals)
{
    const QStringList rgb = globals->group(QStringLiteral("Colors:Window")).readEntry("BackgroundNormal").split(QLatin1Char(','));
    if (rgb.size() >= 3) {
        return QColor(rgb[0].trimmed().toInt(), rgb[1].trimmed().toInt(), rgb[2].trimmed().toInt()).lightnessF() >= 0.5;
    }
    return globals->group(QStringLiteral("General")).readEntry("ColorScheme").contains(QLatin1String("Light"));
}

bool automatic()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    config->reparseConfiguration();
    return config->group(QStringLiteral("Theme")).readEntry("Mode") == QLatin1String("automatic");
}

class Switcher : public QObject
{
    Q_OBJECT

public:
    Switcher()
    {
        m_wildos = KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("wildosrc")));
        connect(m_wildos.data(), &KConfigWatcher::configChanged, this, &Switcher::check);
        connect(m_wildos.data(), &KConfigWatcher::configChanged, this, &Switcher::matchStyle);
        m_globals = KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("kdeglobals")));
        connect(m_globals.data(), &KConfigWatcher::configChanged, this, &Switcher::matchDecoration);
        connect(m_globals.data(), &KConfigWatcher::configChanged, this, &Switcher::matchIcons);
        connect(m_globals.data(), &KConfigWatcher::configChanged, this, &Switcher::matchStyle);
        connect(m_globals.data(), &KConfigWatcher::configChanged, this, &Switcher::matchWallpaper);

        // Checking once a minute also covers waking from sleep, a changed
        // time zone and a clock set by hand, which a timer aimed at the next
        // sunset would miss.
        m_tick.setInterval(60 * 1000);
        m_tick.setTimerType(Qt::VeryCoarseTimer);
        connect(&m_tick, &QTimer::timeout, this, &Switcher::check);
        // Also a backstop for a scheme written without telling anyone.
        connect(&m_tick, &QTimer::timeout, this, &Switcher::matchDecoration);
        connect(&m_tick, &QTimer::timeout, this, &Switcher::matchIcons);
        connect(&m_tick, &QTimer::timeout, this, &Switcher::matchStyle);
        connect(&m_tick, &QTimer::timeout, this, &Switcher::matchWallpaper);
        m_tick.start();

        QDBusConnection::systemBus().connect(QStringLiteral("org.freedesktop.login1"), QStringLiteral("/org/freedesktop/login1"),
                                             QStringLiteral("org.freedesktop.login1.Manager"), QStringLiteral("PrepareForSleep"), this,
                                             SLOT(check()));

        m_wallpaperRetry.setSingleShot(true);
        m_wallpaperRetry.setInterval(5000);
        connect(&m_wallpaperRetry, &QTimer::timeout, this, &Switcher::matchWallpaper);
        // A screen plugged back in shows the picture it had when it went,
        // which can be the other mode's. Plasma needs a moment to give it a
        // desktop.
        m_screens.setSingleShot(true);
        m_screens.setInterval(4000);
        connect(&m_screens, &QTimer::timeout, this, [this] {
            m_wallpaperAgain = true;
            matchWallpaper();
        });
        QDBusConnection::sessionBus().connect(QString(), QStringLiteral("/backend"), QStringLiteral("org.kde.kscreen.Backend"),
                                              QStringLiteral("configChanged"), &m_screens, SLOT(start()));

        refreshScheme();
        check();
        matchDecoration();
        matchIcons();
        matchStyle();
        matchWallpaper();
    }

    // Applying a colour scheme copies its colours into the user's own
    // kdeglobals, so an update that changes a Wild OS scheme (design v3 took
    // them from navy to neutral grey) never reaches anyone who applied it
    // before. plasma-apply-colorscheme will not reapply the scheme already
    // set, so when the user's window colour no longer matches the installed
    // scheme, its colours are copied over here and the accent is put back
    // the way Settings does it.
    void refreshScheme()
    {
        KSharedConfigPtr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
        KConfigGroup general = globals->group(QStringLiteral("General"));
        const QString scheme = general.readEntry("ColorScheme");
        if (!scheme.startsWith(QLatin1String("WildOS"))) {
            return;
        }
        const QString path = QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("color-schemes/%1.colors").arg(scheme));
        if (path.isEmpty()) {
            return;
        }
        KConfig installed(path, KConfig::SimpleConfig);
        const QString want = installed.group(QStringLiteral("Colors:Window")).readEntry("BackgroundNormal");
        const QString have = globals->group(QStringLiteral("Colors:Window")).readEntry("BackgroundNormal");
        if (want.isEmpty() || want == have) {
            return;
        }
        const QStringList groups = installed.groupList();
        for (const QString &name : groups) {
            if (!name.startsWith(QLatin1String("Colors:")) && name != QLatin1String("WM")) {
                continue;
            }
            const KConfigGroup from = installed.group(name);
            KConfigGroup to = globals->group(name);
            const QMap<QString, QString> entries = from.entryMap();
            for (auto it = entries.constBegin(); it != entries.constEnd(); ++it) {
                to.writeEntry(it.key(), it.value(), KConfig::Notify);
            }
            // Sub-groups such as [Colors:Header][Inactive].
            for (const QString &sub : from.groupList()) {
                KConfigGroup subTo = to.group(sub);
                const QMap<QString, QString> subEntries = from.group(sub).entryMap();
                for (auto it = subEntries.constBegin(); it != subEntries.constEnd(); ++it) {
                    subTo.writeEntry(it.key(), it.value(), KConfig::Notify);
                }
            }
        }
        globals->sync();
        const QString accent = general.readEntry("AccentColor");
        if (accent.isEmpty()) {
            return;
        }
        const QStringList rgb = accent.split(QLatin1Char(','));
        const QColor colour = rgb.size() >= 3 ? QColor(rgb[0].trimmed().toInt(), rgb[1].trimmed().toInt(), rgb[2].trimmed().toInt()) : QColor(accent);
        auto restore = new QProcess(this);
        connect(restore, &QProcess::finished, this, [restore, accent] {
            restore->deleteLater();
            KSharedConfigPtr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
            globals->reparseConfiguration();
            KConfigGroup general = globals->group(QStringLiteral("General"));
            general.writeEntry("AccentColor", accent, KConfig::Notify);
            general.writeEntry("LastUsedCustomAccentColor", accent, KConfig::Notify);
            globals->sync();
        });
        restore->start(QStringLiteral("plasma-apply-colorscheme"), {QStringLiteral("--accent-color"), colour.name(QColor::HexRgb)});
    }

    // Start, the flyouts and tooltips are drawn by the Plasma style, whose
    // glass is fixed in its frames, so each theme glass has a style of its
    // own (wildos-branding builds them) and the style follows the theme and
    // the mode: the theme's while the session is in the theme's mode, the
    // plain dark or light one otherwise, and its solid twin while stronger
    // text on glass is on. A style someone picked themselves is left alone.
    Q_SLOT void matchStyle()
    {
        if (m_styling) {
            // Asked again while a style goes on (stronger text switched on
            // and off quickly): look again once it is in.
            m_restyle = true;
            return;
        }
        KSharedConfigPtr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
        globals->reparseConfiguration();
        const bool light = schemeIsLight(globals) && globals->group(QStringLiteral("General")).readEntry("ColorScheme") != contrastScheme;

        QString wanted = light && hasStyle(lightStyle) ? lightStyle : darkStyle;
        KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
        wildos->reparseConfiguration();
        const QString id = wildos->group(QStringLiteral("Theme")).readEntry("Id", QStringLiteral("dawn"));
        QFile file(QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("wildos/themes/%1.json").arg(id)));
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject theme = QJsonDocument::fromJson(file.readAll()).object();
            const QString style = theme.value(QStringLiteral("desktopTheme")).toString();
            if ((theme.value(QStringLiteral("mode")).toString() == QLatin1String("light")) == light && !style.isEmpty() && hasStyle(style)) {
                wanted = style;
            }
        }
        // Settings > Accessibility > Stronger text on glass: the same style
        // with its glass made nearly solid.
        if (wildos->group(QStringLiteral("Accessibility")).readEntry("StrongerText", false) && hasStyle(wanted + QStringLiteral("-solid"))) {
            wanted += QStringLiteral("-solid");
        }

        KSharedConfigPtr plasmarc = KSharedConfig::openConfig(QStringLiteral("plasmarc"));
        plasmarc->reparseConfiguration();
        const QString current = plasmarc->group(QStringLiteral("Theme")).readEntry("name", darkStyle);
        if (current == wanted || (current != darkStyle && !current.startsWith(darkStyle + QLatin1Char('-')))) {
            return;
        }
        m_styling = true;
        auto process = new QProcess(this);
        connect(process, &QProcess::finished, this, [this, process] {
            process->deleteLater();
            m_styling = false;
            if (m_restyle) {
                m_restyle = false;
                matchStyle();
            }
        });
        process->start(QStringLiteral("plasma-apply-desktoptheme"), {wanted});
    }

    // The title bar is drawn by KWin from an Aurorae theme with fixed
    // colours, one for each scheme, so it is swapped with the scheme. A
    // decoration someone picked themselves is left alone.
    Q_SLOT void matchDecoration()
    {
        KSharedConfigPtr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
        globals->reparseConfiguration();
        const QString wanted = schemeIsLight(globals) ? lightDecoration : darkDecoration;
        KSharedConfigPtr kwin = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
        kwin->reparseConfiguration();
        KConfigGroup decoration = kwin->group(decorationGroup);
        const QString current = decoration.readEntry("theme", darkDecoration);
        if (current == wanted || (current != darkDecoration && current != lightDecoration)) {
            return;
        }
        decoration.writeEntry("theme", wanted);
        kwin->sync();
        QDBusConnection::sessionBus().asyncCall(
            QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/KWin"), QStringLiteral("org.kde.KWin"), QStringLiteral("reconfigure")));
    }

    // Fluent draws its small action and panel glyphs in one colour per
    // variant, so the Wild OS icons come as a light and a dark theme on the
    // matching Fluent one and swap with the scheme. High contrast is dark.
    // Icons someone picked themselves are left alone. A folder colour from
    // Settings > Colours is a small theme named after the light or dark one
    // (WildOS-blue, WildOS-dark-blue), and keeps its colour across the swap.
    Q_SLOT void matchIcons()
    {
        if (m_iconing) {
            return;
        }
        KSharedConfigPtr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
        globals->reparseConfiguration();
        const bool light = schemeIsLight(globals) && globals->group(QStringLiteral("General")).readEntry("ColorScheme") != contrastScheme;
        const QString current = globals->group(QStringLiteral("Icons")).readEntry("Theme", darkIcons);
        QString folders;
        if (current.startsWith(darkIcons)) {
            folders = current.mid(darkIcons.size());
        } else if (current.startsWith(lightIcons)) {
            folders = current.mid(lightIcons.size());
        } else {
            return;
        }
        if (!folders.isEmpty() && !folders.startsWith(QLatin1Char('-'))) {
            return;
        }
        const QString wanted = (light ? lightIcons : darkIcons) + folders;
        if (current == wanted) {
            return;
        }
        // plasma-changeicons also clears the icon cache and tells every
        // running app, which a bare kdeglobals write does not.
        const QString tool = QStandardPaths::findExecutable(QStringLiteral("plasma-changeicons"),
                                                            {QStringLiteral("/usr/lib/x86_64-linux-gnu/libexec"),
                                                             QStringLiteral("/usr/lib/aarch64-linux-gnu/libexec"),
                                                             QStringLiteral("/usr/libexec")});
        if (tool.isEmpty()) {
            globals->group(QStringLiteral("Icons")).writeEntry("Theme", wanted, KConfig::Notify);
            globals->sync();
            return;
        }
        m_iconing = true;
        auto process = new QProcess(this);
        connect(process, &QProcess::finished, this, [this, process] {
            process->deleteLater();
            m_iconing = false;
        });
        process->start(tool, {wanted});
    }

    // The pair chosen in Settings > Personalisation > Background. Only a
    // change of mode (or a screen arriving) touches the desktop, so a picture
    // someone sets in between stays until then.
    Q_SLOT void matchWallpaper()
    {
        if (m_wallpapering) {
            return;
        }
        const WallpaperPair::Pair pair = WallpaperPair::read();
        const bool light = WallpaperPair::lightMode();
        const bool changed = light != pair.lightShown;
        if (!pair.on || (!changed && !m_wallpaperAgain)) {
            m_wallpaperAgain = false;
            return;
        }
        // A picture that has gone (a drive not plugged in) would leave the
        // desktop black.
        if (!QFileInfo::exists(pair.picture(light))) {
            return;
        }
        m_wallpaperAgain = false;
        m_wallpapering = true;
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.plasmashell"), QStringLiteral("/PlasmaShell"),
                                                      QStringLiteral("org.kde.PlasmaShell"), QStringLiteral("evaluateScript"));
        message << WallpaperPair::switchScript(pair, light, changed, WallpaperPair::pluginFor(pair.picture(light)));
        message.setAutoStartService(false);
        auto watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, light, changed] {
            watcher->deleteLater();
            m_wallpapering = false;
            const QDBusPendingReply<QString> reply = *watcher;
            QString adopted;
            if (reply.isError() || !WallpaperPair::readAnswer(reply.value(), &adopted)) {
                // This starts before Plasma does at sign-in.
                m_wallpaperAgain = !changed;
                m_wallpaperRetry.start();
                return;
            }
            if (changed) {
                WallpaperPair::Pair now = WallpaperPair::read();
                if (!adopted.isEmpty()) {
                    (light ? now.dark : now.light) = adopted;
                }
                now.lightShown = light;
                WallpaperPair::write(now);
            }
            // The theme may have been changed back meanwhile.
            matchWallpaper();
        });
    }

    Q_SLOT void check()
    {
        if (m_applying || !automatic()) {
            return;
        }
        const QString wanted = Sun::isLight(QDateTime::currentDateTime()) ? lightScheme : darkScheme;
        if (QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("color-schemes/%1.colors").arg(wanted)).isEmpty()) {
            return;
        }
        KSharedConfigPtr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
        globals->reparseConfiguration();
        // High contrast (Settings > Accessibility) is not a time of day
        // choice; it stays until it is turned off, which brings the
        // automatic theme back.
        if (globals->group(QStringLiteral("General")).readEntry("ColorScheme") == contrastScheme) {
            return;
        }
        if (schemeIsLight(globals) == (wanted == lightScheme)) {
            return;
        }
        apply(wanted, globals->group(QStringLiteral("General")).readEntry("AccentColor"));
    }

private:
    // As Settings does it: the tool resets the accent key, so the accent
    // goes back on afterwards with the tool's own accent option, and then
    // the key Wild OS widgets read.
    void apply(const QString &scheme, const QString &accent)
    {
        m_applying = true;
        auto process = new QProcess(this);
        connect(process, &QProcess::finished, this, [this, process, accent] {
            process->deleteLater();
            if (accent.isEmpty()) {
                m_applying = false;
                return;
            }
            const QStringList rgb = accent.split(QLatin1Char(','));
            const QColor colour = rgb.size() >= 3 ? QColor(rgb[0].trimmed().toInt(), rgb[1].trimmed().toInt(), rgb[2].trimmed().toInt()) : QColor(accent);
            auto restore = new QProcess(this);
            connect(restore, &QProcess::finished, this, [this, restore, accent] {
                restore->deleteLater();
                KSharedConfigPtr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
                globals->reparseConfiguration();
                KConfigGroup general = globals->group(QStringLiteral("General"));
                general.writeEntry("AccentColor", accent, KConfig::Notify);
                general.writeEntry("LastUsedCustomAccentColor", accent, KConfig::Notify);
                globals->sync();
                m_applying = false;
            });
            restore->start(QStringLiteral("plasma-apply-colorscheme"), {QStringLiteral("--accent-color"), colour.name(QColor::HexRgb)});
        });
        process->start(QStringLiteral("plasma-apply-colorscheme"), {scheme});
    }

    KConfigWatcher::Ptr m_wildos;
    KConfigWatcher::Ptr m_globals;
    QTimer m_tick;
    QTimer m_wallpaperRetry;
    QTimer m_screens;
    bool m_applying = false;
    bool m_styling = false;
    bool m_iconing = false;
    bool m_restyle = false;
    bool m_wallpapering = false;
    bool m_wallpaperAgain = false;
};
}

// wildos-auto-theme --set dark|light: the theme by hand, for quick settings.
// Like Settings it ends automatic switching and keeps the accent; the one
// running in the session brings the rest in step.
int setTheme(const QString &mode)
{
    const bool light = mode == QLatin1String("light");
    if (!light && mode != QLatin1String("dark")) {
        return 2;
    }
    const QString scheme = light ? lightScheme : darkScheme;
    KSharedConfigPtr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
    KConfigGroup general = globals->group(QStringLiteral("General"));
    // High contrast is Accessibility's to turn off.
    if (general.readEntry("ColorScheme") == contrastScheme
        || QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("color-schemes/%1.colors").arg(scheme)).isEmpty()) {
        return 1;
    }
    const QString accent = general.readEntry("AccentColor");
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(QStringLiteral("Theme")).writeEntry("Mode", mode, KConfig::Notify);
    wildos->sync();
    const QString tool = QStringLiteral("plasma-apply-colorscheme");
    if (QProcess::execute(tool, {scheme}) != 0) {
        return 1;
    }
    if (accent.isEmpty()) {
        return 0;
    }
    const QStringList rgb = accent.split(QLatin1Char(','));
    const QColor colour = rgb.size() >= 3 ? QColor(rgb[0].trimmed().toInt(), rgb[1].trimmed().toInt(), rgb[2].trimmed().toInt()) : QColor(accent);
    QProcess::execute(tool, {QStringLiteral("--accent-color"), colour.name(QColor::HexRgb)});
    globals->reparseConfiguration();
    general.writeEntry("AccentColor", accent, KConfig::Notify);
    general.writeEntry("LastUsedCustomAccentColor", accent, KConfig::Notify);
    globals->sync();
    return 0;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("wildos-auto-theme"));
    const QStringList arguments = app.arguments();
    if (arguments.value(1) == QLatin1String("--set")) {
        return setTheme(arguments.value(2));
    }
    Switcher switcher;
    return app.exec();
}

#include "main.moc"
