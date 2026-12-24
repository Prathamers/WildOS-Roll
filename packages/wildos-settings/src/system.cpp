#include "system.h"
#include "osbuild.h"
#include "themes.h"
#include "updateschedule.h"

#include <KConfig>
#include <KConfigGroup>
#include <KPluginMetaData>
#include <KConfigWatcher>
#include <KSharedConfig>
#include <KUser>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <memory>

namespace
{
const QString statusTool = QStringLiteral("/usr/libexec/wildos/security-status");
const QString defaultWallpaper = QStringLiteral("/usr/share/wallpapers/WildOS");

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll()).trimmed();
}

// Firmware fills unset DMI fields with placeholders that mean nothing to
// anyone reading the About page.
bool meaningfulDmi(const QString &value)
{
    static const QStringList placeholders = {
        QStringLiteral("to be filled by o.e.m."), QStringLiteral("system product name"),
        QStringLiteral("system manufacturer"), QStringLiteral("default string"),
        QStringLiteral("not specified"), QStringLiteral("none"), QStringLiteral("o.e.m."),
    };
    return !value.isEmpty() && !placeholders.contains(value.toLower());
}

QString localPath(const QString &urlOrPath)
{
    QString path = urlOrPath.startsWith(QLatin1String("file:")) ? QUrl(urlOrPath).toLocalFile() : urlOrPath;
    while (path.length() > 1 && path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    return path;
}

// A wallpaper package holds the same photo at many sizes; the largest is the
// one to hand to anything that wants a single file.
QString largestImage(const QString &package)
{
    QDir images(package + QStringLiteral("/contents/images"));
    QString best;
    qint64 bestPixels = 0;
    const auto entries = images.entryList(QDir::Files);
    for (const QString &name : entries) {
        const auto match = QRegularExpression(QStringLiteral("^(\\d+)x(\\d+)")).match(name);
        const qint64 pixels = match.hasMatch() ? match.captured(1).toLongLong() * match.captured(2).toLongLong() : 1;
        if (pixels > bestPixels) {
            bestPixels = pixels;
            best = images.filePath(name);
        }
    }
    return best;
}

QString thumbnailFor(const QString &path)
{
    if (QFileInfo(path).isFile()) {
        return QUrl::fromLocalFile(path).toString();
    }
    for (const QString &name : {QStringLiteral("screenshot.jpg"), QStringLiteral("screenshot.png")}) {
        const QString shot = path + QStringLiteral("/contents/") + name;
        if (QFile::exists(shot)) {
            return QUrl::fromLocalFile(shot).toString();
        }
    }
    QDir images(path + QStringLiteral("/contents/images"));
    QString smallest;
    qint64 smallestPixels = std::numeric_limits<qint64>::max();
    const auto entries = images.entryList(QDir::Files);
    for (const QString &name : entries) {
        const auto match = QRegularExpression(QStringLiteral("^(\\d+)x(\\d+)")).match(name);
        const qint64 pixels = match.hasMatch() ? match.captured(1).toLongLong() * match.captured(2).toLongLong() : 0;
        // Anything narrower than a thumbnail would look soft when scaled up.
        if (pixels >= 1280 * 720 && pixels < smallestPixels) {
            smallestPixels = pixels;
            smallest = images.filePath(name);
        }
    }
    if (smallest.isEmpty()) {
        smallest = largestImage(path);
    }
    return smallest.isEmpty() ? QString() : QUrl::fromLocalFile(smallest).toString();
}

QString packageName(const QString &path)
{
    QFile metadata(path + QStringLiteral("/metadata.json"));
    if (metadata.open(QIODevice::ReadOnly)) {
        // KPlugin.Name, not the first "Name" in the file, which is the
        // photographer's in the Authors list.
        const QString name = QJsonDocument::fromJson(metadata.readAll()).object().value(QStringLiteral("KPlugin")).toObject().value(QStringLiteral("Name")).toString();
        if (!name.isEmpty()) {
            return name;
        }
    }
    return QFileInfo(path).completeBaseName();
}
}

System::System(QObject *parent)
    : QObject(parent)
{
    readOsRelease();
    readHardware();
    readAccent();
    readFolderColour();
    readColourScheme();
    readWallpaper();
    readLockWallpaper();
    readTaskbar();
    readTaskbarLayout();
    readTopBarConfig();
    readTextScale();
    refreshUpdatePolicy();
    refreshSecurity();
    readProtectionLevel();
    {
        KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
        m_taskbarFloating = wildos->group(QStringLiteral("Taskbar")).readEntry("Style") == QLatin1String("floating");
        m_taskbarPosition = wildos->group(QStringLiteral("Taskbar")).readEntry("Position", QStringLiteral("bottom"));
        if (!QStringList{QStringLiteral("top"), QStringLiteral("left"), QStringLiteral("right")}.contains(m_taskbarPosition)) {
            m_taskbarPosition = QStringLiteral("bottom");
        }
        m_taskbarTop = m_taskbarPosition == QLatin1String("top");
    }

    // The users page and other tools change the picture and name through
    // AccountsService, which announces each change on the user's object.
    QDBusConnection::systemBus().connect(QStringLiteral("org.freedesktop.Accounts"),
                                         QStringLiteral("/org/freedesktop/Accounts/User%1").arg(KUserId::currentUserId().nativeId()),
                                         QStringLiteral("org.freedesktop.Accounts.User"),
                                         QStringLiteral("Changed"),
                                         this,
                                         SIGNAL(userChanged()));

    // The accent can also change from the panel or another Settings window;
    // follow it so this window never shows a stale colour.
    m_globals = KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("kdeglobals")));
    if (m_globals) {
        connect(m_globals.data(), &KConfigWatcher::configChanged, this, [this] {
            readAccent();
            readFolderColour();
            readColourScheme();
            readTextScale();
        });
    }

    // The bar writes its layout to wildosrc when edit mode is saved; the
    // size previews here draw it.
    m_wildos = KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("wildosrc")));
    if (m_wildos) {
        connect(m_wildos.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
            readTopBarConfig();
            if (group.name() == QLatin1String("ModeWallpaper")) {
                // wildos-auto-theme has changed the desktop with the theme.
                m_wallpaperPair = WallpaperPair::read();
                if (m_wallpaperPair.on && !m_slideshow) {
                    m_wallpaper = m_wallpaperPair.picture(m_wallpaperPair.lightShown);
                }
                Q_EMIT wallpaperChanged();
            }
            if (group.name() == QLatin1String("Taskbar")) {
                Q_EMIT taskbarSizeChanged();
                Q_EMIT taskbarTransparencyChanged();
                // The taskbar's own menu moves it too.
                QString position = group.readEntry("Position", QStringLiteral("bottom"));
                if (!QStringList{QStringLiteral("top"), QStringLiteral("left"), QStringLiteral("right")}.contains(position)) {
                    position = QStringLiteral("bottom");
                }
                if (position != m_taskbarPosition) {
                    m_taskbarPosition = position;
                    m_taskbarTop = position == QLatin1String("top");
                    Q_EMIT taskbarTopChanged();
                }
            }
        });
    }
}

void System::readOsRelease()
{
    // wildos-base installs its own copy here, whatever /etc/os-release and
    // the base-files diversion say.
    QString text = readFile(QStringLiteral("/usr/lib/wildos/os-release"));
    if (text.isEmpty()) {
        text = readFile(QStringLiteral("/etc/os-release"));
    }
    if (text.isEmpty()) {
        text = readFile(QStringLiteral("/usr/lib/os-release"));
    }
    QHash<QString, QString> values;
    const auto lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq > 0) {
            QString value = line.mid(eq + 1).trimmed();
            if (value.size() >= 2 && (value.startsWith(QLatin1Char('"')) || value.startsWith(QLatin1Char('\'')))) {
                value = value.mid(1, value.size() - 2);
            }
            values.insert(line.left(eq).trimmed(), value);
        }
    }
    // Where the release file is not Wild OS's own (the diversion missing,
    // or Settings running elsewhere), the product is still Wild OS and the
    // other system's name and version are not shown.
    if (values.value(QStringLiteral("ID")) != QLatin1String("wildos")) {
        m_osName = QStringLiteral("Wild OS");
        m_osVersion.clear();
        return;
    }
    m_osName = values.value(QStringLiteral("NAME"), QStringLiteral("Wild OS"));
    m_osVersion = values.value(QStringLiteral("VERSION"), values.value(QStringLiteral("VERSION_ID")));
}

void System::readHardware()
{
    const QString vendor = readFile(QStringLiteral("/sys/class/dmi/id/sys_vendor"));
    const QString product = readFile(QStringLiteral("/sys/class/dmi/id/product_name"));
    QStringList model;
    if (meaningfulDmi(vendor)) {
        model << vendor;
    }
    if (meaningfulDmi(product) && !product.startsWith(vendor)) {
        model << product;
    } else if (meaningfulDmi(product)) {
        model = {product};
    }
    m_deviceModel = model.join(QLatin1Char(' '));

    const QString cpuinfo = readFile(QStringLiteral("/proc/cpuinfo"));
    const auto cpuName = QRegularExpression(QStringLiteral("^model name\\s*:\\s*(.+)$"), QRegularExpression::MultilineOption).match(cpuinfo);
    const int threads = cpuinfo.count(QRegularExpression(QStringLiteral("^processor\\s*:"), QRegularExpression::MultilineOption));
    if (cpuName.hasMatch()) {
        m_processor = cpuName.captured(1).simplified();
    }
    if (threads > 0) {
        const QString count = threads == 1 ? tr("1 thread") : tr("%1 threads").arg(threads);
        m_processor = m_processor.isEmpty() ? count : QStringLiteral("%1, %2").arg(m_processor, count);
    }

    const auto memTotal = QRegularExpression(QStringLiteral("^MemTotal:\\s*(\\d+)"), QRegularExpression::MultilineOption)
                              .match(readFile(QStringLiteral("/proc/meminfo")));
    if (memTotal.hasMatch()) {
        const double gib = memTotal.captured(1).toDouble() / (1024.0 * 1024.0);
        m_memory = tr("%1 GB usable").arg(QLocale::system().toString(gib, 'f', 1));
    }
}

QString System::kernel() const
{
    // "6.12.48+deb13-amd64" names the distribution it was built for; the
    // version number alone is what someone helping you needs.
    static const QRegularExpression number(QStringLiteral("^\\d+(\\.\\d+)+"));
    const QString full = QSysInfo::kernelVersion();
    const auto match = number.match(full);
    return match.hasMatch() ? match.captured(0) : full;
}

int System::osBuild() const
{
    return OsBuild::installed();
}

QString System::architecture() const
{
    const QString arch = QSysInfo::currentCpuArchitecture();
    if (arch == QLatin1String("x86_64")) {
        return tr("64-bit, x64 processor");
    }
    if (arch == QLatin1String("arm64")) {
        return tr("64-bit, Arm processor");
    }
    return arch;
}

namespace
{
// The live session runs from the USB stick: its disk and its "installed on"
// date are the stick's, not this PC's.
bool liveSession()
{
    return QFileInfo::exists(QStringLiteral("/run/initramfs/live"));
}

// "AMD/ATI" and "Intel Corporation" as people say them.
QString shortVendor(const QString &vendor)
{
    if (vendor.contains(QLatin1String("NVIDIA"), Qt::CaseInsensitive)) {
        return QStringLiteral("NVIDIA");
    }
    if (vendor.contains(QLatin1String("AMD"), Qt::CaseInsensitive) || vendor.contains(QLatin1String("ATI"))) {
        return QStringLiteral("AMD");
    }
    if (vendor.contains(QLatin1String("Intel"), Qt::CaseInsensitive)) {
        return QStringLiteral("Intel");
    }
    return vendor.section(QLatin1Char(' '), 0, 0);
}

// Sizes the way Windows' About shows them: whole gigabytes, or terabytes
// with one decimal past 1000 GB.
QString aboutSize(qint64 bytes)
{
    const double gb = bytes / (1024.0 * 1024.0 * 1024.0);
    if (gb >= 1000) {
        return System::tr("%1 TB").arg(QLocale::system().toString(gb / 1024.0, 'f', 1));
    }
    return System::tr("%1 GB").arg(qRound(gb));
}
}

QString System::graphicsCard() const
{
    static const QString cards = [] {
        // Every display controller (PCI class 0x03), by the marketing name
        // in brackets when lspci knows it: "Intel Iris Xe Graphics",
        // "NVIDIA GeForce RTX 3090".
        QStringList names;
        QProcess lspci;
        lspci.start(QStringLiteral("lspci"), {QStringLiteral("-mm")});
        if (!lspci.waitForFinished(3000)) {
            return QString();
        }
        static const QRegularExpression quoted(QStringLiteral("\"([^\"]*)\""));
        static const QRegularExpression bracket(QStringLiteral("\\[([^\\]]+)\\]"));
        const QStringList lines = QString::fromUtf8(lspci.readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            QStringList fields;
            for (auto it = quoted.globalMatch(line); it.hasNext();) {
                fields << it.next().captured(1);
            }
            if (fields.size() < 3 || !(fields.at(0).startsWith(QLatin1String("VGA")) || fields.at(0).startsWith(QLatin1String("3D"))
                                       || fields.at(0).startsWith(QLatin1String("Display")))) {
                continue;
            }
            const auto match = bracket.match(fields.at(2));
            const QString model = match.hasMatch() ? match.captured(1) : fields.at(2);
            const QString vendor = shortVendor(fields.at(1));
            const QString name = model.startsWith(vendor) ? model : vendor + QLatin1Char(' ') + model;
            if (!names.contains(name)) {
                names << name;
            }
        }
        return names.join(QStringLiteral(", "));
    }();
    return cards;
}

QString System::storage() const
{
    if (liveSession()) {
        return {};
    }
    const QStorageInfo root = QStorageInfo::root();
    if (!root.isValid() || root.bytesTotal() <= 0) {
        return {};
    }
    return tr("%1, %2 free").arg(aboutSize(root.bytesTotal()), aboutSize(root.bytesAvailable()));
}

QString System::penAndTouch() const
{
    static const QString words = [] {
        // udev's own reading of each input device, from its database in
        // /run/udev/data (c<major>:<minor> per device node).
        bool touch = false;
        bool pen = false;
        const QDir input(QStringLiteral("/sys/class/input"));
        for (const QString &node : input.entryList({QStringLiteral("event*")}, QDir::Dirs | QDir::System)) {
            const QString dev = readFile(input.filePath(node) + QStringLiteral("/dev")).trimmed();
            if (dev.isEmpty()) {
                continue;
            }
            const QString data = readFile(QStringLiteral("/run/udev/data/c") + dev);
            touch = touch || data.contains(QLatin1String("E:ID_INPUT_TOUCHSCREEN=1"));
            pen = pen || (data.contains(QLatin1String("E:ID_INPUT_TABLET=1")) && !data.contains(QLatin1String("E:ID_INPUT_MOUSE=1")));
        }
        if (touch && pen) {
            return System::tr("Pen and touch");
        }
        if (touch) {
            return System::tr("Touch");
        }
        if (pen) {
            return System::tr("Pen");
        }
        return System::tr("No pen or touch input");
    }();
    return words;
}

QString System::installedOn() const
{
    // The day the root was made: the installer creates it, and on Btrfs it
    // is the @ subvolume, which restoring a restore point keeps.
    if (liveSession()) {
        return {};
    }
    const QDateTime born = QFileInfo(QStringLiteral("/")).birthTime();
    return born.isValid() ? QLocale::system().toString(born.date(), QLocale::ShortFormat) : QString();
}

QString System::secureBoot() const
{
    if (!QFileInfo::exists(QStringLiteral("/sys/firmware/efi"))) {
        return QStringLiteral("na");
    }
    QFile var(QStringLiteral("/sys/firmware/efi/efivars/SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c"));
    if (!var.open(QIODevice::ReadOnly)) {
        return QStringLiteral("off");
    }
    // Four bytes of attributes come before the one-byte value.
    const QByteArray data = var.readAll();
    return data.size() >= 5 && data.at(4) == 1 ? QStringLiteral("on") : QStringLiteral("off");
}

QString System::hostName() const
{
    return m_hostName.isEmpty() ? QSysInfo::machineHostName() : m_hostName;
}

void System::renameHost(const QString &name)
{
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.hostname1"),
                                                  QStringLiteral("/org/freedesktop/hostname1"),
                                                  QStringLiteral("org.freedesktop.hostname1"),
                                                  QStringLiteral("SetStaticHostname"));
    // "true" lets polkit ask for the administrator password.
    message << name << true;
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(message, 120000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, name] {
        watcher->deleteLater();
        QDBusPendingReply<> reply = *watcher;
        if (reply.isError()) {
            Q_EMIT renameFailed(reply.error().name() == QLatin1String("org.freedesktop.DBus.Error.AccessDenied")
                                        || reply.error().name().contains(QLatin1String("NotAuthorized"))
                                    ? tr("Your PC was not renamed because the password was not given.")
                                    : tr("Your PC could not be renamed. %1").arg(reply.error().message()));
            return;
        }
        m_hostName = name;
        Q_EMIT hostNameChanged();
    });
}

QString System::userName() const
{
    return KUser().loginName();
}

QString System::userFullName() const
{
    const KUser user;
    const QString full = user.property(KUser::FullName).toString().section(QLatin1Char(','), 0, 0).trimmed();
    return full.isEmpty() ? user.loginName() : full;
}

QString System::userAvatar() const
{
    const KUser user;
    QString path = user.faceIconPath();
    if (path.isEmpty()) {
        const QString accounts = QStringLiteral("/var/lib/AccountsService/icons/") + user.loginName();
        if (QFileInfo(accounts).isReadable()) {
            path = accounts;
        }
    }
    if (path.isEmpty()) {
        return {};
    }
    // The picture keeps its path when it is replaced; the timestamp makes
    // the URL change with it so the image cache does not show the old one.
    QUrl url = QUrl::fromLocalFile(path);
    url.setQuery(QStringLiteral("v=") + QString::number(QFileInfo(path).lastModified().toSecsSinceEpoch()));
    return url.toString();
}

bool System::userIsAdmin() const
{
    const QStringList groups = KUser().groupNames();
    return groups.contains(QStringLiteral("sudo")) || groups.contains(QStringLiteral("wheel"));
}

void System::refreshSecurity()
{
    if (m_securityChecking) {
        return;
    }
    if (!QFileInfo(statusTool).isExecutable()) {
        m_security.clear();
        m_securityChecked = QDateTime::currentDateTime();
        Q_EMIT securityChanged();
        return;
    }
    m_securityChecking = true;
    Q_EMIT securityCheckingChanged();

    auto process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        QVariantMap next;
        const auto lines = QString::fromUtf8(process->readAllStandardOutput()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            const int eq = line.indexOf(QLatin1Char('='));
            if (eq > 0) {
                next.insert(line.left(eq).trimmed(), line.mid(eq + 1).trimmed());
            }
        }
        // Older versions of the status tool used narrower names for the
        // same protections; map them so either version fills the page.
        const QList<std::pair<QString, QString>> aliases = {
            {QStringLiteral("disk"), QStringLiteral("encryption")},
            {QStringLiteral("usb"), QStringLiteral("devices")},
            {QStringLiteral("apparmor"), QStringLiteral("apps")},
        };
        for (const auto &[from, to] : aliases) {
            if (next.contains(from) && !next.contains(to)) {
                next.insert(to, next.value(from));
            }
        }
        m_security = next;
        m_securityChecked = QDateTime::currentDateTime();
        m_securityChecking = false;
        Q_EMIT securityChanged();
        Q_EMIT securityCheckingChanged();
    });
    process->start(statusTool, {});
}

bool System::locationServices() const
{
    return QFileInfo::exists(QStringLiteral("/usr/libexec/geoclue"));
}

QVariantList System::volumes() const
{
    static const QSet<QByteArray> skipTypes = {"tmpfs", "devtmpfs", "squashfs", "efivarfs", "ramfs", "proc", "sysfs", "fuse.portal"};
    QVariantList list;
    QSet<QByteArray> seenDevices;
    const QStorageInfo root = QStorageInfo::root();
    const auto all = QStorageInfo::mountedVolumes();
    for (const QStorageInfo &volume : all) {
        const bool isRoot = volume.rootPath() == QLatin1String("/");
        // A single file mounted over another (containers do this) is not
        // a drive anyone would recognise.
        if (!volume.isValid() || !volume.isReady() || !QFileInfo(volume.rootPath()).isDir()) {
            continue;
        }
        if (!isRoot) {
            if (skipTypes.contains(volume.fileSystemType()) || !volume.device().startsWith("/dev/")
                || volume.rootPath().startsWith(QLatin1String("/boot")) || volume.rootPath().startsWith(QLatin1String("/run/live"))
                || volume.rootPath().startsWith(QLatin1String("/snap")) || seenDevices.contains(volume.device())
                || volume.device() == root.device()) {
                continue;
            }
        }
        seenDevices.insert(volume.device());
        QString name;
        if (isRoot) {
            name = tr("System disk");
        } else if (volume.rootPath() == QLatin1String("/home")) {
            name = tr("Home");
        } else if (!volume.displayName().isEmpty() && volume.displayName() != volume.rootPath()) {
            name = volume.displayName();
        } else {
            name = QFileInfo(volume.rootPath()).fileName();
        }
        const QVariantMap entry = {
            {QStringLiteral("name"), name},
            {QStringLiteral("mount"), volume.rootPath()},
            {QStringLiteral("total"), volume.bytesTotal()},
            {QStringLiteral("free"), volume.bytesAvailable()},
            {QStringLiteral("removable"), volume.rootPath().startsWith(QLatin1String("/media"))},
        };
        if (isRoot) {
            list.prepend(entry);
        } else {
            list.append(entry);
        }
    }
    return list;
}

qint64 System::binSize() const
{
    qint64 total = 0;
    QDirIterator it(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Trash/files"),
                    QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

void System::emptyBin()
{
    auto process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        Q_EMIT binEmptied();
    });
    process->start(QStringLiteral("ktrash6"), {QStringLiteral("--empty")});
}

QVariantList System::wallpapers() const
{
    QVariantList list;
    QSet<QString> seen;
    QStringList roots = QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, QStringLiteral("wallpapers"), QStandardPaths::LocateDirectory);
    if (!roots.contains(QStringLiteral("/usr/share/wallpapers"))) {
        roots << QStringLiteral("/usr/share/wallpapers");
    }
    for (const QString &root : std::as_const(roots)) {
        QDir dir(root);
        const auto entries = dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &info : entries) {
            const QString path = info.absoluteFilePath();
            const bool isPackage = info.isDir() && QFileInfo::exists(path + QStringLiteral("/contents/images"));
            const bool isImage = info.isFile()
                && QStringList{QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"), QStringLiteral("webp")}.contains(info.suffix().toLower());
            if ((!isPackage && !isImage) || seen.contains(info.fileName())) {
                continue;
            }
            seen.insert(info.fileName());
            const QVariantMap entry = {
                {QStringLiteral("path"), path},
                {QStringLiteral("name"), isPackage ? packageName(path) : info.completeBaseName()},
                {QStringLiteral("thumbnail"), thumbnailFor(path)},
            };
            // The Wild OS photo leads, as it is the default.
            if (path == defaultWallpaper) {
                list.prepend(entry);
            } else {
                list.append(entry);
            }
        }
    }
    return list;
}

void System::readWallpaper()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("plasma-org.kde.plasma.desktop-appletsrc"));
    config->reparseConfiguration();
    KConfigGroup containments(config, QStringLiteral("Containments"));
    QString found;
    bool slideshow = false;
    QString folder;
    const auto ids = containments.groupList();
    for (const QString &id : ids) {
        KConfigGroup c = containments.group(id);
        // Panels are containments too; only desktops carry a wallpaper.
        if (c.readEntry("plugin") == QLatin1String("org.kde.panel")) {
            continue;
        }
        KConfigGroup wallpapers = c.group(QStringLiteral("Wallpaper"));
        if (c.readEntry("wallpaperplugin") == QLatin1String("org.kde.slideshow")) {
            slideshow = true;
            const QStringList paths = wallpapers.group(QStringLiteral("org.kde.slideshow")).group(QStringLiteral("General")).readEntry("SlidePaths", QStringList());
            if (!paths.isEmpty()) {
                folder = localPath(paths.constFirst());
            }
        }
        const QString image = wallpapers.group(QStringLiteral("org.kde.image")).group(QStringLiteral("General")).readEntry("Image");
        if (!image.isEmpty() && found.isEmpty()) {
            found = localPath(image);
        }
    }
    m_wallpaper = found.isEmpty() ? defaultWallpaper : found;
    m_wallpaperPair = WallpaperPair::read();
    m_slideshow = slideshow;
    m_slideshowFolder = folder;
    Q_EMIT wallpaperChanged();
}

QString System::wallpaperName() const
{
    if (m_slideshow && !m_slideshowFolder.isEmpty()) {
        return tr("Photos from %1").arg(QFileInfo(m_slideshowFolder).fileName());
    }
    QString path = m_wallpaper;
    const int contents = path.indexOf(QStringLiteral("/contents/images/"));
    if (contents > 0) {
        path = path.left(contents);
    }
    if (QFileInfo(path).isDir()) {
        return packageName(path);
    }
    return QFileInfo(path).completeBaseName();
}

void System::setWallpaper(const QString &path)
{
    const QString local = localPath(path);
    const QString plugin = WallpaperPair::pluginFor(local);
    const QString url = WallpaperPair::scriptString(QUrl::fromLocalFile(local).toString());
    if (plugin.isEmpty()) {
        // Written here rather than through plasma-apply-wallpaperimage,
        // which takes only a plain path, so a photo picked in the file
        // dialog (a file:// address) or named with an apostrophe never
        // reached the desktop.
        evaluatePlasmaScript(QStringLiteral("desktops().forEach(function (d) {"
                                            "d.wallpaperPlugin = 'org.kde.image';"
                                            "d.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General'];"
                                            "d.writeConfig('Image', '%1');"
                                            "d.reloadConfig(); });")
                                 .arg(url));
    } else {
        // The image plugin's Image is written too: Settings, Welcome and the
        // plain image plugin's fallback all read the wallpaper from there.
        evaluatePlasmaScript(QStringLiteral("desktops().forEach(function (d) {"
                                            "d.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General'];"
                                            "d.writeConfig('Image', '%1');"
                                            "d.wallpaperPlugin = '%2';"
                                            "d.currentConfigGroup = ['Wallpaper', '%2', 'General'];"
                                            "d.writeConfig('Image', '%1');"
                                            "d.reloadConfig(); });")
                                 .arg(url, WallpaperPair::scriptString(plugin)));
    }
    if (m_wallpaperPair.on) {
        // Chosen here, in Themes or from the home page, it is the picture
        // for the mode on screen now.
        m_wallpaperPair = WallpaperPair::read();
        const bool light = lightMode();
        (light ? m_wallpaperPair.light : m_wallpaperPair.dark) = WallpaperPair::plainPath(local);
        m_wallpaperPair.lightShown = light;
        WallpaperPair::write(m_wallpaperPair);
    }
    // A picture of its own ends a slideshow, as both scripts above do.
    m_wallpaper = local;
    m_slideshow = false;
    m_slideshowFolder.clear();
    Q_EMIT wallpaperChanged();
}

// A theme sets its scheme and its wallpaper together, and the scheme takes a
// moment to reach kdeglobals, so the one just chosen decides.
bool System::lightMode() const
{
    if (m_colourScheme.startsWith(QLatin1String("WildOS"))) {
        return m_colourScheme == QLatin1String("WildOSLight");
    }
    return WallpaperPair::lightMode();
}

void System::setModeWallpapers(bool on)
{
    m_wallpaperPair = WallpaperPair::read();
    if (on) {
        // Nothing on screen changes yet: the picture there now is this
        // mode's, and the other mode's too until one is chosen for it.
        const bool light = lightMode();
        const QString current = WallpaperPair::plainPath(m_wallpaper);
        QString &other = light ? m_wallpaperPair.dark : m_wallpaperPair.light;
        (light ? m_wallpaperPair.light : m_wallpaperPair.dark) = current;
        if (other.isEmpty() || !QFileInfo::exists(other)) {
            other = current;
        }
        m_wallpaperPair.lightShown = light;
    }
    m_wallpaperPair.on = on;
    WallpaperPair::write(m_wallpaperPair);
    if (on) {
        Themes::restartStaleAutoTheme();
    }
    Q_EMIT wallpaperChanged();
}

void System::setModeWallpaper(bool light, const QString &path)
{
    if (light == lightMode()) {
        setWallpaper(path);
        return;
    }
    m_wallpaperPair = WallpaperPair::read();
    (light ? m_wallpaperPair.light : m_wallpaperPair.dark) = WallpaperPair::plainPath(path);
    WallpaperPair::write(m_wallpaperPair);
    Q_EMIT wallpaperChanged();
}

void System::setVideoWallpaper(bool light, const QString &video)
{
    if (m_preparingVideo) {
        return;
    }
    const QUrl url(video);
    if (!url.isLocalFile()) {
        Q_EMIT videoRefused(true);
        return;
    }
    m_preparingVideo = true;
    Q_EMIT preparingVideoChanged();
    auto process = new QProcess(this);
    const auto finish = [this, process, light](int code) {
        process->deleteLater();
        const QString picture = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
        m_preparingVideo = false;
        Q_EMIT preparingVideoChanged();
        if (code != 0 || picture.isEmpty()) {
            Q_EMIT videoRefused(code == 4);
        } else if (m_wallpaperPair.on) {
            setModeWallpaper(light, picture);
        } else {
            setWallpaper(picture);
        }
    };
    connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit ? code : -1);
    });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finish(-1);
        }
    });
    // It gives up by itself well before this, unless the video hung it.
    QTimer::singleShot(30000, process, &QProcess::kill);
    process->start(QStringLiteral("/usr/libexec/wildos/live-wallpaper"), {QStringLiteral("prepare"), url.toLocalFile()});
}

bool System::isVideoWallpaper(const QString &path) const
{
    return path.contains(QLatin1String("/wildos/live-wallpapers/")) && QFileInfo(QFileInfo(path).path() + QStringLiteral("/video")).isSymLink();
}

bool System::softwareGraphics() const
{
    static const bool software = [] {
        QOpenGLContext context;
        QOffscreenSurface surface;
        surface.create();
        if (!context.create() || !context.makeCurrent(&surface)) {
            return true;
        }
        const auto *name = reinterpret_cast<const char *>(context.functions()->glGetString(GL_RENDERER));
        const QByteArray renderer = QByteArray(name ? name : "").toLower();
        context.doneCurrent();
        return renderer.contains("llvmpipe") || renderer.contains("softpipe") || renderer.contains("swiftshader") || renderer.contains("software");
    }();
    return software;
}

void System::readLockWallpaper()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kscreenlockerrc"));
    const QString image = config->group(QStringLiteral("Greeter"))
                              .group(QStringLiteral("Wallpaper"))
                              .group(QStringLiteral("org.kde.image"))
                              .group(QStringLiteral("General"))
                              .readEntry("Image");
    QString path = image.isEmpty() ? defaultWallpaper : localPath(image);
    // Show the package rather than one of its sizes, so the picker can mark
    // the right thumbnail.
    const int contents = path.indexOf(QStringLiteral("/contents/images/"));
    if (contents > 0) {
        path = path.left(contents);
    }
    m_lockWallpaper = path;
    Q_EMIT lockWallpaperChanged();
}

void System::setLockWallpaper(const QString &path)
{
    QString file = localPath(path);
    if (QFileInfo(file).isDir()) {
        file = largestImage(file);
    }
    if (file.isEmpty()) {
        return;
    }
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kscreenlockerrc"));
    KConfigGroup greeter = config->group(QStringLiteral("Greeter"));
    greeter.writeEntry("WallpaperPlugin", QStringLiteral("org.kde.image"));
    greeter.group(QStringLiteral("Wallpaper")).group(QStringLiteral("org.kde.image")).group(QStringLiteral("General"))
        .writeEntry("Image", QUrl::fromLocalFile(file).toString(), KConfig::Notify);
    config->sync();
    readLockWallpaper();
}

void System::readColourScheme()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
    config->reparseConfiguration();
    const QString scheme = config->group(QStringLiteral("General")).readEntry("ColorScheme", QStringLiteral("WildOS"));
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->reparseConfiguration();
    const bool automatic = wildos->group(QStringLiteral("Theme")).readEntry("Mode") == QLatin1String("automatic");
    if (scheme != m_colourScheme || automatic != m_automaticTheme) {
        m_colourScheme = scheme;
        m_automaticTheme = automatic;
        Q_EMIT colourSchemeChanged();
    }
}

void System::setThemeMode(const QString &mode)
{
    // wildos-auto-theme watches this key and switches straight away when it
    // becomes "automatic".
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(QStringLiteral("Theme")).writeEntry("Mode", mode, KConfig::Notify);
    wildos->sync();
    m_automaticTheme = mode == QLatin1String("automatic");
    Q_EMIT colourSchemeChanged();
}

void System::setAutomaticTheme()
{
    if (hasColourScheme(QStringLiteral("WildOSLight"))) {
        setThemeMode(QStringLiteral("automatic"));
    }
}

bool System::hasColourScheme(const QString &name) const
{
    return !name.isEmpty()
        && !QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("color-schemes/%1.colors").arg(name)).isEmpty();
}

void System::setColourScheme(const QString &name)
{
    setColours(name, QColor());
}

void System::setColours(const QString &name, const QColor &newAccent)
{
    if (!hasColourScheme(name)) {
        if (newAccent.isValid()) {
            setAccent(newAccent);
        }
        return;
    }
    // Choosing a theme by hand ends automatic switching.
    setThemeMode(name == QLatin1String("WildOSLight") ? QStringLiteral("light") : QStringLiteral("dark"));
    if (name == m_colourScheme) {
        if (newAccent.isValid() && newAccent != m_accent) {
            setAccent(newAccent);
        }
        return;
    }
    QColor accent = newAccent.isValid() ? newAccent : m_accent;
    // High contrast has no accent of its own; leaving it for a theme brings
    // back the accent from before it (Accessibility keeps it).
    if (!newAccent.isValid() && m_colourScheme == QLatin1String("WildOSHighContrast")) {
        KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
        wildos->reparseConfiguration();
        const QStringList rgb = wildos->group(QStringLiteral("Accessibility")).readEntry("AccentBeforeContrast", QString()).split(QLatin1Char(','));
        if (rgb.size() >= 3) {
            accent = QColor(rgb[0].trimmed().toInt(), rgb[1].trimmed().toInt(), rgb[2].trimmed().toInt());
        }
    }
    // Applying a scheme resets the accent key, so the accent goes back on
    // once the tool is done, the way setAccent writes it.
    const auto finish = [this, accent] {
        readColourScheme();
        setAccent(accent);
    };
    if (hasProgram(QStringLiteral("plasma-apply-colorscheme"))) {
        auto process = new QProcess(this);
        connect(process, &QProcess::finished, this, [process, finish] {
            process->deleteLater();
            finish();
        });
        process->start(QStringLiteral("plasma-apply-colorscheme"), {name});
    } else {
        KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
        config->group(QStringLiteral("General")).writeEntry("ColorScheme", name, KConfig::Notify);
        config->sync();
        finish();
    }
    m_colourScheme = name;
    Q_EMIT colourSchemeChanged();
}

void System::readAccent()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
    config->reparseConfiguration();
    const QString value = config->group(QStringLiteral("General")).readEntry("AccentColor");
    QColor colour;
    const QStringList parts = value.split(QLatin1Char(','));
    if (parts.size() >= 3) {
        colour = QColor(parts[0].trimmed().toInt(), parts[1].trimmed().toInt(), parts[2].trimmed().toInt());
    } else if (!value.isEmpty()) {
        colour = QColor(value);
    }
    if (!colour.isValid()) {
        colour = QColor(QStringLiteral("#8fb4ff"));
    }
    if (colour != m_accent) {
        m_accent = colour;
        Q_EMIT accentChanged();
    }
}

void System::setAccent(const QColor &colour)
{
    // The key is what the colours module writes and what Wild OS widgets
    // read; the tool alone recolours the scheme but leaves the key, and
    // /etc/xdg/kdeglobals would then keep reporting Glacier.
    const auto writeKey = [colour] {
        KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
        config->reparseConfiguration();
        KConfigGroup general = config->group(QStringLiteral("General"));
        const QString rgb = QStringLiteral("%1,%2,%3").arg(colour.red()).arg(colour.green()).arg(colour.blue());
        general.writeEntry("AccentColor", rgb, KConfig::Notify);
        general.writeEntry("LastUsedCustomAccentColor", rgb, KConfig::Notify);
        config->sync();
    };

    if (hasProgram(QStringLiteral("plasma-apply-colorscheme"))) {
        // The tool recolours selections, focus and the title bar edge and
        // tells every running app to reload. The key is written after it,
        // so its own write of kdeglobals cannot undo ours.
        auto process = new QProcess(this);
        connect(process, &QProcess::finished, this, [process, writeKey] {
            process->deleteLater();
            writeKey();
        });
        process->start(QStringLiteral("plasma-apply-colorscheme"), {QStringLiteral("--accent-color"), colour.name(QColor::HexRgb)});
    } else {
        writeKey();
    }
    m_accent = colour;
    Q_EMIT accentChanged();
}

// Each folder colour is a small icon theme on top of the light or dark Wild
// OS one (wildos-fluent-icons): WildOS-blue, WildOS-dark-blue and so on.
// Yellow is the Wild OS themes themselves.
void System::readFolderColour()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
    const QString theme = config->group(QStringLiteral("Icons")).readEntry("Theme", QStringLiteral("WildOS-dark"));
    QString colour = QStringLiteral("yellow");
    for (const QString &base : {QStringLiteral("WildOS-dark-"), QStringLiteral("WildOS-")}) {
        if (theme.startsWith(base) && theme != QLatin1String("WildOS-dark")) {
            colour = theme.mid(base.size());
            break;
        }
    }
    if (colour != m_folderColour) {
        m_folderColour = colour;
        Q_EMIT folderColourChanged();
    }
}

QColor System::folderCustomColour() const
{
    static const QRegularExpression custom(QStringLiteral("^custom-([0-9a-f]{6})$"));
    const auto match = custom.match(m_folderColour);
    return match.hasMatch() ? QColor(QLatin1Char('#') + match.captured(1)) : QColor();
}

// A folder colour of your own: the blue folder theme's icons (Fluent draws
// every folder in one colour, #198ee6, which wildos-fluent-icons swaps for
// the nine) with that colour swapped for yours, as a small theme in your own
// icons folder on top of the light and the dark Wild OS icons. The colour is
// in the name, so apps see a new theme and redraw, and the light and dark
// swap keeps it like any folder colour. Earlier ones are removed.
void System::setFolderCustomColour(const QColor &colour)
{
    if (!colour.isValid()) {
        return;
    }
    const QString hex = colour.name(QColor::HexRgb).mid(1).toLower();
    const QString id = QStringLiteral("custom-") + hex;
    const QString source = QStringLiteral("/usr/share/icons/WildOS-blue/scalable/places");
    if (!QFileInfo(source).isDir()) {
        return;
    }
    const QString icons = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/icons");
    for (const QString &old : QDir(icons).entryList({QStringLiteral("WildOS-custom-*"), QStringLiteral("WildOS-dark-custom-*")}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!old.endsWith(hex)) {
            QDir(icons + QLatin1Char('/') + old).removeRecursively();
        }
    }
    const QString light = icons + QStringLiteral("/WildOS-") + id;
    const QString dark = icons + QStringLiteral("/WildOS-dark-") + id;
    const QString places = light + QStringLiteral("/scalable/places");
    QDir().mkpath(places);
    QDir().mkpath(dark);
    QDirIterator it(source, QDir::Files | QDir::System);
    while (it.hasNext()) {
        const QFileInfo file(it.next());
        const QString target = places + QLatin1Char('/') + file.fileName();
        QFile::remove(target);
        if (file.isSymLink()) {
            QFile::link(file.symLinkTarget().section(QLatin1Char('/'), -1), target);
            continue;
        }
        QFile in(file.filePath());
        QFile out(target);
        if (in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly)) {
            out.write(QString::fromUtf8(in.readAll()).replace(QStringLiteral("#198ee6"), QLatin1Char('#') + hex, Qt::CaseInsensitive).toUtf8());
        }
    }
    QFile::remove(dark + QStringLiteral("/scalable"));
    QFile::link(QStringLiteral("../WildOS-") + id + QStringLiteral("/scalable"), dark + QStringLiteral("/scalable"));
    for (const auto &[dir, base] : {std::pair{light, QStringLiteral("WildOS")}, std::pair{dark, QStringLiteral("WildOS-dark")}}) {
        QFile index(dir + QStringLiteral("/index.theme"));
        if (index.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            index.write(QStringLiteral("[Icon Theme]\nName=Wild OS, your own folder colour\nInherits=%1\nHidden=true\n"
                                       "Directories=scalable/places\n\n[scalable/places]\nContext=Places\nSize=64\n"
                                       "MinSize=32\nMaxSize=512\nType=Scalable\n").arg(base).toUtf8());
        }
    }
    setFolderColour(id);
}

void System::setFolderColour(const QString &colour)
{
    static const QStringList colours = {QStringLiteral("yellow"), QStringLiteral("blue"), QStringLiteral("green"),
                                        QStringLiteral("grey"), QStringLiteral("orange"), QStringLiteral("pink"),
                                        QStringLiteral("purple"), QStringLiteral("red"), QStringLiteral("teal")};
    static const QRegularExpression custom(QStringLiteral("^custom-[0-9a-f]{6}$"));
    if (!colours.contains(colour) && !custom.match(colour).hasMatch()) {
        return;
    }
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
    config->reparseConfiguration();
    const QString current = config->group(QStringLiteral("Icons")).readEntry("Theme", QStringLiteral("WildOS-dark"));
    // Light or dark follows the colour scheme; wildos-auto-theme swaps it
    // later and keeps the colour. Icons from another theme become Wild OS's.
    bool dark = current.startsWith(QLatin1String("WildOS-dark"));
    if (!current.startsWith(QLatin1String("WildOS"))) {
        const QColor window = config->group(QStringLiteral("Colors:Window")).readEntry("BackgroundNormal", QColor(Qt::black));
        dark = window.lightness() < 128;
    }
    QString theme = dark ? QStringLiteral("WildOS-dark") : QStringLiteral("WildOS");
    if (colour != QLatin1String("yellow")) {
        theme += QLatin1Char('-') + colour;
    }
    // plasma-changeicons clears the icon cache and tells every running app,
    // which a bare kdeglobals write does not.
    const QString tool = QStandardPaths::findExecutable(QStringLiteral("plasma-changeicons"),
                                                        {QStringLiteral("/usr/lib/x86_64-linux-gnu/libexec"),
                                                         QStringLiteral("/usr/lib/aarch64-linux-gnu/libexec"),
                                                         QStringLiteral("/usr/libexec")});
    if (tool.isEmpty()) {
        config->group(QStringLiteral("Icons")).writeEntry("Theme", theme, KConfig::Notify);
        config->sync();
    } else {
        auto process = new QProcess(this);
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        process->start(tool, {theme});
    }
    m_folderColour = colour;
    Q_EMIT folderColourChanged();
}

QString System::evaluatePlasmaScript(const QString &script) const
{
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.plasmashell"), QStringLiteral("/PlasmaShell"),
                                                  QStringLiteral("org.kde.PlasmaShell"), QStringLiteral("evaluateScript"));
    message << script;
    const QDBusMessage reply = QDBusConnection::sessionBus().call(message, QDBus::Block, 3000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return {};
    }
    return reply.arguments().constFirst().toString().trimmed();
}

// Wild OS has two kinds of panel: the taskbar, and the top bar (a panel per
// screen holding only org.wildos.topbar). Taskbar settings change only the
// taskbar, found by its own widgets rather than by its place in panels(),
// where a top bar can come first. A bar without Start or the apps, which the
// layout never makes, still counts as long as it is not a top bar.
namespace
{
const QString taskbarsScript = QStringLiteral(
    "var taskbars = panels().filter(function (p) {"
    "  return p.widgets('org.wildos.tasks').length > 0 || p.widgets('org.wildos.start').length > 0; });"
    "if (!taskbars.length) taskbars = panels().filter(function (p) { return p.widgets('org.wildos.topbar').length === 0; });");
}

void System::readTaskbar()
{
    const QString hiding = evaluatePlasmaScript(taskbarsScript + QStringLiteral("print(taskbars.length ? taskbars[0].hiding : '')"));
    m_taskbarHiding = hiding == QLatin1String("autohide") ? 1 : hiding == QLatin1String("dodgewindows") ? 2 : 0;
    Q_EMIT taskbarHidingChanged();
}

void System::setTaskbarHiding(int mode)
{
    const QString value = mode == 1 ? QStringLiteral("autohide") : mode == 2 ? QStringLiteral("dodgewindows") : QStringLiteral("none");
    evaluatePlasmaScript(taskbarsScript + QStringLiteral("taskbars.forEach(function (p) { p.hiding = '%1'; })").arg(value));
    m_taskbarHiding = mode;
    Q_EMIT taskbarHidingChanged();
}

bool System::snapEdges() const
{
    KConfigGroup windows = KSharedConfig::openConfig(QStringLiteral("kwinrc"))->group(QStringLiteral("Windows"));
    return windows.readEntry("ElectricBorderTiling", true) || windows.readEntry("ElectricBorderMaximize", true);
}

void System::setSnapEdges(bool on)
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
    KConfigGroup windows = config->group(QStringLiteral("Windows"));
    windows.writeEntry("ElectricBorderTiling", on);
    windows.writeEntry("ElectricBorderMaximize", on);
    config->sync();
    reconfigureKWin();
}

// Snap layouts and snap assist are one KWin effect, org.wildos.snap, which
// reads its two switches from its own kwinrc group. A switch only counts as
// on while the effect is enabled, so turning both off unloads it, and
// systems that turned snap layouts off before assist existed read as both
// off.
bool System::snapLayouts() const
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
    return config->group(QStringLiteral("Plugins")).readEntry("org.wildos.snapEnabled", true)
        && config->group(QStringLiteral("Effect-org.wildos.snap")).readEntry("ShowLayouts", true);
}

void System::setSnapLayouts(bool on)
{
    applySnapEffect(on, snapAssist());
}

bool System::snapAssist() const
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
    return config->group(QStringLiteral("Plugins")).readEntry("org.wildos.snapEnabled", true)
        && config->group(QStringLiteral("Effect-org.wildos.snap")).readEntry("SnapAssist", true);
}

void System::setSnapAssist(bool on)
{
    applySnapEffect(snapLayouts(), on);
}

void System::applySnapEffect(bool layouts, bool assist)
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
    KConfigGroup plugins = config->group(QStringLiteral("Plugins"));
    const bool wasLoaded = plugins.readEntry("org.wildos.snapEnabled", true);
    const bool load = layouts || assist;
    KConfigGroup effect = config->group(QStringLiteral("Effect-org.wildos.snap"));
    effect.writeEntry("ShowLayouts", layouts);
    effect.writeEntry("SnapAssist", assist);
    plugins.writeEntry("org.wildos.snapEnabled", load);
    config->sync();
    // Effects are loaded and unloaded by name; a plain reconfigure neither
    // starts nor stops one, nor makes a running one read its settings again.
    QString method = QStringLiteral("reconfigureEffect");
    if (load != wasLoaded) {
        method = load ? QStringLiteral("loadEffect") : QStringLiteral("unloadEffect");
    } else if (!load) {
        method.clear();
    }
    if (!method.isEmpty()) {
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Effects"), QStringLiteral("org.kde.kwin.Effects"), method);
        message << QStringLiteral("org.wildos.snap");
        QDBusConnection::sessionBus().asyncCall(message);
    }
    reconfigureKWin();
}

// Docked windows are wildos-shell's wildos_docked KWin effect: loading it
// lets windows be docked (the windows that are open stay floating until they
// are), unloading it puts docked windows back where they were. The Plugins key is what KWin reads at the next sign-in.
bool System::dockedWindows() const
{
    return KSharedConfig::openConfig(QStringLiteral("kwinrc"))->group(QStringLiteral("Plugins")).readEntry("wildos_dockedEnabled", false);
}

// Edge widgets that windows cover would sit under docked windows for good,
// as docked windows fill the screen. Turning docking on makes windows stop
// at them (Personalisation > Widgets), and turning it off puts that back
// only if docking was what changed it and nobody changed it since.
static void fitEdgeWidgetsToDocking(bool docked)
{
    KSharedConfigPtr edge = KSharedConfig::openConfig(QStringLiteral("wildosedgewidgetsrc"), KConfig::SimpleConfig);
    edge->reparseConfiguration();
    KConfigGroup general = edge->group(QStringLiteral("General"));
    if (docked) {
        if (general.readEntry("Enabled", false) && !general.readEntry("Reserve", false)) {
            general.writeEntry("Reserve", true, KConfig::Notify);
            general.writeEntry("ReserveForDocked", true);
        }
    } else if (general.readEntry("ReserveForDocked", false)) {
        if (general.readEntry("Reserve", false)) {
            general.writeEntry("Reserve", false, KConfig::Notify);
        }
        general.deleteEntry("ReserveForDocked");
    }
    edge->sync();
}

void System::setDockedWindows(bool on)
{
    if (on == dockedWindows()) {
        return;
    }
    fitEdgeWidgetsToDocking(on);
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
    // A window dragged to the edge of the screen docks there, so snapping
    // at the edges is off while docking is on, and comes back when it goes
    // off if docking was what turned it off and nobody turned it on since.
    KConfigGroup docked = config->group(QStringLiteral("Effect-wildos_docked"));
    if (on) {
        if (snapEdges()) {
            setSnapEdges(false);
            docked.writeEntry("SnapOffForDocked", true);
        }
    } else if (docked.readEntry("SnapOffForDocked", false)) {
        docked.deleteEntry("SnapOffForDocked");
        if (!snapEdges()) {
            setSnapEdges(true);
        }
    }
    // Docked windows and arranged windows are two ways of filling the
    // screen; docking turns arranging off, and the windows of arranged
    // desktops go back where they were before docking starts. Calls on one
    // connection arrive in order, so this lands before the effect loads.
    if (on) {
        KConfigGroup arranged = config->group(QStringLiteral("WildOS Tiling Layouts"));
        for (const QString &key : arranged.keyList()) {
            auto off = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Tiling"), QStringLiteral("org.kde.KWin.Tiling"),
                                                      QStringLiteral("setLayoutFor"));
            off << key.section(QLatin1Char('|'), 0, 0) << key.section(QLatin1Char('|'), 1) << QStringLiteral("Off");
            QDBusConnection::sessionBus().asyncCall(off);
        }
        arranged.deleteGroup();
    }
    config->group(QStringLiteral("Plugins")).writeEntry("wildos_dockedEnabled", on, KConfig::Notify);
    config->sync();
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Effects"), QStringLiteral("org.kde.kwin.Effects"),
                                                  on ? QStringLiteral("loadEffect") : QStringLiteral("unloadEffect"));
    message << QStringLiteral("wildos_docked");
    QDBusConnection::sessionBus().asyncCall(message);
    Q_EMIT kwinChanged();
}

bool System::dockedGaps() const
{
    return KSharedConfig::openConfig(QStringLiteral("kwinrc"))->group(QStringLiteral("Effect-wildos_docked")).readEntry("Gaps", true);
}

void System::setDockedGaps(bool on)
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
    config->group(QStringLiteral("Effect-wildos_docked")).writeEntry("Gaps", on, KConfig::Notify);
    config->sync();
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Effects"), QStringLiteral("org.kde.kwin.Effects"),
                                                  QStringLiteral("reconfigureEffect"));
    message << QStringLiteral("wildos_docked");
    QDBusConnection::sessionBus().asyncCall(message);
    Q_EMIT kwinChanged();
}

bool System::altTabAllDesktops() const
{
    return KSharedConfig::openConfig(QStringLiteral("kwinrc"))->group(QStringLiteral("TabBox")).readEntry("DesktopMode", 1) == 0;
}

void System::setAltTabAllDesktops(bool on)
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
    config->group(QStringLiteral("TabBox")).writeEntry("DesktopMode", on ? 0 : 1);
    config->sync();
    reconfigureKWin();
}

namespace
{
// The defaults for new accounts, which /etc/skel/.config/wildosrc also
// holds: every corner and edge does nothing until chosen, as on Windows,
// since one that fires on its own is easy to set off by accident.
const QVariantMap hotCornerDefaults = {
    {QStringLiteral("TopLeft"), QStringLiteral("none")},
    {QStringLiteral("TopRight"), QStringLiteral("none")},
    {QStringLiteral("BottomLeft"), QStringLiteral("none")},
    {QStringLiteral("BottomRight"), QStringLiteral("none")},
    {QStringLiteral("TopEdge"), QStringLiteral("none")},
    {QStringLiteral("BottomEdge"), QStringLiteral("none")},
    {QStringLiteral("LeftEdge"), QStringLiteral("none")},
    {QStringLiteral("RightEdge"), QStringLiteral("none")},
    {QStringLiteral("TopLeftKey"), QStringLiteral("none")},
    {QStringLiteral("TopRightKey"), QStringLiteral("none")},
    {QStringLiteral("BottomLeftKey"), QStringLiteral("none")},
    {QStringLiteral("BottomRightKey"), QStringLiteral("none")},
    {QStringLiteral("TopEdgeKey"), QStringLiteral("none")},
    {QStringLiteral("BottomEdgeKey"), QStringLiteral("none")},
    {QStringLiteral("LeftEdgeKey"), QStringLiteral("none")},
    {QStringLiteral("RightEdgeKey"), QStringLiteral("none")},
    {QStringLiteral("Delay"), 150},
    {QStringLiteral("SkipFullScreen"), true},
};
}

QVariantMap System::hotCorners() const
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    config->reparseConfiguration();
    const KConfigGroup group = config->group(QStringLiteral("HotCorners"));
    QVariantMap result;
    for (auto it = hotCornerDefaults.cbegin(); it != hotCornerDefaults.cend(); ++it) {
        result.insert(it.key(), group.readEntry(it.key(), it.value()));
    }
    // KConfig hands numbers and switches back as text.
    result[QStringLiteral("Delay")] = group.readEntry("Delay", 150);
    result[QStringLiteral("SkipFullScreen")] = group.readEntry("SkipFullScreen", true);
    return result;
}

// KWin watches the group and applies a change at once.
void System::setHotCorner(const QString &key, const QVariant &value)
{
    if (!hotCornerDefaults.contains(key)) {
        return;
    }
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    config->group(QStringLiteral("HotCorners")).writeEntry(key, value, KConfig::Notify);
    config->sync();
    Q_EMIT hotCornersChanged();
}

void System::resetHotCorners()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    KConfigGroup group = config->group(QStringLiteral("HotCorners"));
    for (auto it = hotCornerDefaults.cbegin(); it != hotCornerDefaults.cend(); ++it) {
        group.writeEntry(it.key(), it.value(), KConfig::Notify);
    }
    config->sync();
    Q_EMIT hotCornersChanged();
}

bool System::taskbarShowDesktop() const
{
    return KSharedConfig::openConfig(QStringLiteral("wildosrc"))->group(QStringLiteral("Taskbar")).readEntry("ShowDesktop", true);
}

void System::setTaskbarShowDesktop(bool on)
{
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(QStringLiteral("Taskbar")).writeEntry("ShowDesktop", on, KConfig::Notify);
    wildos->sync();
    Q_EMIT taskbarShowDesktopChanged();
}

bool System::taskbarPeek() const
{
    return KSharedConfig::openConfig(QStringLiteral("wildosrc"))->group(QStringLiteral("Taskbar")).readEntry("PeekDesktop", false);
}

void System::setTaskbarPeek(bool on)
{
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(QStringLiteral("Taskbar")).writeEntry("PeekDesktop", on, KConfig::Notify);
    wildos->sync();
    Q_EMIT taskbarShowDesktopChanged();
}

namespace
{
KConfigGroup taskbarGroup()
{
    return KSharedConfig::openConfig(QStringLiteral("wildosrc"))->group(QStringLiteral("Taskbar"));
}

void writeTaskbar(const char *key, const QVariant &value)
{
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(QStringLiteral("Taskbar")).writeEntry(key, value, KConfig::Notify);
    wildos->sync();
}
}

// Small 40, Standard 52 or Large 64, or any height from 40 to 104 that the
// taskbar's edge was dragged to (wildos-shell's TaskbarStyle).
static int validTaskbarSize(int size)
{
    return size > 0 ? std::clamp(size, 40, 104) : 52;
}

int System::taskbarSize() const
{
    return validTaskbarSize(taskbarGroup().readEntry("Size", 52));
}

void System::setTaskbarSize(int size)
{
    writeTaskbar("Size", validTaskbarSize(size));
    Q_EMIT taskbarSizeChanged();
}

bool System::taskbarEdgeResize() const
{
    return taskbarGroup().readEntry("EdgeResize", true);
}

void System::setTaskbarEdgeResize(bool on)
{
    writeTaskbar("EdgeResize", on);
    Q_EMIT taskbarSizeChanged();
}

bool System::taskbarShrinkWhenFull() const
{
    return taskbarGroup().readEntry("ShrinkWhenFull", false);
}

void System::setTaskbarShrinkWhenFull(bool on)
{
    writeTaskbar("ShrinkWhenFull", on);
    Q_EMIT taskbarSizeChanged();
}

int System::taskbarTransparency() const
{
    return std::clamp(taskbarGroup().readEntry("Transparency", 25), 0, 100);
}

void System::setTaskbarTransparency(int percent)
{
    if (percent == taskbarTransparency()) {
        return;
    }
    writeTaskbar("Transparency", std::clamp(percent, 0, 100));
    Q_EMIT taskbarTransparencyChanged();
}

void System::reconfigureKWin()
{
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/KWin"), QStringLiteral("org.kde.KWin"),
                                                  QStringLiteral("reconfigure"));
    QDBusConnection::sessionBus().asyncCall(message);
    Q_EMIT kwinChanged();
}

QString System::timeZone() const
{
    const QTimeZone zone = QTimeZone::systemTimeZone();
    return QString::fromUtf8(zone.id()).replace(QLatin1Char('_'), QLatin1Char(' '));
}

QString System::region() const
{
    const QLocale locale = QLocale::system();
    return QStringLiteral("%1 (%2)").arg(QLocale::languageToString(locale.language()), QLocale::territoryToString(locale.territory()));
}

bool System::hasProgram(const QString &program) const
{
    return !QStandardPaths::findExecutable(program).isEmpty();
}

void System::launch(const QString &program, const QStringList &arguments)
{
    QProcess::startDetached(program, arguments);
}

QString System::formatBytes(qint64 bytes) const
{
    // Units of 1024 labelled GB, as Windows shows sizes everywhere and as
    // Files shows them, so a drive reads the same in both places.
    const QLocale locale = QLocale::system();
    const double value = double(bytes);
    const double kb = 1024.0, mb = kb * 1024, gb = mb * 1024, tb = gb * 1024;
    if (value >= tb) {
        return tr("%1 TB").arg(locale.toString(value / tb, 'f', 2));
    }
    if (value >= gb) {
        return tr("%1 GB").arg(locale.toString(value / gb, 'f', value >= 100 * gb ? 0 : 1));
    }
    if (value >= mb) {
        return tr("%1 MB").arg(locale.toString(value / mb, 'f', 0));
    }
    if (value >= kb) {
        return tr("%1 KB").arg(locale.toString(value / kb, 'f', 0));
    }
    return tr("%1 bytes").arg(bytes);
}

QString System::thumbnail(const QString &path) const
{
    return thumbnailFor(localPath(path));
}

// The taskbar is centred by an expanding spacer before Start (see the Wild OS
// look-and-feel layout). Left-aligned, as on Windows 10, is that spacer
// shrunk to nothing; it stays, so centring again is one change.
namespace
{
const QString leftSpacerScript = taskbarsScript + QStringLiteral(
    "var p = taskbars[0]; var s = null;"
    "if (p) { var all = p.widgets('org.kde.plasma.panelspacer');"
    "  all.sort(function (a, b) { return a.geometry.x - b.geometry.x; });"
    "  s = all.length ? all[0] : null; }");
}

void System::readTaskbarLayout()
{
    const QString expanding = evaluatePlasmaScript(leftSpacerScript
        + QStringLiteral("if (s) { s.currentConfigGroup = ['General']; print(String(s.readConfig('expanding', true))); }"));
    m_taskbarCentred = expanding != QLatin1String("false");
    Q_EMIT taskbarCentredChanged();
}

// Every taskbar, the main display's and the copies on other displays.
void System::setTaskbarCentred(bool centred)
{
    evaluatePlasmaScript(taskbarsScript
        + QStringLiteral("taskbars.forEach(function (p) {"
                         "  var all = p.widgets('org.kde.plasma.panelspacer');"
                         "  all.sort(function (a, b) { return a.geometry.x - b.geometry.x; });"
                         "  var s = all.length ? all[0] : null;"
                         "  if (s) { s.currentConfigGroup = ['General']; s.writeConfig('expanding', %1);"
                         "    s.writeConfig('length', 1); s.reloadConfig(); }"
                         "});")
              .arg(centred ? QStringLiteral("true") : QStringLiteral("false")));
    m_taskbarCentred = centred;
    Q_EMIT taskbarCentredChanged();
}

// The taskbar's showOnlyCurrentDesktop, the stock task manager's key, which
// the Wild OS taskbar (org.wildos.tasks) binds its desktop filter to.
namespace
{
const QString tasksScript = QStringLiteral(
    "var tasks = []; panels().forEach(function (p) { tasks = tasks.concat(p.widgets('org.wildos.tasks')); });");
}

void System::readTaskbarDesktops()
{
    const QString only = evaluatePlasmaScript(tasksScript
        + QStringLiteral("if (tasks.length) { tasks[0].currentConfigGroup = ['General']; print(String(tasks[0].readConfig('showOnlyCurrentDesktop', true))); }"));
    const bool all = only == QLatin1String("false");
    if (all != m_taskbarAllDesktops) {
        m_taskbarAllDesktops = all;
        Q_EMIT taskbarAllDesktopsChanged();
    }
}

void System::setTaskbarAllDesktops(bool all)
{
    evaluatePlasmaScript(tasksScript
        + QStringLiteral("tasks.forEach(function (t) { t.currentConfigGroup = ['General']; t.writeConfig('showOnlyCurrentDesktop', %1); t.reloadConfig(); });")
              .arg(all ? QStringLiteral("false") : QStringLiteral("true")));
    if (all != m_taskbarAllDesktops) {
        m_taskbarAllDesktops = all;
        Q_EMIT taskbarAllDesktopsChanged();
    }
}

// The item's own "shown" setting (its contents/config/main.xml), which it
// reads live, so turning it off keeps it on the taskbar, and in its place,
// for turning on again.
namespace
{
const QString winModeScript = QStringLiteral(
    "var items = []; panels().forEach(function (p) { items = items.concat(p.widgets('org.wildos.winmode')); });");
}

// Plasma widgets on the Wild OS desktop (org.wildos.desktop's allowWidgets):
// off by default, never blocked; every desktop, one per screen, follows it.
namespace
{
const QString desktopsScript = QStringLiteral("var d = desktops().filter(function (x) { return x.type === 'org.wildos.desktop'; });");
}

void System::readDesktopWidgets()
{
    const QString allowed = evaluatePlasmaScript(desktopsScript
        + QStringLiteral("if (d.length) { d[0].currentConfigGroup = ['General']; print(String(d[0].readConfig('allowWidgets', false))); }"));
    const bool on = allowed == QLatin1String("true");
    if (on != m_desktopWidgets) {
        m_desktopWidgets = on;
        Q_EMIT desktopWidgetsChanged();
    }
}

void System::setDesktopWidgets(bool allowed)
{
    evaluatePlasmaScript(desktopsScript
        + QStringLiteral("d.forEach(function (x) { x.currentConfigGroup = ['General']; x.writeConfig('allowWidgets', %1); x.reloadConfig(); });")
              .arg(allowed ? QStringLiteral("true") : QStringLiteral("false")));
    m_desktopWidgets = allowed;
    Q_EMIT desktopWidgetsChanged();
}

// The system icons on the desktop (org.wildos.desktop's showComputer,
// showHome and showBin), which every desktop applies as they change.
namespace
{
QString desktopIconKey(const QString &icon)
{
    if (icon == QLatin1String("computer")) {
        return QStringLiteral("showComputer");
    }
    if (icon == QLatin1String("home")) {
        return QStringLiteral("showHome");
    }
    if (icon == QLatin1String("bin")) {
        return QStringLiteral("showBin");
    }
    return {};
}
}

void System::readDesktopIcons()
{
    const QString read = evaluatePlasmaScript(desktopsScript
        + QStringLiteral("if (d.length) { d[0].currentConfigGroup = ['General'];"
                         " print([d[0].readConfig('showComputer', true), d[0].readConfig('showHome', true), d[0].readConfig('showBin', true)].join(',')); }"));
    const QStringList values = read.split(QLatin1Char(','));
    if (values.size() != 3) {
        return;
    }
    const QVariantMap icons{
        {QStringLiteral("computer"), values.at(0) != QLatin1String("false")},
        {QStringLiteral("home"), values.at(1) != QLatin1String("false")},
        {QStringLiteral("bin"), values.at(2) != QLatin1String("false")},
    };
    if (icons != m_desktopIcons) {
        m_desktopIcons = icons;
        Q_EMIT desktopIconsChanged();
    }
}

void System::setDesktopIcon(const QString &icon, bool shown)
{
    const QString key = desktopIconKey(icon);
    if (key.isEmpty()) {
        return;
    }
    evaluatePlasmaScript(desktopsScript
        + QStringLiteral("d.forEach(function (x) { x.currentConfigGroup = ['General']; x.writeConfig('%1', %2); x.reloadConfig(); });")
              .arg(key, shown ? QStringLiteral("true") : QStringLiteral("false")));
    m_desktopIcons.insert(icon, shown);
    Q_EMIT desktopIconsChanged();
}

// The taskbar is locked so it can't be taken apart by accident (the
// look-and-feel layout locks the panel and each of its widgets). Widgets on
// the taskbar lift that lock, and locking again puts it back the same way.
void System::readTaskbarWidgets()
{
    const QString locked = evaluatePlasmaScript(taskbarsScript + QStringLiteral("print(taskbars.length ? String(taskbars[0].locked) : 'true')"));
    const bool on = locked == QLatin1String("false");
    if (on != m_taskbarWidgets) {
        m_taskbarWidgets = on;
        Q_EMIT taskbarWidgetsChanged();
    }
}

void System::setTaskbarWidgets(bool allowed)
{
    evaluatePlasmaScript(taskbarsScript + QStringLiteral(
        "taskbars.forEach(function (p) {"
        "  p.locked = %1;"
        "  p.widgets().forEach(function (w) { w.currentConfigGroup = []; w.writeConfig('immutability', %2); w.locked = %1; });"
        "});")
            .arg(allowed ? QStringLiteral("false") : QStringLiteral("true"), allowed ? QStringLiteral("1") : QStringLiteral("2")));
    m_taskbarWidgets = allowed;
    Q_EMIT taskbarWidgetsChanged();
}

// The widgets someone added to the taskbar: everything on it that isn't
// part of the Wild OS taskbar itself. Plasma's own way to remove a panel
// widget is hidden with the rest of the taskbar's right-click menu, so
// Settings lists them with a Remove button instead.
void System::readAddedTaskbarWidgets()
{
    const QString answer = evaluatePlasmaScript(taskbarsScript + QStringLiteral(
        "var out = []; taskbars.forEach(function (p) { p.widgets().forEach(function (w) {"
        "  if (w.type.indexOf('org.wildos.') !== 0 && w.type !== 'org.kde.plasma.panelspacer') out.push(w.id + ' ' + w.type); }); });"
        "print(out.join(';'));"));
    QVariantList list;
    const auto lines = answer.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const int space = line.indexOf(QLatin1Char(' '));
        if (space <= 0) {
            continue;
        }
        const QString plugin = line.mid(space + 1).trimmed();
        const QString file = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                                                    QStringLiteral("plasma/plasmoids/%1/metadata.json").arg(plugin));
        const KPluginMetaData meta = file.isEmpty() ? KPluginMetaData() : KPluginMetaData::fromJsonFile(file);
        list.append(QVariantMap{{QStringLiteral("id"), line.left(space).toInt()},
                                {QStringLiteral("name"), meta.isValid() && !meta.name().isEmpty() ? meta.name() : plugin},
                                {QStringLiteral("icon"), meta.iconName()}});
    }
    if (list != m_addedTaskbarWidgets) {
        m_addedTaskbarWidgets = list;
        Q_EMIT addedTaskbarWidgetsChanged();
    }
}

void System::removeTaskbarWidget(int id)
{
    evaluatePlasmaScript(taskbarsScript + QStringLiteral(
        "taskbars.forEach(function (p) { p.widgets().forEach(function (w) { if (w.id === %1) w.remove(); }); });").arg(id));
    readAddedTaskbarWidgets();
}

// Plasma's widget picker; widgets are dragged from it onto the taskbar.
void System::openWidgetExplorer()
{
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.plasmashell"), QStringLiteral("/PlasmaShell"),
                                                  QStringLiteral("org.kde.PlasmaShell"), QStringLiteral("toggleWidgetExplorer"));
    QDBusConnection::sessionBus().asyncCall(message);
}

void System::readTaskbarWinModeStatus()
{
    const QString shown = evaluatePlasmaScript(winModeScript
        + QStringLiteral("if (items.length) { items[0].currentConfigGroup = ['General']; print(String(items[0].readConfig('shown', true))); }"));
    const bool on = shown != QLatin1String("false");
    if (on != m_taskbarWinModeStatus) {
        m_taskbarWinModeStatus = on;
        Q_EMIT taskbarWinModeStatusChanged();
    }
}

void System::setTaskbarWinModeStatus(bool shown)
{
    evaluatePlasmaScript(winModeScript
        + QStringLiteral("items.forEach(function (w) { w.currentConfigGroup = ['General']; w.writeConfig('shown', %1); w.reloadConfig(); });")
              .arg(shown ? QStringLiteral("true") : QStringLiteral("false")));
    if (shown != m_taskbarWinModeStatus) {
        m_taskbarWinModeStatus = shown;
        Q_EMIT taskbarWinModeStatusChanged();
    }
}

// Plasma's own slideshow wallpaper, pointed at one folder. Turning it off
// goes back to the single picture, which the image plugin still remembers.
void System::setSlideshow(bool on, const QString &folder)
{
    QString path = localPath(folder);
    if (on && path.isEmpty()) {
        path = m_slideshowFolder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) : m_slideshowFolder;
    }
    QString script = QStringLiteral("desktops().forEach(function (d) {");
    if (on) {
        QString quoted = QUrl::fromLocalFile(path).toString();
        quoted.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('\''), QStringLiteral("\\'"));
        script += QStringLiteral(
                      "d.wallpaperPlugin = 'org.kde.slideshow';"
                      "d.currentConfigGroup = ['Wallpaper', 'org.kde.slideshow', 'General'];"
                      "d.writeConfig('SlidePaths', ['%1']);"
                      "d.writeConfig('SlideInterval', 1800);")
                      .arg(quoted);
    } else {
        const QString plugin = WallpaperPair::pluginFor(m_wallpaper);
        script += QStringLiteral("d.wallpaperPlugin = '%1';").arg(plugin.isEmpty() ? QStringLiteral("org.kde.image") : WallpaperPair::scriptString(plugin));
    }
    script += QStringLiteral("d.reloadConfig(); });");
    evaluatePlasmaScript(script);
    m_slideshow = on;
    m_slideshowFolder = on ? path : QString();
    if (!on && m_wallpaperPair.on) {
        // The mode may have changed while the slideshow ran.
        setWallpaper(m_wallpaperPair.picture(lightMode()));
        return;
    }
    Q_EMIT wallpaperChanged();
}

bool System::transparency() const
{
    const KConfigGroup plugins = KSharedConfig::openConfig(QStringLiteral("kwinrc"))->group(QStringLiteral("Plugins"));
    // Until someone chooses, KWin decides by what draws the desktop.
    if (!plugins.hasKey("blurEnabled")) {
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Effects"),
                                                      QStringLiteral("org.kde.kwin.Effects"), QStringLiteral("isEffectLoaded"));
        message << QStringLiteral("blur");
        const QDBusReply<bool> loaded = QDBusConnection::sessionBus().call(message, QDBus::Block, 500);
        return !loaded.isValid() || loaded.value();
    }
    return plugins.readEntry("blurEnabled", true);
}

// The frosted glass is KWin's blur, with its contrast effect keeping text on
// glass readable. With both off, Plasma draws menus and the taskbar from the
// theme's more solid variant.
void System::setTransparency(bool on)
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
    KConfigGroup plugins = config->group(QStringLiteral("Plugins"));
    // Notified, as a taskbar made clearer than standard follows it.
    plugins.writeEntry("blurEnabled", on, KConfig::Notify);
    plugins.writeEntry("contrastEnabled", on, KConfig::Notify);
    config->sync();
    for (const QString &effect : {QStringLiteral("blur"), QStringLiteral("contrast")}) {
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/Effects"), QStringLiteral("org.kde.kwin.Effects"),
                                                      on ? QStringLiteral("loadEffect") : QStringLiteral("unloadEffect"));
        message << effect;
        QDBusConnection::sessionBus().asyncCall(message);
    }
    reconfigureKWin();
    Q_EMIT transparencyChanged();
}

namespace
{
// The Wild OS defaults from /etc/xdg/kdeglobals, at 100%.
struct FontKey {
    const char *group;
    const char *key;
    const char *fallback;
    double base;
};
const FontKey fontKeys[] = {
    {"General", "font", "Albert Sans,10,-1,5,50,0,0,0,0,0", 10},
    {"General", "menuFont", "Albert Sans,10,-1,5,50,0,0,0,0,0", 10},
    {"General", "toolBarFont", "Albert Sans,10,-1,5,50,0,0,0,0,0", 10},
    {"General", "smallestReadableFont", "Albert Sans,9,-1,5,50,0,0,0,0,0", 9},
    {"General", "fixed", "Hack,10,-1,5,50,0,0,0,0,0", 10},
    {"WM", "activeFont", "Albert Sans,10,-1,5,550,0,0,0,0,0,0,0,0,0,0,1", 10},
};
}

void System::readTextScale()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
    const QString font = config->group(QStringLiteral("General")).readEntry("font", QString::fromLatin1(fontKeys[0].fallback));
    const double size = font.section(QLatin1Char(','), 1, 1).toDouble();
    m_textScale = size > 0 ? int(std::lround(size * 10.0)) : 100;
    m_fontFamily = font.section(QLatin1Char(','), 0, 0).trimmed();
    if (m_fontFamily.isEmpty()) {
        m_fontFamily = defaultFontFamily();
    }
    Q_EMIT textScaleChanged();
}

QString System::defaultFontFamily() const
{
    return QStringLiteral("Albert Sans");
}

// Every font entry the desktop uses, changed together by `change`, which
// gets each entry's fields and its 100% size. The entries are written in the form the defaults use: ten fields, which
// Qt 5 apps can still read, and the Qt 6 form for the window title font,
// which keeps its 550 weight.
void System::writeFonts(const std::function<void(QStringList &fields, const QString &key, double base)> &change)
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
    for (const FontKey &f : fontKeys) {
        KConfigGroup group = config->group(QString::fromLatin1(f.group));
        QStringList fields = group.readEntry(f.key, QString::fromLatin1(f.fallback)).split(QLatin1Char(','));
        if (fields.size() < 2) {
            fields = QString::fromLatin1(f.fallback).split(QLatin1Char(','));
        }
        const QStringList before = fields;
        change(fields, QString::fromLatin1(f.key), f.base);
        if (fields != before) {
            group.writeEntry(f.key, fields.join(QLatin1Char(',')), KConfig::Notify);
        }
    }
    config->sync();
    readTextScale();

    // The same two announcements the fonts module makes: the platform theme
    // in every running Qt app rereads the font on the first, older toolkits
    // listen for the second (1 is FontChanged). KDE's GTK module (kded
    // gtkconfig) sees the kdeglobals change itself and passes the font on to
    // GTK's settings.ini, gsettings and xsettingsd.
    QDBusConnection::sessionBus().send(QDBusMessage::createSignal(QStringLiteral("/KDEPlatformTheme"),
                                                                  QStringLiteral("org.kde.KDEPlatformTheme"),
                                                                  QStringLiteral("refreshFonts")));
    auto notify = QDBusMessage::createSignal(QStringLiteral("/KGlobalSettings"), QStringLiteral("org.kde.KGlobalSettings"), QStringLiteral("notifyChange"));
    notify << 1 << 0;
    QDBusConnection::sessionBus().send(notify);
    // KWin reads the window title font when it reloads its settings.
    reconfigureKWin();
}

void System::setTextScale(int percent)
{
    const QLocale c = QLocale::c();
    writeFonts([&](QStringList &fields, const QString &, double base) {
        const double size = std::round(base * percent / 100.0 * 2.0) / 2.0;
        fields[1] = c.toString(size, 'g', 4);
    });
}

// The fixed-width font stays as it is: terminals and code need one.
void System::setFontFamily(const QString &family)
{
    // A comma would split the entry into the wrong fields.
    const QString name = family.trimmed();
    if (name.isEmpty() || name.contains(QLatin1Char(','))) {
        return;
    }
    writeFonts([&](QStringList &fields, const QString &key, double) {
        if (key != QLatin1String("fixed")) {
            fields[0] = name;
        }
    });
}

// USBGuard is a system service; systemd asks for the administrator password
// through polkit before switching it.
void System::setUsbProtection(bool on)
{
    const QString service = QStringLiteral("org.freedesktop.systemd1");
    const QString path = QStringLiteral("/org/freedesktop/systemd1");
    const QString manager = QStringLiteral("org.freedesktop.systemd1.Manager");
    // usbguard-dbus requires usbguard and is enabled on its own, so left
    // enabled it started USBGuard again at the next start-up.
    const QStringList units = {QStringLiteral("usbguard.service"), QStringLiteral("usbguard-dbus.service")};

    auto unitFiles = QDBusMessage::createMethodCall(service, path, manager, on ? QStringLiteral("EnableUnitFiles") : QStringLiteral("DisableUnitFiles"));
    if (on) {
        unitFiles << units << false << true;
    } else {
        unitFiles << units << false;
    }
    unitFiles.setInteractiveAuthorizationAllowed(true);
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(unitFiles, 120000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, on, service, path, manager] {
        watcher->deleteLater();
        if (watcher->isError()) {
            const QString name = watcher->error().name();
            Q_EMIT usbProtectionFailed(name.contains(QLatin1String("AccessDenied")) || name.contains(QLatin1String("Interactive"))
                                           ? tr("USB protection was not changed because the password was not given.")
                                           : tr("USB protection could not be changed. %1").arg(watcher->error().message()));
            refreshSecurity();
            return;
        }
        auto unit = QDBusMessage::createMethodCall(service, path, manager, on ? QStringLiteral("StartUnit") : QStringLiteral("StopUnit"));
        unit << QStringLiteral("usbguard.service") << QStringLiteral("replace");
        unit.setInteractiveAuthorizationAllowed(true);
        auto next = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(unit, 120000), this);
        connect(next, &QDBusPendingCallWatcher::finished, this, [this, next] {
            next->deleteLater();
            // The service takes a moment to settle either way.
            QTimer::singleShot(1500, this, &System::refreshSecurity);
        });
    });
}

namespace
{
QDBusMessage logindCall(const QString &method)
{
    return QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.login1"),
                                          QStringLiteral("/org/freedesktop/login1"),
                                          QStringLiteral("org.freedesktop.login1.Manager"),
                                          method);
}
}

// Secure Boot can only be switched in the firmware's own settings. Where the
// firmware supports it, logind can ask for them on the next start, so the
// page can offer to go straight there instead of naming keys to press.
bool System::canRestartToFirmware() const
{
    const QDBusMessage reply = QDBusConnection::systemBus().call(logindCall(QStringLiteral("CanRebootToFirmwareSetup")), QDBus::Block, 3000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return false;
    }
    const QString answer = reply.arguments().constFirst().toString();
    return answer == QLatin1String("yes") || answer == QLatin1String("challenge");
}

void System::restartToFirmware()
{
    auto message = logindCall(QStringLiteral("SetRebootToFirmwareSetup"));
    message << true;
    message.setInteractiveAuthorizationAllowed(true);
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(message, 120000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (watcher->isError()) {
            Q_EMIT firmwareRestartFailed(tr("The computer could not be set to open its firmware settings. %1").arg(watcher->error().message()));
            return;
        }
        // Plasma's own restart path, so open apps get the chance to save.
        QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(QStringLiteral("org.kde.Shutdown"),
                                                                               QStringLiteral("/Shutdown"),
                                                                               QStringLiteral("org.kde.Shutdown"),
                                                                               QStringLiteral("logoutAndReboot")));
    });
}

namespace
{
const QString policyHelper = QStringLiteral("/usr/libexec/wildos/settings-update-policy");
const QString scheduleHelper = QStringLiteral("/usr/libexec/wildos/settings-update-schedule");
const QString protectionHelper = QStringLiteral("/usr/libexec/wildos/settings-protection");
}

void System::readProtectionLevel()
{
    QFile file(QStringLiteral("/etc/wildos/protection-level"));
    QString level = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
    if (level != QLatin1String("strict") && level != QLatin1String("maximum")) {
        level = QStringLiteral("standard");
    }
    if (level != m_protectionLevel) {
        m_protectionLevel = level;
        Q_EMIT protectionLevelChanged();
    }
}

// The screen lock is the person's own setting, so the levels only tighten
// it: Strict locks after at most 5 minutes, Maximum after at most 2, both
// at once with no grace period and on waking. Standard leaves it as it is.
void System::applyLockTimes(const QString &level)
{
    const int most = level == QLatin1String("maximum") ? 2 : level == QLatin1String("strict") ? 5 : 0;
    if (most == 0) {
        return;
    }
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kscreenlockerrc"));
    KConfigGroup daemon = config->group(QStringLiteral("Daemon"));
    daemon.writeEntry("Autolock", true, KConfig::Notify);
    daemon.writeEntry("LockOnResume", true, KConfig::Notify);
    daemon.writeEntry("LockGrace", 0, KConfig::Notify);
    daemon.writeEntry("Timeout", qMin(daemon.readEntry("Timeout", 5), most), KConfig::Notify);
    config->sync();
}

// The firewall, USB, Bluetooth and camera parts need root; the helper takes
// only the three level names, and polkit asks for the password.
void System::setProtectionLevel(const QString &level)
{
    if (m_protectionBusy || level == m_protectionLevel
        || (level != QLatin1String("standard") && level != QLatin1String("strict") && level != QLatin1String("maximum"))) {
        return;
    }
    m_protectionBusy = true;
    Q_EMIT protectionLevelChanged();
    auto process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process, level](int code) {
        process->deleteLater();
        m_protectionBusy = false;
        if (code == 0) {
            applyLockTimes(level);
        } else if (code == 126 || code == 127) {
            Q_EMIT protectionLevelFailed(tr("The level was not changed because the password was not given."));
        } else {
            Q_EMIT protectionLevelFailed(tr("The level could not be changed."));
        }
        readProtectionLevel();
        Q_EMIT protectionLevelChanged();
        refreshSecurity();
    });
    process->start(QStringLiteral("pkexec"), {protectionHelper, level});
}

void System::refreshUpdatePolicy()
{
    auto process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process] {
        process->deleteLater();
        const QString dump = QString::fromUtf8(process->readAllStandardOutput());
        const auto value = [&dump](const QString &key) {
            const auto match = QRegularExpression(QStringLiteral("^%1 \"([^\"]*)\";$").arg(QRegularExpression::escape(key)), QRegularExpression::MultilineOption)
                                   .match(dump);
            return match.hasMatch() ? match.captured(1) : QString();
        };
        // The channel is the Suites line of the Wild OS source.
        QString channel = QStringLiteral("stable");
        QFile sources(QStringLiteral("/etc/apt/sources.list.d/wildos.sources"));
        if (sources.open(QIODevice::ReadOnly)) {
            const auto match = QRegularExpression(QStringLiteral("^Suites:\\s*(\\S+)"), QRegularExpression::MultilineOption)
                                   .match(QString::fromUtf8(sources.readAll()));
            if (match.hasMatch()) {
                channel = match.captured(1);
            }
        }
        m_updatePolicy = {
            {QStringLiteral("channel"), channel},
            {QStringLiteral("channelAvailable"), sources.exists() && QFileInfo(policyHelper).isExecutable()},
            {QStringLiteral("available"), hasProgram(QStringLiteral("unattended-upgrade")) && QFileInfo(policyHelper).isExecutable()},
            {QStringLiteral("auto"), value(QStringLiteral("APT::Periodic::Unattended-Upgrade")) == QLatin1String("1")},
            // settings-update-policy writes this file only for "idle".
            {QStringLiteral("restart"),
             QFileInfo::exists(QStringLiteral("/etc/apt/apt.conf.d/52wildos-restart")) ? QStringLiteral("idle") : QStringLiteral("ask")},
        };
        readUpdateSchedule();
        Q_EMIT updatePolicyChanged();
    });
    process->start(QStringLiteral("apt-config"), {QStringLiteral("dump")});
}

// Writing apt's configuration needs root. The helper only ever writes the
// Wild OS files, and polkit asks for the password.
void System::setUpdatePolicy(const QString &key, const QString &value)
{
    auto process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process](int code) {
        process->deleteLater();
        if (code == 126 || code == 127) {
            Q_EMIT updatePolicyFailed(tr("The setting was not changed because the password was not given."));
        } else if (code != 0) {
            Q_EMIT updatePolicyFailed(tr("The setting could not be changed."));
        }
        refreshUpdatePolicy();
        refreshSecurity();
    });
    process->start(QStringLiteral("pkexec"), {policyHelper, key, value});
    // Show the new state straight away; a refusal puts it back.
    if (key == QLatin1String("auto")) {
        m_updatePolicy.insert(QStringLiteral("auto"), value == QLatin1String("on"));
    } else if (key == QLatin1String("channel")) {
        m_updatePolicy.insert(QStringLiteral("channel"), value);
    } else if (key == QLatin1String("install")) {
        m_updatePolicy.insert(QStringLiteral("autoInstall"), value == QLatin1String("auto"));
    } else {
        m_updatePolicy.insert(QStringLiteral("restart"), value);
    }
    Q_EMIT updatePolicyChanged();
}

// Pausing and active hours, kept beside the apt settings above so the page
// reads one map.
void System::readUpdateSchedule()
{
    const QDateTime paused = UpdateSchedule::pausedUntil();
    const UpdateSchedule::Hours hours = UpdateSchedule::activeHours();
    m_updatePolicy.insert(QStringLiteral("scheduleAvailable"), QFileInfo(scheduleHelper).isExecutable());
    m_updatePolicy.insert(QStringLiteral("pausedUntil"), paused);
    m_updatePolicy.insert(QStringLiteral("paused"), paused.isValid());
    m_updatePolicy.insert(QStringLiteral("activeAuto"), UpdateSchedule::automatic());
    m_updatePolicy.insert(QStringLiteral("activeLearned"), hours.learned);
    m_updatePolicy.insert(QStringLiteral("activeStart"), hours.start);
    m_updatePolicy.insert(QStringLiteral("activeEnd"), hours.end);
    m_updatePolicy.insert(QStringLiteral("autoInstall"), QFileInfo::exists(UpdateSchedule::autoInstallFile));

    const KConfig last(UpdateSchedule::lastInstallFile, KConfig::SimpleConfig);
    const KConfigGroup install = last.group(QStringLiteral("Install"));
    const qint64 ran = install.readEntry("Time", qint64(0));
    m_updatePolicy.insert(QStringLiteral("lastInstall"), ran > 0 ? QDateTime::fromSecsSinceEpoch(ran) : QDateTime());
    m_updatePolicy.insert(QStringLiteral("lastInstallResult"), install.readEntry("Result", QString()));
    const KConfig waited(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + UpdateSchedule::heldFileName, KConfig::SimpleConfig);
    const KConfigGroup held = waited.group(QStringLiteral("Held"));
    const qint64 heldAt = held.readEntry("Time", qint64(0));
    m_updatePolicy.insert(QStringLiteral("restartHeld"), heldAt > 0 ? QDateTime::fromSecsSinceEpoch(heldAt) : QDateTime());
    m_updatePolicy.insert(QStringLiteral("restartHeldBy"), held.readEntry("By", QString()));
}

// No password: settings-update-schedule takes only a pause, resume or
// active hours (org.wildos.settings.update-schedule).
void System::setUpdateSchedule(const QStringList &request)
{
    auto process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process](int code) {
        process->deleteLater();
        if (code != 0) {
            Q_EMIT updatePolicyFailed(tr("The setting could not be changed."));
        }
        readUpdateSchedule();
        Q_EMIT updatePolicyChanged();
    });
    process->start(QStringLiteral("pkexec"), QStringList{scheduleHelper} + request);
}

QString System::storeApp() const
{
    if (hasProgram(QStringLiteral("wildos-store"))) {
        return QStringLiteral("wildos-store");
    }
    if (hasProgram(QStringLiteral("plasma-discover"))) {
        return QStringLiteral("plasma-discover");
    }
    return {};
}

void System::openStore(const QString &mode)
{
    const QString app = storeApp();
    const bool updates = mode == QLatin1String("updates");
    if (app == QLatin1String("wildos-store")) {
        QProcess::startDetached(app, updates ? QStringList{QStringLiteral("--page"), QStringLiteral("updates")} : QStringList{});
    } else if (!app.isEmpty()) {
        QProcess::startDetached(app, updates ? QStringList{QStringLiteral("--mode"), QStringLiteral("update")} : QStringList{});
    }
}

namespace
{
// "Wallpaper/org.kde.image/General" names nested groups.
KConfigGroup groupAt(const KSharedConfigPtr &config, const QString &path)
{
    const QStringList names = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    KConfigGroup group = config->group(names.value(0));
    for (int i = 1; i < names.size(); ++i) {
        group = group.group(names.at(i));
    }
    return group;
}
}

QVariant System::config(const QString &file, const QString &group, const QString &key, const QVariant &fallback) const
{
    KSharedConfigPtr config = KSharedConfig::openConfig(file);
    config->reparseConfiguration();
    const KConfigGroup g = groupAt(config, group);
    if (!g.hasKey(key)) {
        return fallback;
    }
    switch (fallback.typeId()) {
    case QMetaType::Bool:
        return g.readEntry(key, fallback.toBool());
    case QMetaType::Int:
        return g.readEntry(key, fallback.toInt());
    case QMetaType::Double:
        return g.readEntry(key, fallback.toDouble());
    default:
        return g.readEntry(key, fallback.toString());
    }
}

void System::setConfig(const QString &file, const QString &group, const QString &key, const QVariant &value)
{
    KSharedConfigPtr config = KSharedConfig::openConfig(file);
    KConfigGroup g = groupAt(config, group);
    g.writeEntry(key, value, KConfig::Notify);
    config->sync();
}

void System::reloadKWin()
{
    reconfigureKWin();
}

// Powerdevil rereads its settings when told to; this is what its own
// settings module calls after saving.
void System::reloadPowerManagement()
{
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.Solid.PowerManagement"), QStringLiteral("/org/kde/Solid/PowerManagement"),
                                                  QStringLiteral("org.kde.Solid.PowerManagement"), QStringLiteral("refreshStatus"));
    QDBusConnection::sessionBus().asyncCall(message);
}

namespace
{
const QString profileService = QStringLiteral("org.kde.Solid.PowerManagement");
const QString profilePath = QStringLiteral("/org/kde/Solid/PowerManagement/Actions/PowerProfile");
const QString profileInterface = QStringLiteral("org.kde.Solid.PowerManagement.Actions.PowerProfile");
}

void System::refreshPower()
{
    auto choices = QDBusMessage::createMethodCall(profileService, profilePath, profileInterface, QStringLiteral("profileChoices"));
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(choices), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        QDBusPendingReply<QStringList> reply = *watcher;
        m_powerProfiles = reply.isError() ? QStringList() : reply.value();
        auto current = QDBusMessage::createMethodCall(profileService, profilePath, profileInterface, QStringLiteral("currentProfile"));
        auto next = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(current), this);
        connect(next, &QDBusPendingCallWatcher::finished, this, [this, next] {
            next->deleteLater();
            QDBusPendingReply<QString> reply = *next;
            m_powerProfile = reply.isError() ? QString() : reply.value();
            Q_EMIT powerChanged();
        });
    });
}

void System::setPowerProfile(const QString &profile)
{
    auto message = QDBusMessage::createMethodCall(profileService, profilePath, profileInterface, QStringLiteral("setProfile"));
    message << profile;
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        refreshPower();
    });
    m_powerProfile = profile;
    Q_EMIT powerChanged();
}

void System::reloadScreenLocker()
{
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.ScreenSaver"), QStringLiteral("/ScreenSaver"),
                                                  QStringLiteral("org.kde.screensaver"), QStringLiteral("configure"));
    QDBusConnection::sessionBus().asyncCall(message);
}

namespace
{
// Windows mode's status (boards 4.13 and 4.14) is at the left end of the
// bar in both styles. A bar from when floating put it just before Start gets
// it moved back: Plasma's scripting can't reorder a panel, so the item is
// taken off and dropped on the bar's first pixel, which a panel takes to mean
// "before everything". It holds no settings of its own to lose; it is locked
// again afterwards, as the layout locks it.
const QString placeWinModeScript = taskbarsScript + QStringLiteral(
    "taskbars.forEach(function (p) {"
    "  var all = p.widgets();"
    "  all.sort(function (a, b) { return a.geometry.x - b.geometry.x; });"
    "  var w = -1;"
    "  for (var i = 0; i < all.length; i++) {"
    "    if (all[i].type === 'org.wildos.winmode') w = i;"
    "  }"
    "  if (w <= 0) return;"
    "  var locked = p.locked;"
    "  p.locked = false;"
    "  all[w].remove();"
    "  var item = p.addWidget('org.wildos.winmode', 0, 0, -1, -1);"
    "  if (item) { item.currentConfigGroup = []; item.writeConfig('immutability', 2); item.locked = true; }"
    "  p.locked = locked;"
    "});");
}

// Windows 10 offered the top edge too, and some people want the taskbar
// where a Mac or GNOME puts its bar. Plasma moves the panel and every popup
// that hangs off it; the rest of Wild OS that has to know (hot corners, the
// floating style, the underglow) reads Position.
void System::setTaskbarTop(bool top)
{
    setTaskbarPosition(top ? QStringLiteral("top") : QStringLiteral("bottom"));
}

// Every taskbar (wildos-shell's panel) follows the key, fading out, moving
// and fading back in, so nothing is moved from here.
void System::setTaskbarPosition(const QString &position)
{
    const QString edge = QStringList{QStringLiteral("top"), QStringLiteral("left"), QStringLiteral("right")}.contains(position) ? position : QStringLiteral("bottom");
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(QStringLiteral("Taskbar")).writeEntry("Position", edge, KConfig::Notify);
    wildos->sync();
    if (edge != m_taskbarPosition) {
        m_taskbarPosition = edge;
        m_taskbarTop = edge == QLatin1String("top");
        Q_EMIT taskbarTopChanged();
    }
}

// The panel (wildos-shell) watches this key and redraws straight away.
void System::setTaskbarFloating(bool floating)
{
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(QStringLiteral("Taskbar")).writeEntry("Style", floating ? QStringLiteral("floating") : QStringLiteral("docked"), KConfig::Notify);
    wildos->sync();
    // The panel's height keeps maximised windows clear of the bar: 52 px
    // docked, 76 floating (62 px pills 14 px above the screen edge) at
    // Standard, in proportion at the other sizes. The panel keeps it in
    // step itself too; setting it here moves the windows straight away.
    const int size = taskbarSize();
    const int height = floating ? qRound(size * 62.0 / 52.0) + 14 : size;
    evaluatePlasmaScript(taskbarsScript + QStringLiteral("taskbars.forEach(function (p) { if (p.location === 'bottom' || p.location === 'top' || p.location === 'left' || p.location === 'right') p.height = %1; });").arg(height));
    evaluatePlasmaScript(placeWinModeScript);
    if (floating != m_taskbarFloating) {
        m_taskbarFloating = floating;
        Q_EMIT taskbarFloatingChanged();
    }
}

// The top bar (boards 4.15 to 4.20) is a Plasma panel per screen holding the
// one widget org.wildos.topbar, which draws the whole bar. Plasma gives it
// what a panel has: the space windows keep clear of, hiding at the edge,
// upright placement on the left or right, and a bar on each screen.
// wildosrc [TopBar] is the record the widget and this page share; the
// panels are brought in line with it here through Plasma's scripting.
namespace
{
const QString topBarGroup = QStringLiteral("TopBar");
const QStringList topBarEdges = {QStringLiteral("top"), QStringLiteral("left"), QStringLiteral("right")};

QString topBarScreenGroup(const QString &screen)
{
    return QStringLiteral("Screen %1").arg(screen);
}

QString oneOf(const QString &value, const QStringList &allowed)
{
    return allowed.contains(value) ? value : allowed.constFirst();
}

QString compactJson(const QJsonDocument &document)
{
    return QString::fromUtf8(document.toJson(QJsonDocument::Compact));
}

QStringList connectedScreens()
{
    QStringList names;
    const auto screens = QGuiApplication::screens();
    for (const QScreen *screen : screens) {
        if (!screen->name().isEmpty()) {
            names << screen->name();
        }
    }
    return names;
}

// Plasma numbers the main display 0, so the bar there keeps Position and
// the Super+Alt+B shortcut whichever connector it is on. A shortcut belongs
// to one widget, so the others give it up first. A second bar on a
// connected screen is a leftover and goes; bars for displays that are
// unplugged stay, and come back with them.
const QString applyTopBarScript = QStringLiteral(
    "var want = %1;"
    "var bars = panels().filter(function (p) { return p.widgets('org.wildos.topbar').length > 0; });"
    "if (!want.enabled) {"
    "  bars.forEach(function (p) { p.remove(); });"
    "} else {"
    "  var kept = {};"
    "  var placed = [];"
    "  want.screens.forEach(function (s) {"
    "    var id = screenForConnector(s.connector);"
    "    if (id < 0) return;"
    "    var location = id === 0 ? want.main : s.location;"
    "    var p = null;"
    "    bars.forEach(function (b) { if (!p && b.screen === id && !kept[b.id]) p = b; });"
    "    if (!p) {"
    "      p = new Panel;"
    "      p.screen = id;"
    "      p.location = location;"
    "      p.addWidget('org.wildos.topbar');"
    "    }"
    "    kept[p.id] = true;"
    "    placed.push({ panel: p, location: location, main: id === 0 });"
    "  });"
    "  bars.forEach(function (b) { if (!kept[b.id] && b.screen >= 0) b.remove(); });"
    "  placed.forEach(function (e) {"
    "    var p = e.panel;"
    "    if (p.location !== e.location) p.location = e.location;"
    "    p.lengthMode = 'fill';"
    "    p.floating = false;"
    "    p.hiding = want.hiding;"
    "    p.height = want.height;"
    "    p.locked = true;"
    "    p.widgets('org.wildos.topbar').forEach(function (w) {"
    "      w.currentConfigGroup = [];"
    "      w.writeConfig('immutability', 2);"
    "      w.locked = true;"
    "      if (!e.main) w.globalShortcut = '';"
    "    });"
    "  });"
    "  placed.forEach(function (e) {"
    "    if (e.main) e.panel.widgets('org.wildos.topbar').forEach(function (w) { w.globalShortcut = 'Meta+Alt+B'; });"
    "  });"
    "}");

const QString readTopBarScript = QStringLiteral(
    "var connectors = %1;"
    "var out = { bars: 0, screens: {} };"
    "panels().forEach(function (p) {"
    "  if (p.widgets('org.wildos.topbar').length === 0) return;"
    "  out.bars++;"
    "  connectors.forEach(function (c) {"
    "    if (screenForConnector(c) === p.screen) out.screens[c] = { location: p.location, hiding: p.hiding, main: p.screen === 0 };"
    "  });"
    "});"
    "print(JSON.stringify(out));");
}

void System::readTopBarConfig()
{
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->reparseConfiguration();
    const KConfigGroup group = wildos->group(topBarGroup);
    QVariantMap positions;
    const auto groups = group.groupList();
    for (const QString &name : groups) {
        const QString position = group.group(name).readEntry("Position");
        if (name.startsWith(QLatin1String("Screen ")) && !position.isEmpty()) {
            positions.insert(name.mid(7), oneOf(position, topBarEdges));
        }
    }
    const QVariantMap next{
        {QStringLiteral("enabled"), group.readEntry("Enabled", false)},
        {QStringLiteral("size"), oneOf(group.readEntry("Size"), {QStringLiteral("standard"), QStringLiteral("compact")})},
        {QStringLiteral("position"), oneOf(group.readEntry("Position"), topBarEdges)},
        {QStringLiteral("autoHide"), group.readEntry("AutoHide", false)},
        {QStringLiteral("displays"), oneOf(group.readEntry("Displays"), {QStringLiteral("same"), QStringLiteral("each")})},
        {QStringLiteral("look"), oneOf(group.readEntry("Look"), {QStringLiteral("glass"), QStringLiteral("clear"), QStringLiteral("taskbar")})},
        {QStringLiteral("layout"), group.readEntry("Layout")},
        {QStringLiteral("positions"), positions},
    };
    if (next != m_topBar) {
        m_topBar = next;
        Q_EMIT topBarChanged();
    }
}

void System::readTopBar()
{
    readTopBarConfig();
    const QString answer = evaluatePlasmaScript(readTopBarScript.arg(compactJson(QJsonDocument(QJsonArray::fromStringList(connectedScreens())))));
    const QJsonObject state = QJsonDocument::fromJson(answer.toUtf8()).object();
    // No answer means plasmashell is not there to ask; wildosrc stands
    // until it is.
    if (!state.contains(QLatin1String("bars"))) {
        return;
    }

    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    KConfigGroup group = wildos->group(topBarGroup);
    bool changed = false;
    const auto updateText = [&changed](KConfigGroup g, const char *key, const QString &value) {
        if (g.readEntry(key) != value) {
            g.writeEntry(key, value, KConfig::Notify);
            changed = true;
        }
    };
    const auto updateFlag = [&changed](KConfigGroup g, const char *key, bool value) {
        if (g.readEntry(key, false) != value || !g.hasKey(key)) {
            g.writeEntry(key, value, KConfig::Notify);
            changed = true;
        }
    };

    const bool enabled = state.value(QLatin1String("bars")).toInt() > 0;
    updateFlag(group, "Enabled", enabled);
    if (enabled) {
        const QJsonObject bars = state.value(QLatin1String("screens")).toObject();
        const bool each = m_topBar.value(QStringLiteral("displays")).toString() == QLatin1String("each");
        for (auto it = bars.constBegin(); it != bars.constEnd(); ++it) {
            const QJsonObject bar = it.value().toObject();
            const QString location = oneOf(bar.value(QLatin1String("location")).toString(), topBarEdges);
            if (bar.value(QLatin1String("main")).toBool()) {
                updateText(group, "Position", location);
                updateFlag(group, "AutoHide", bar.value(QLatin1String("hiding")).toString() == QLatin1String("autohide"));
            } else if (each) {
                updateText(group.group(topBarScreenGroup(it.key())), "Position", location);
            }
        }
    }
    if (changed) {
        wildos->sync();
        readTopBarConfig();
    }
}

void System::applyTopBar()
{
    const QVariantMap positions = m_topBar.value(QStringLiteral("positions")).toMap();
    const QString main = m_topBar.value(QStringLiteral("position")).toString();
    const bool each = m_topBar.value(QStringLiteral("displays")).toString() == QLatin1String("each");
    QJsonArray screens;
    const QStringList names = connectedScreens();
    for (const QString &name : names) {
        const QString location = each ? positions.value(name, main).toString() : main;
        screens.append(QJsonObject{{QStringLiteral("connector"), name}, {QStringLiteral("location"), location}});
    }
    const QJsonObject want{
        {QStringLiteral("enabled"), m_topBar.value(QStringLiteral("enabled")).toBool()},
        {QStringLiteral("main"), main},
        {QStringLiteral("hiding"), m_topBar.value(QStringLiteral("autoHide")).toBool() ? QStringLiteral("autohide") : QStringLiteral("none")},
        // The bar's panel view sets the exact thickness from the widget once
        // it is up (wildos-shell's Panel.qml); this gives it its room from
        // the start.
        {QStringLiteral("height"), m_topBar.value(QStringLiteral("size")).toString() == QLatin1String("compact") ? 24 : 32},
        {QStringLiteral("screens"), screens},
    };
    evaluatePlasmaScript(applyTopBarScript.arg(compactJson(QJsonDocument(want))));
}

void System::setTopBar(const QString &key, const QVariant &value)
{
    static const QStringList keys = {QStringLiteral("Enabled"), QStringLiteral("Size"), QStringLiteral("Position"),
                                     QStringLiteral("AutoHide"), QStringLiteral("Displays"), QStringLiteral("Look")};
    if (!keys.contains(key)) {
        return;
    }
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(topBarGroup).writeEntry(key, value, KConfig::Notify);
    wildos->sync();
    readTopBarConfig();
    // The look is drawn by the bar and its panel view, which both watch
    // wildosrc; everything else changes the panels themselves.
    if (key != QLatin1String("Look")) {
        applyTopBar();
    }
}

void System::setTopBarScreenPosition(const QString &screen, const QString &position)
{
    if (screen.isEmpty() || !topBarEdges.contains(position)) {
        return;
    }
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(topBarGroup).group(topBarScreenGroup(screen)).writeEntry("Position", position, KConfig::Notify);
    wildos->sync();
    readTopBarConfig();
    applyTopBar();
}

void System::editTopBar()
{
    if (!m_topBar.value(QStringLiteral("enabled")).toBool()) {
        setTopBar(QStringLiteral("Enabled"), true);
    }
    KSharedConfigPtr wildos = KSharedConfig::openConfig(QStringLiteral("wildosrc"));
    wildos->group(topBarGroup).writeEntry("EditRequested", QString::number(QDateTime::currentMSecsSinceEpoch()), KConfig::Notify);
    wildos->sync();
}

QString System::topBarProjectsFolder() const
{
    const QString projects = QDir::homePath() + QStringLiteral("/Projects");
    return QFileInfo(projects).isDir() ? projects : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}
