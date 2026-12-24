#include "catalog.h"
#include "regionlocale.h"

#include "clockformat.h"

#include "flatpakbackend.h"
#include "localpackage.h"
#include "packagekitbackend.h"
#include "packagesizes.h"
#include "sources.h"
#include "steaminstaller.h"
#include "storeapp.h"
#include "timing.h"

#include <QCollator>
#include <AppStreamQt/bundle.h>
#include <AppStreamQt/developer.h>
#include <AppStreamQt/icon.h>
#include <AppStreamQt/launchable.h>
#include <AppStreamQt/pool.h>
#include <AppStreamQt/screenshot.h>

#include <KApplicationTrader>
#include <KService>
#include <KSycoca>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTime>
#include <QTimer>
#include <QUrl>

#include <algorithm>

Catalog *Catalog::s_instance = nullptr;

namespace
{
bool cataloguesOnly = false;
}

void Catalog::setCataloguesOnly(bool on)
{
    cataloguesOnly = on;
}

Q_LOGGING_CATEGORY(lcStore, "wildos.store", QtWarningMsg)

namespace
{
struct CategoryDef {
    const char *id;
    const char *label;
    QStringList freedesktop;
};

const QList<CategoryDef> &appCategoryDefs()
{
    static const QList<CategoryDef> defs = {
        {"office", QT_TRANSLATE_NOOP("Catalog", "Office"), {QStringLiteral("Office")}},
        {"internet", QT_TRANSLATE_NOOP("Catalog", "Internet"), {QStringLiteral("Network")}},
        {"graphics", QT_TRANSLATE_NOOP("Catalog", "Photos and graphics"), {QStringLiteral("Graphics")}},
        {"media", QT_TRANSLATE_NOOP("Catalog", "Music and video"), {QStringLiteral("AudioVideo"), QStringLiteral("Audio"), QStringLiteral("Video")}},
        {"education", QT_TRANSLATE_NOOP("Catalog", "Learning"), {QStringLiteral("Education"), QStringLiteral("Science")}},
        {"development", QT_TRANSLATE_NOOP("Catalog", "Developer tools"), {QStringLiteral("Development")}},
        {"utilities", QT_TRANSLATE_NOOP("Catalog", "Utilities"), {QStringLiteral("Utility")}},
        {"system", QT_TRANSLATE_NOOP("Catalog", "System"), {QStringLiteral("System"), QStringLiteral("Settings")}},
    };
    return defs;
}

const QList<CategoryDef> &gameCategoryDefs()
{
    static const QList<CategoryDef> defs = {
        {"game-action", QT_TRANSLATE_NOOP("Catalog", "Action"), {QStringLiteral("ActionGame"), QStringLiteral("Shooter")}},
        {"game-adventure", QT_TRANSLATE_NOOP("Catalog", "Adventure"), {QStringLiteral("AdventureGame"), QStringLiteral("RolePlaying")}},
        {"game-arcade", QT_TRANSLATE_NOOP("Catalog", "Arcade"), {QStringLiteral("ArcadeGame")}},
        {"game-puzzle", QT_TRANSLATE_NOOP("Catalog", "Puzzles"), {QStringLiteral("LogicGame"), QStringLiteral("BlocksGame")}},
        {"game-board", QT_TRANSLATE_NOOP("Catalog", "Board and cards"), {QStringLiteral("BoardGame"), QStringLiteral("CardGame")}},
        {"game-strategy", QT_TRANSLATE_NOOP("Catalog", "Strategy"), {QStringLiteral("StrategyGame")}},
        {"game-sports", QT_TRANSLATE_NOOP("Catalog", "Sports and racing"), {QStringLiteral("SportsGame")}},
        {"game-emulator", QT_TRANSLATE_NOOP("Catalog", "Emulators"), {QStringLiteral("Emulator")}},
    };
    return defs;
}

const QString allApps = QStringLiteral("@apps");
const QString allGames = QStringLiteral("@games");
const QString recentClearedKey = QStringLiteral("updates/recentClearedAt");

// Bump when the snapshot's layout changes; an older file is then ignored.
constexpr quint32 snapshotMagic = 0x57534331;
constexpr qint32 snapshotVersion = 3;

QString normalise(const QString &id)
{
    QString key = id.trimmed().toLower();
    if (key.endsWith(QLatin1String(".desktop"))) {
        key.chop(8);
    }
    return key;
}

QStringList strings(const QJsonValue &value)
{
    QStringList out;
    if (value.isString()) {
        out << value.toString();
    }
    for (const QJsonValue &v : value.toArray()) {
        out << v.toString();
    }
    return out;
}

int qualityOf(const AppStream::Component &c)
{
    int score = 0;
    if (!c.screenshotsAll().isEmpty()) {
        score += 3;
    }
    if (c.description().size() > 160) {
        score += 1;
    }
    if (c.customValue(QStringLiteral("flathub::verification::verified")) == QLatin1String("true")) {
        score += 2;
    }
    if (!c.developer().name().isEmpty()) {
        score += 1;
    }
    return score;
}

QString themeIcon(const QString &name)
{
    return QStringLiteral("image://theme/") + QString::fromUtf8(QUrl::toPercentEncoding(name));
}

// The catalogue's own icon for a component: the largest copy on disk, then
// the remote one, then the theme's. Done while building, because looking for
// files is too slow to do for every card as it is drawn.
QString iconFor(const AppStream::Component &c, bool flat, const QString &flatDir, const QSet<QString> &flatIcons, const Curated *curated)
{
    QString best;
    uint bestSize = 0;
    QString remote;
    QString stock;
    const QList<AppStream::Icon> icons = c.icons();
    for (const AppStream::Icon &icon : icons) {
        if (icon.kind() == AppStream::Icon::KindCached || icon.kind() == AppStream::Icon::KindLocal) {
            if (icon.width() <= bestSize && bestSize > 0) {
                continue;
            }
            // Flathub's icons are looked up in a listing made once per build;
            // a file check for each of thousands of icons took most of it.
            if (flat && !flatDir.isEmpty()) {
                const QString cached = QStringLiteral("%1/icons/%2x%3/%4").arg(flatDir).arg(icon.width()).arg(icon.height()).arg(icon.name());
                if (flatIcons.contains(cached)) {
                    best = cached;
                    bestSize = icon.width();
                    continue;
                }
            }
            const QString path = icon.url().isLocalFile() ? icon.url().toLocalFile() : icon.url().toString();
            if (QFileInfo::exists(path)) {
                best = path;
                bestSize = icon.width();
            }
        } else if (icon.kind() == AppStream::Icon::KindRemote && remote.isEmpty()) {
            remote = icon.url().toString();
        } else if (icon.kind() == AppStream::Icon::KindStock && stock.isEmpty()) {
            stock = icon.name();
        }
    }
    // Catalogue icons on disk first: the remote copies of older catalogue
    // entries are not always kept online.
    if (!best.isEmpty()) {
        return QUrl::fromLocalFile(best).toString();
    }
    if (!remote.isEmpty()) {
        return remote;
    }
    if (curated && !curated->icon.isEmpty()) {
        return themeIcon(curated->icon);
    }
    if (!stock.isEmpty()) {
        return themeIcon(stock);
    }
    return themeIcon(QStringLiteral("application-x-executable"));
}

QString displayName(const Record &r)
{
    if (r.curated && !r.curated->name.isEmpty()) {
        return curatedText(r.curated->name);
    }
    if (!r.flatName.isEmpty()) {
        return r.flatName;
    }
    return r.aptName.isEmpty() ? r.key : r.aptName;
}

void indexForSearch(Record &r)
{
    r.searchName = displayName(r).toLower();
    QStringList words{r.key, r.aptSummary, r.flatSummary, r.aptName, r.flatName, r.flatpakId};
    words += r.packages;
    if (r.curated) {
        words << r.curated->summary << r.curated->tagline << r.curated->insteadOf;
        for (const QString &text : {r.curated->name, r.curated->summary, r.curated->tagline, r.curated->insteadOf}) {
            words << curatedText(text);
        }
        words += r.curated->aliases;
    }
    for (const auto *c : {r.apt ? &*r.apt : nullptr, r.flat ? &*r.flat : nullptr}) {
        if (c) {
            words += c->categories();
        }
    }
    r.searchText = words.join(QLatin1Char(' ')).toLower();
}

QHash<QString, QStringList> categoriesFor(const QHash<QString, Record> &records, const QStringList &sorted)
{
    QHash<QString, QStringList> out;
    QList<const CategoryDef *> defs;
    for (const CategoryDef &d : appCategoryDefs()) {
        defs << &d;
    }
    for (const CategoryDef &d : gameCategoryDefs()) {
        defs << &d;
    }
    for (const QString &key : sorted) {
        const Record &r = records[key];
        const bool isGame = r.categories.contains(QStringLiteral("Game"));
        out[isGame ? allGames : allApps] << key;
        for (const CategoryDef *d : std::as_const(defs)) {
            const QString id = QString::fromLatin1(d->id);
            if (id.startsWith(QLatin1String("game")) != isGame) {
                continue;
            }
            bool in;
            if (r.curated && !r.curated->category.isEmpty()) {
                in = r.curated->category == id;
            } else {
                in = std::any_of(d->freedesktop.cbegin(), d->freedesktop.cend(), [&r](const QString &c) {
                    return r.categories.contains(c);
                });
            }
            if (in) {
                out[id] << key;
            }
        }
    }
    return out;
}

struct BuildInput {
    std::shared_ptr<AppStream::Pool> os;
    // Flathub first: an app in several sources takes its details from the
    // first that has it.
    QList<FlatPool> flat;
    const QList<Curated> *curated;
    QSet<QString> hidden;
};

// Joins both catalogues and the curated file. Runs on a pool thread; it only
// reads the pools, which AppStream guards with its own lock.
CatalogData buildCatalog(const BuildInput &in)
{
    CatalogData out;
    QSet<QString> flatIcons;
    QHash<QString, QString> dirOf;
    for (const FlatPool &f : in.flat) {
        dirOf.insert(f.remote, f.dir);
        QDirIterator it(f.dir + QStringLiteral("/icons"), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            flatIcons.insert(it.next());
        }
    }
    QHash<QString, Record> &records = out.records;
    QHash<QString, QString> &aliases = out.aliases;

    auto addComponent = [&](const AppStream::Component &c, const QString &remote) {
        const bool flat = !remote.isEmpty();
        if (c.kind() != AppStream::Component::KindDesktopApp) {
            return;
        }
        const QString key = normalise(c.id());
        if (in.hidden.contains(key)) {
            return;
        }
        Record &r = records[key];
        r.key = key;
        if (flat) {
            const AppStream::Bundle bundle = c.bundle(AppStream::Bundle::KindFlatpak);
            if (bundle.isEmpty() || r.flatRemotes.contains(remote)) {
                return;
            }
            r.flatRemotes << remote;
            r.flatRefs << bundle.id();
            if (!r.flat) {
                r.flat = c;
                r.flatpakRef = bundle.id();
                r.flatpakId = bundle.id().section(QLatin1Char('/'), 1, 1);
            }
        } else {
            // The catalogue and an installed app's own metainfo can both
            // describe it; the catalogue has the package name, so keep it.
            if (r.apt && !r.apt->packageNames().isEmpty() && c.packageNames().isEmpty()) {
                return;
            }
            r.apt = c;
            r.packages = c.packageNames();
        }
        r.quality = std::max(r.quality, qualityOf(c));
        for (const QString &cat : c.categories()) {
            if (!r.categories.contains(cat)) {
                r.categories << cat;
            }
        }
    };

    if (in.os) {
        for (const AppStream::Component &c : in.os->componentsByKind(AppStream::Component::KindDesktopApp).toList()) {
            addComponent(c, QString());
        }
    }
    for (const FlatPool &f : in.flat) {
        if (!f.pool) {
            continue;
        }
        for (const AppStream::Component &c : f.pool->componentsByKind(AppStream::Component::KindDesktopApp).toList()) {
            addComponent(c, f.remote);
        }
    }

    // Some apps carry different IDs in each catalogue (Thunderbird is
    // net.thunderbird.Thunderbird in one and org.mozilla.Thunderbird in the
    // other); the curated entry joins them under its first ID.
    for (const Curated &c : *in.curated) {
        QString home;
        for (const QString &id : c.ids) {
            if (records.contains(normalise(id))) {
                home = normalise(id);
                break;
            }
        }
        if (home.isEmpty()) {
            home = c.ids.isEmpty() ? c.key : normalise(c.ids.constFirst());
        }
        Record &r = records[home];
        r.key = home;
        r.curated = &c;
        for (const QString &id : c.ids) {
            const QString other = normalise(id);
            if (other == home || !records.contains(other)) {
                continue;
            }
            const Record moved = records.take(other);
            if (!r.apt && moved.apt) {
                r.apt = moved.apt;
                r.packages = moved.packages;
            }
            if (!r.flat && moved.flat) {
                r.flat = moved.flat;
                r.flatpakRef = moved.flatpakRef;
                r.flatpakId = moved.flatpakId;
                r.flatRemotes = moved.flatRemotes;
                r.flatRefs = moved.flatRefs;
            }
            r.quality = std::max(r.quality, moved.quality);
            for (const QString &cat : moved.categories) {
                if (!r.categories.contains(cat)) {
                    r.categories << cat;
                }
            }
            aliases.insert(other, home);
        }
        if (!c.packages.isEmpty()) {
            r.packages = c.packages;
        }
        if (!c.flatpak.isEmpty() && r.flatpakId.isEmpty()) {
            // Flathub data is not loaded yet; the ref is still known.
            r.flatpakId = c.flatpak;
            r.flatpakRef = QStringLiteral("app/%1/x86_64/stable").arg(c.flatpak);
        }
        r.quality += 10;
        // An app of ours that isn't installed has no catalogue entry to say
        // it belongs with the games, and Play lists what does.
        if (c.category == QLatin1String("games") && !r.categories.contains(QStringLiteral("Game"))) {
            r.categories << QStringLiteral("Game");
        }
        aliases.insert(c.key, home);
        for (const QString &id : c.ids) {
            aliases.insert(normalise(id), home);
        }
    }

    // Records the curated file named but neither catalogue carries, and that
    // have no package to fall back on, cannot be installed or shown.
    for (auto it = records.begin(); it != records.end();) {
        if (!it->apt && !it->flat && it->packages.isEmpty() && it->flatpakId.isEmpty()) {
            it = records.erase(it);
        } else {
            ++it;
        }
    }

    for (auto it = records.begin(); it != records.end(); ++it) {
        Record &r = it.value();
        for (const QString &pkg : std::as_const(r.packages)) {
            if (!aliases.contains(pkg)) {
                aliases.insert(pkg, it.key());
            }
        }
        if (!r.flatpakId.isEmpty()) {
            aliases.insert(r.flatpakId.toLower(), it.key());
        }
        // There are no download counts in either catalogue. An app packaged
        // both by Wild OS and on Flathub is almost always a well known one,
        // so that stands in for popularity.
        if (r.apt && r.flat) {
            r.quality += 4;
        }
        r.hasApt = r.apt.has_value() || !r.packages.isEmpty();
        r.hasFlat = r.flat.has_value();
        if (r.apt) {
            r.aptName = r.apt->name();
            r.aptSummary = r.apt->summary();
            r.aptIcon = iconFor(*r.apt, false, QString(), flatIcons, r.curated);
        }
        if (r.flat) {
            r.flatName = r.flat->name();
            r.flatSummary = r.flat->summary();
            r.flatIcon = iconFor(*r.flat, true, dirOf.value(r.flatRemotes.value(0)), flatIcons, r.curated);
        }
        if (r.aptIcon.isEmpty() && r.flatIcon.isEmpty() && r.curated && !r.curated->icon.isEmpty()) {
            r.aptIcon = themeIcon(r.curated->icon);
        }
        indexForSearch(r);
        for (const QString &remote : std::as_const(r.flatRemotes)) {
            ++out.remoteCounts[remote];
            if (r.flatRemotes.size() == 1 && !r.hasApt) {
                ++out.remoteOnly[remote];
            }
        }
        if (r.hasApt) {
            ++out.aptCount;
        }
    }

    QStringList sorted = records.keys();
    QHash<QString, QString> names;
    names.reserve(records.size());
    for (auto it = records.cbegin(); it != records.cend(); ++it) {
        names.insert(it.key(), displayName(it.value()));
    }
    QCollator collator(RegionLocale::collation());
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(sorted.begin(), sorted.end(), [&records, &names, &collator](const QString &a, const QString &b) {
        const int qa = records[a].quality;
        const int qb = records[b].quality;
        if (qa != qb) {
            return qa > qb;
        }
        // The key settles ties, so the same catalogue always sorts the same
        // way and a rebuild that changes nothing leaves the lists alone.
        const int byName = collator.compare(names[a], names[b]);
        return byName != 0 ? byName < 0 : a < b;
    });
    out.sorted = std::move(sorted);
    out.categories = categoriesFor(records, out.sorted);
    return out;
}

// The language app names and descriptions are read in: the display language
// chosen in Settings (LANGUAGE), which QLocale::system().name() does not
// follow, as it is the regional format's.
QString catalogLanguage()
{
    const QStringList languages = QLocale::system().uiLanguages();
    return languages.isEmpty() ? QLocale::system().name() : QString(languages.first()).replace(QLatin1Char('-'), QLatin1Char('_'));
}

// Every file the Wild OS catalogue is read from, by path, size and time.
QString osInputs()
{
    QCryptographicHash hash(QCryptographicHash::Sha1);
    static const QStringList roots = {
        QStringLiteral("/usr/share/swcatalog"), QStringLiteral("/var/lib/swcatalog"), QStringLiteral("/var/cache/swcatalog"),
        QStringLiteral("/usr/share/app-info"),  QStringLiteral("/var/lib/app-info"),  QStringLiteral("/var/cache/app-info"),
        QStringLiteral("/usr/share/metainfo"),  QStringLiteral("/usr/share/appdata"),
    };
    QStringList entries;
    for (const QString &root : roots) {
        QDirIterator it(root, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (it.hasNext()) {
            it.next();
            const QFileInfo info = it.fileInfo();
            entries << QStringLiteral("%1 %2 %3").arg(info.filePath()).arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
        }
    }
    entries.sort();
    hash.addData(entries.join(QLatin1Char('\n')).toUtf8());
    hash.addData(catalogLanguage().toUtf8());
    return QString::fromLatin1(hash.result().toHex());
}

QString flatInputs(const QString &remote, const QString &dir)
{
    if (dir.isEmpty()) {
        return {};
    }
    QFileInfo info(dir + QStringLiteral("/appstream.xml.gz"));
    if (!info.exists()) {
        info.setFile(dir + QStringLiteral("/appstream.xml"));
    }
    return QStringLiteral("%1 %2 %3 %4 %5")
        .arg(remote, info.canonicalFilePath())
        .arg(info.size())
        .arg(info.lastModified().toMSecsSinceEpoch())
        .arg(catalogLanguage());
}

QString snapshotPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/wildos-store/catalogue.bin");
}

// Keys of the apps only the update check knows about. No catalogue key has
// a colon.
QString looseKey(const QString &appId)
{
    return QStringLiteral("flatpak:") + appId;
}

template<typename Work, typename Then>
void runAsync(QObject *context, Work work, Then then)
{
    QThreadPool::globalInstance()->start([context = QPointer<QObject>(context), work, then]() mutable {
        auto result = work();
        if (!context) {
            return;
        }
        QMetaObject::invokeMethod(
            context.data(),
            [context, then, result = std::move(result)]() mutable {
                if (context) {
                    then(std::move(result));
                }
            },
            Qt::QueuedConnection);
    });
}

// Pools are QObjects that live on the window's thread; the last reference
// may go on a pool thread, so they are always deleted from their own.
std::shared_ptr<AppStream::Pool> sharedPool(AppStream::Pool *pool)
{
    return std::shared_ptr<AppStream::Pool>(pool, [](AppStream::Pool *p) {
        p->deleteLater();
    });
}
}

Catalog::Catalog(QObject *parent)
    : QObject(parent)
    , m_packagekit(new PackageKitBackend(this))
    , m_flatpak(new FlatpakBackend(this))
    , m_steam(new SteamInstaller(this))
    , m_sizes(new PackageSizes(this))
{
    s_instance = this;
    loadCurated();
    connect(m_sizes, &PackageSizes::changed, this, &Catalog::bumpState);
    connect(m_packagekit, &PackageKitBackend::installedChanged, this, [this] {
        m_sizes->refresh(wildosPackages());
    });

    // An app installed or removed changes which launchers exist.
    auto installsChanged = [this] {
        StoreApp::forgetServices();
        bumpState();
    };
    connect(m_packagekit, &PackageKitBackend::installedChanged, this, installsChanged);
    connect(m_packagekit, &PackageKitBackend::updatesChanged, this, &Catalog::bumpState);
    connect(m_packagekit, &PackageKitBackend::catalogueRefreshed, this, &Catalog::loadOsPool);
    connect(m_packagekit, &PackageKitBackend::catalogueRefreshed, this, &Catalog::checkWaitingApps);
    connect(m_packagekit, &PackageKitBackend::refreshFinished, this, &Catalog::checkPartDone);
    connect(m_packagekit, &PackageKitBackend::progress, this, &Catalog::onProgress);
    connect(m_packagekit, &PackageKitBackend::finished, this, &Catalog::onFinished);
    connect(m_steam, &SteamInstaller::progress, this, &Catalog::onProgress);
    connect(m_steam, &SteamInstaller::finished, this, [this](int id, bool ok, const QString &error) {
        // The password prompt closed without one: back to Get, no error.
        if (!ok && error.isEmpty()) {
            m_cancelled.insert(id);
        }
        // What it installed, and the repository it added, are PackageKit's
        // to report from now on.
        m_packagekit->listInstalled();
        onFinished(id, ok, error);
    });
    connect(m_packagekit, &PackageKitBackend::detailsReady, this, [this](const QString &key, qint64 download, qint64, const QString &version) {
        AppState &s = m_states[key];
        s.downloadSize = download;
        s.candidateVersion = version;
        stateChangedFor(key);
    });

    connect(m_flatpak, &FlatpakBackend::appstreamChanged, this, &Catalog::loadFlatpakPool);
    connect(m_flatpak, &FlatpakBackend::installedChanged, this, [this, installsChanged] {
        refreshLooseUpdates();
        installsChanged();
    });
    // Titles of the sources an app's page names.
    connect(m_flatpak, &FlatpakBackend::sourcesChanged, this, &Catalog::bumpState);
    connect(m_flatpak, &FlatpakBackend::updatesChanged, this, [this] {
        refreshLooseUpdates();
        bumpState();
    });
    connect(m_flatpak, &FlatpakBackend::unavailable, this, [this] {
        // No Flathub catalogue is coming, so stop waiting for one.
        if (!m_flatLoaded) {
            m_flatLoaded = true;
            rebuild();
        }
    });
    connect(m_flatpak, &FlatpakBackend::refreshFinished, this, &Catalog::checkPartDone);
    connect(m_flatpak, &FlatpakBackend::progress, this, &Catalog::onProgress);
    connect(m_flatpak, &FlatpakBackend::finished, this, &Catalog::onFinished);
    connect(m_flatpak, &FlatpakBackend::planReady, this, &Catalog::onPlan);
    connect(m_flatpak, &FlatpakBackend::sourceFinished, this, &Catalog::onSourceFinished);
    connect(m_flatpak, &FlatpakBackend::metadataReady, this, [this](const QString &appId, const QString &remote, const QString &metadata) {
        for (auto it = m_detailsAsked.begin(); it != m_detailsAsked.end(); ++it) {
            if (it.key().endsWith(QLatin1Char('/') + appId)) {
                qCInfo(lcStore) << "timing: app page details for" << appId << "arrived" << storeClock() - it.value() << "ms after the page asked";
                m_detailsAsked.erase(it);
                break;
            }
        }
        for (auto it = m_records.cbegin(); it != m_records.cend(); ++it) {
            // Details from a source the page has since moved away from are
            // no longer this app's.
            if (it->flatpakId == appId && (remote.isEmpty() || remote == flatRemote(it.key()))) {
                AppState &s = m_states[it.key()];
                if (metadata.isEmpty()) {
                    s.metadataFailed = s.flatpakMetadata.isEmpty();
                } else {
                    s.flatpakMetadata = metadata;
                    s.metadataFailed = false;
                }
                stateChangedFor(it.key());
            }
        }
    });

    // Names and icons of installed apps come from KDE's service cache;
    // StoreApp keeps what it read until the cache or the installs change.
    // Queued: a lookup made while a binding reads an app's name can find the
    // cache out of date and announce it there and then, which would make
    // that binding read itself again.
    connect(KSycoca::self(), &KSycoca::databaseChanged, this, [this] {
        StoreApp::forgetServices();
        bumpState();
    }, Qt::QueuedConnection);

    m_recentClearedAt = QSettings().value(recentClearedKey, 0).toLongLong();

    auto enabled = new QProcess(this);
    connect(enabled, &QProcess::finished, this, [this, enabled](int code) {
        enabled->deleteLater();
        m_autoUpdate = code == 0;
        Q_EMIT autoUpdateChanged();
    });
    enabled->start(QStringLiteral("systemctl"), {QStringLiteral("--user"), QStringLiteral("--quiet"), QStringLiteral("is-enabled"), QStringLiteral("wildos-store-update.timer")});

    const qint64 began = storeClock();
    if (loadSnapshot()) {
        qCInfo(lcStore) << "timing: snapshot read in" << storeClock() - began << "ms," << m_records.size() << "apps";
        // The snapshot fills the window, so reading the catalogues and asking
        // the package systems can wait until it is on screen instead of
        // competing with it for the processor. The timer covers a window
        // that never draws.
        QTimer::singleShot(1500, this, &Catalog::startBackgroundWork);
        return;
    }
    startBackgroundWork();
}

void Catalog::startBackgroundWork()
{
    if (m_started) {
        return;
    }
    m_started = true;
    qCInfo(lcStore) << "timing: catalogues and package systems started at" << storeClock() << "ms";
    loadOsPool();
    if (!cataloguesOnly) {
        m_packagekit->start();
    }
    m_flatpak->start();
}

bool Catalog::isComplete() const
{
    return m_osLoaded && (m_flatLoaded || m_flatpak->appstreamDirs().isEmpty());
}

QStringList Catalog::showcaseApps() const
{
    QStringList out;
    const auto add = [&out](const QStringList &keys) {
        for (const QString &key : keys) {
            if (!key.isEmpty() && !out.contains(key)) {
                out << key;
            }
        }
    };
    add(homeSwaps());
    add(homeInstalled());
    add(essentials());
    QStringList lists = m_featured.keys();
    lists.sort();
    for (const QString &list : std::as_const(lists)) {
        add(featured(list));
    }
    add(wildosApps());
    for (const Curated &c : m_curated) {
        add({keyFor(c.key)});
    }
    return out;
}

Catalog::~Catalog()
{
    s_instance = nullptr;
}

Catalog *Catalog::instance()
{
    return s_instance;
}

Catalog *Catalog::create(QQmlEngine *, QJSEngine *)
{
    if (!s_instance) {
        new Catalog;
    }
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}


// Whether apt has this package from any repository this PC uses, installed
// or not. Only asked for the few curated apps that need it.
static bool aptKnows(const QString &package)
{
    QProcess apt;
    apt.start(QStringLiteral("apt-cache"), {QStringLiteral("show"), QStringLiteral("--no-all-versions"), package});
    if (!apt.waitForFinished(5000)) {
        apt.kill();
        return false;
    }
    return apt.exitCode() == 0 && apt.readAllStandardOutput().contains("Package: ");
}

// The .flatpakrepo of a curated app's own source, inside the binary so it
// can't be changed on the PC.
static QByteArray ownSourceFile(const QString &name)
{
    QFile file(QStringLiteral(":/qt/qml/WildOS/Store/data/sources/%1.flatpakrepo").arg(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void Catalog::loadCurated()
{
    // The installed copy wins so the list can be tuned without a rebuild;
    // the one inside the binary keeps the Store whole if it goes missing.
    QFile file(QStringLiteral(WILDOS_STORE_DATADIR "/curated.json"));
    if (!file.exists()) {
        file.setFileName(QStringLiteral(":/qt/qml/WildOS/Store/data/curated.json"));
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    for (const QJsonValue &v : root.value(QStringLiteral("apps")).toArray()) {
        const QJsonObject o = v.toObject();
        Curated c;
        c.key = o.value(QStringLiteral("key")).toString();
        c.ids = strings(o.value(QStringLiteral("ids")));
        c.packages = strings(o.value(QStringLiteral("packages")));
        c.flatpak = o.value(QStringLiteral("flatpak")).toString();
        c.prefer = o.value(QStringLiteral("prefer")).toString();
        c.name = o.value(QStringLiteral("name")).toString();
        c.summary = o.value(QStringLiteral("summary")).toString();
        c.tagline = o.value(QStringLiteral("tagline")).toString();
        c.insteadOf = o.value(QStringLiteral("insteadOf")).toString();
        c.aliases = strings(o.value(QStringLiteral("aliases")));
        c.cardNote = o.value(QStringLiteral("cardNote")).toString();
        c.advice = o.value(QStringLiteral("advice")).toString();
        c.adviceLink = o.value(QStringLiteral("adviceLink")).toString();
        c.adviceLinkText = o.value(QStringLiteral("adviceLinkText")).toString();
        c.chip = o.value(QStringLiteral("chip")).toString();
        c.optional = o.value(QStringLiteral("optional")).toBool();
        c.vendorOnly = o.value(QStringLiteral("vendorOnly")).toBool();
        c.installer = o.value(QStringLiteral("installer")).toString();
        c.source = o.value(QStringLiteral("source")).toString();
        c.sourceTitle = o.value(QStringLiteral("sourceTitle")).toString();
        c.unsandboxed = o.value(QStringLiteral("unsandboxed")).toBool();
        if (!c.source.isEmpty()) {
            c.sourceUrl = Sources::parse(ownSourceFile(c.source), c.source, {}, {}).url;
        }
        c.swapTitle = o.value(QStringLiteral("swapTitle")).toString();
        c.swapText = o.value(QStringLiteral("swapText")).toString();
        c.description = o.value(QStringLiteral("description")).toString();
        c.icon = o.value(QStringLiteral("icon")).toString();
        c.desktop = o.value(QStringLiteral("desktop")).toString();
        c.category = o.value(QStringLiteral("category")).toString();
        for (const QJsonValue &shot : o.value(QStringLiteral("screenshots")).toArray()) {
            const QJsonObject s = shot.toObject();
            c.screenshots.append({
                s.value(QStringLiteral("url")).toString(),
                s.value(QStringLiteral("caption")).toString(),
                s.value(QStringLiteral("width")).toInt(),
                s.value(QStringLiteral("height")).toInt(),
            });
        }
        // An app from the apps repository (Ganger) is listed only where
        // apt knows its package: a PC whose wildos-base predates that
        // repository has nothing to install it from. Where the repository
        // is there but not read yet, the app waits for the Store's refresh.
        if (o.value(QStringLiteral("onlyIfAvailable")).toBool()) {
            if (c.packages.isEmpty()) {
                continue;
            }
            if (!aptKnows(c.packages.constFirst())) {
                m_curatedWaiting.append(c);
                continue;
            }
        }
        m_curated.append(c);
    }
    m_homeSwaps = strings(root.value(QStringLiteral("homeSwaps")));
    m_homeInstalled = strings(root.value(QStringLiteral("homeInstalled")));
    m_essentials = strings(root.value(QStringLiteral("essentials")));
    m_wildos = strings(root.value(QStringLiteral("wildos")));
    const QJsonObject featured = root.value(QStringLiteral("featured")).toObject();
    for (auto it = featured.begin(); it != featured.end(); ++it) {
        m_featured.insert(it.key(), strings(it.value()));
    }
    for (const QString &id : strings(root.value(QStringLiteral("hidden")))) {
        m_hidden.insert(normalise(id));
    }
}

void Catalog::checkWaitingApps()
{
    if (m_curatedWaiting.isEmpty() || m_checkingWaiting) {
        return;
    }
    m_checkingWaiting = true;
    QStringList packages;
    for (const Curated &c : std::as_const(m_curatedWaiting)) {
        packages << c.packages.constFirst();
    }
    runAsync(this, [packages] {
        QStringList known;
        for (const QString &p : packages) {
            if (aptKnows(p)) {
                known << p;
            }
        }
        return known;
    }, [this](QStringList known) {
        m_checkingWaiting = false;
        if (known.isEmpty()) {
            return;
        }
        for (auto it = m_curatedWaiting.begin(); it != m_curatedWaiting.end();) {
            if (known.contains(it->packages.constFirst())) {
                m_curatedArrived.append(*it);
                it = m_curatedWaiting.erase(it);
            } else {
                ++it;
            }
        }
        qCInfo(lcStore) << "apps from a newly read repository:" << known;
        rebuild();
    });
}

void Catalog::loadOsPool()
{
    const qint64 began = storeClock();
    runAsync(this, osInputs, [this, began](QString inputs) {
        // PackageKit's refresh often finds nothing new; reading the same
        // files again would only rebuild the same catalogue.
        if (m_osLoaded && inputs == m_osInputs) {
            qCInfo(lcStore) << "timing: Wild OS catalogue unchanged, not read again (checked in" << storeClock() - began << "ms)";
            return;
        }
        auto pool = new AppStream::Pool;
        pool->setLocale(catalogLanguage());
        // Flathub is read separately so each app knows where it came from.
        pool->setFlags(AppStream::Pool::Flags(AppStream::Pool::FlagLoadOsCatalog | AppStream::Pool::FlagLoadOsMetainfo));
        connect(pool, &AppStream::Pool::loadFinished, this, [this, pool, began, inputs](bool) {
            qCInfo(lcStore) << "timing: Wild OS catalogue loaded at" << storeClock() << "ms, took" << storeClock() - began << "ms" << pool->lastError();
            m_osPool = sharedPool(pool);
            m_osInputs = inputs;
            m_osLoaded = true;
            rebuild();
        });
        pool->loadAsync();
    });
}

void Catalog::loadFlatpakPool()
{
    const RemoteDirs dirs = m_flatpak->appstreamDirs();
    const int generation = ++m_flatGeneration;
    const qint64 began = storeClock();
    runAsync(this, [dirs] {
        QStringList inputs;
        for (const auto &[remote, dir] : dirs) {
            inputs << flatInputs(remote, dir);
        }
        return inputs;
    }, [this, dirs, generation, began](QStringList inputs) {
        if (generation != m_flatGeneration) {
            return;
        }
        // A source whose catalogue is as it was keeps its pool; only new or
        // changed ones are read.
        auto next = std::make_shared<QList<FlatPool>>();
        QList<int> toRead;
        for (qsizetype i = 0; i < dirs.size(); ++i) {
            FlatPool f{dirs.at(i).first, dirs.at(i).second, inputs.value(i), {}};
            for (const FlatPool &old : std::as_const(m_flatPools)) {
                if (old.remote == f.remote && old.inputs == f.inputs) {
                    f.pool = old.pool;
                }
            }
            if (!f.pool) {
                toRead << int(i);
            }
            next->append(f);
        }
        const QString joined = inputs.join(QLatin1Char('\n'));
        const auto finish = [this, next, joined, began] {
            qCInfo(lcStore) << "timing: Flatpak catalogues loaded at" << storeClock() << "ms, took" << storeClock() - began << "ms," << next->size()
                            << "sources";
            m_flatPools = *next;
            m_flatInputs = joined;
            m_flatLoaded = true;
            rebuild();
        };
        if (toRead.isEmpty()) {
            if (m_flatLoaded && joined == m_flatInputs) {
                qCInfo(lcStore) << "timing: Flatpak catalogues unchanged, not read again";
                return;
            }
            finish();
            return;
        }
        auto left = std::make_shared<int>(int(toRead.size()));
        for (int i : std::as_const(toRead)) {
            auto pool = new AppStream::Pool;
            pool->setLocale(catalogLanguage());
            pool->setFlags(AppStream::Pool::FlagNone);
            pool->setLoadStdDataLocations(false);
            pool->addExtraDataLocation(next->at(i).dir, AppStream::Metadata::FormatStyleCatalog);
            // Kept apart from next until it has loaded: the connection holds
            // next, and next holding the pool would keep both for ever.
            connect(pool, &AppStream::Pool::loadFinished, this, [this, pool, i, next, left, generation, finish](bool ok) {
                pool->disconnect(this);
                (*next)[i].pool = sharedPool(pool);
                if (!ok) {
                    qCWarning(lcStore) << "a Flatpak catalogue didn't load:" << pool->lastError();
                }
                if (--*left == 0 && generation == m_flatGeneration) {
                    finish();
                }
            });
            pool->loadAsync();
        }
    });
}

void Catalog::rebuild()
{
    if (!m_osLoaded) {
        return;
    }
    // With a snapshot on screen, a catalogue without Flathub would take most
    // apps away until Flathub's arrived, so wait for both.
    if (m_fromSnapshot && !m_flatLoaded && !m_flatInputs.isEmpty()) {
        return;
    }
    if (m_building) {
        m_rebuildAgain = true;
        return;
    }
    // A build reads m_curated on another thread, so arrivals join only
    // between builds.
    m_curated.append(m_curatedArrived);
    m_curatedArrived.clear();
    m_building = true;
    BuildInput input{m_osPool, m_flatPools, &m_curated, m_hidden};
    const qint64 began = storeClock();
    runAsync(this, [input] { return buildCatalog(input); }, [this, began](CatalogData data) {
        m_building = false;
        adopt(std::move(data), storeClock() - began);
        if (m_rebuildAgain) {
            m_rebuildAgain = false;
            rebuild();
        }
    });
}

void Catalog::adopt(CatalogData data, qint64 built)
{
    QElapsedTimer took;
    took.start();
    // Lists only need drawing again when the apps in them changed, not when
    // the same apps were read again or gained their full details.
    bool listsChanged = data.sorted != m_sorted || data.aliases != m_aliases;
    if (!listsChanged) {
        for (auto it = data.records.cbegin(); it != data.records.cend() && !listsChanged; ++it) {
            const Record *old = record(it.key());
            listsChanged = !old || old->aptName != it->aptName || old->flatName != it->flatName || old->aptIcon != it->aptIcon
                || old->flatIcon != it->flatIcon || old->aptSummary != it->aptSummary || old->flatSummary != it->flatSummary
                || old->hasFlat != it->hasFlat || old->hasApt != it->hasApt;
        }
    }
    m_records = std::move(data.records);
    m_aliases = std::move(data.aliases);
    m_sorted = std::move(data.sorted);
    m_categories = std::move(data.categories);
    m_remoteCounts = std::move(data.remoteCounts);
    m_remoteOnly = std::move(data.remoteOnly);
    m_aptCount = data.aptCount;
    m_fromSnapshot = false;
    refreshLooseUpdates();

    for (auto it = m_apps.begin(); it != m_apps.end();) {
        if (it.value()) {
            Q_EMIT it.value()->dataChanged();
            Q_EMIT it.value()->stateChanged();
            ++it;
        } else {
            it = m_apps.erase(it);
        }
    }
    if (!m_ready) {
        m_ready = true;
        Q_EMIT readyChanged();
    }
    if (listsChanged) {
        bumpCatalog();
    }
    qCInfo(lcStore) << "timing: rebuild took" << built << "ms on a worker and" << took.elapsed() << "ms on the UI thread, at" << storeClock()
                    << "ms," << m_records.size() << "apps," << (listsChanged ? "lists changed" : "lists unchanged");
    if (m_osLoaded && (m_flatLoaded || m_flatpak->appstreamDirs().isEmpty())) {
        saveSnapshot();
    }
}

bool Catalog::loadSnapshot()
{
    QFile file(snapshotPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray bytes = file.readAll();
    QDataStream in(bytes);
    in.setVersion(QDataStream::Qt_6_8);
    quint32 magic = 0;
    qint32 version = 0;
    QString locale;
    in >> magic >> version >> locale;
    if (magic != snapshotMagic || version != snapshotVersion || locale != catalogLanguage()) {
        return false;
    }
    QHash<QString, const Curated *> curated;
    for (const Curated &c : std::as_const(m_curated)) {
        curated.insert(c.key, &c);
    }
    QString osIn, flatIn;
    QStringList sorted;
    QHash<QString, QString> aliases;
    QStringList flatInstalled, aptInstalled;
    qint32 count = 0;
    in >> osIn >> flatIn >> sorted >> aliases >> flatInstalled >> aptInstalled >> count;
    QHash<QString, Record> records;
    records.reserve(count);
    for (qint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        Record r;
        QString curatedKey;
        in >> r.key >> curatedKey >> r.packages >> r.flatpakId >> r.flatpakRef >> r.flatRemotes >> r.flatRefs >> r.categories >> r.quality >> r.hasApt >> r.hasFlat >> r.aptName
            >> r.flatName >> r.aptSummary >> r.flatSummary >> r.aptIcon >> r.flatIcon >> r.searchName >> r.searchText;
        r.curated = curated.value(curatedKey);
        records.insert(r.key, r);
    }
    if (in.status() != QDataStream::Ok) {
        return false;
    }
    m_records = std::move(records);
    m_aliases = std::move(aliases);
    m_sorted = std::move(sorted);
    m_categories = categoriesFor(m_records, m_sorted);
    // Kept so the first rebuild knows whether Flathub's catalogue is coming.
    m_flatInputs = flatIn;
    Q_UNUSED(osIn)
    m_flatpak->seedInstalled(QSet<QString>(flatInstalled.begin(), flatInstalled.end()));
    m_packagekit->seedInstalled(QSet<QString>(aptInstalled.begin(), aptInstalled.end()));
    m_fromSnapshot = true;
    m_ready = true;
    return true;
}

void Catalog::saveSnapshot()
{
    struct Saved {
        QHash<QString, Record> records;
        QHash<QString, QString> aliases;
        QStringList sorted;
        QString osInputs, flatInputs;
        QStringList flatInstalled, aptInstalled;
    };
    const QSet<QString> flat = m_flatpak->installed();
    const QSet<QString> apt = m_packagekit->installed();
    Saved saved{m_records, m_aliases, m_sorted, m_osInputs, m_flatInputs, QStringList(flat.begin(), flat.end()), QStringList(apt.begin(), apt.end())};
    QThreadPool::globalInstance()->start([saved = std::move(saved)] {
        const qint64 began = storeClock();
        QByteArray bytes;
        QDataStream out(&bytes, QIODevice::WriteOnly);
        out.setVersion(QDataStream::Qt_6_8);
        out << snapshotMagic << snapshotVersion << catalogLanguage();
        out << saved.osInputs << saved.flatInputs << saved.sorted << saved.aliases << saved.flatInstalled << saved.aptInstalled
            << qint32(saved.records.size());
        for (const Record &r : saved.records) {
            out << r.key << (r.curated ? r.curated->key : QString()) << r.packages << r.flatpakId << r.flatpakRef << r.flatRemotes << r.flatRefs
                << r.categories << r.quality << r.hasApt
                << r.hasFlat << r.aptName << r.flatName << r.aptSummary << r.flatSummary << r.aptIcon << r.flatIcon << r.searchName << r.searchText;
        }
        const QString path = snapshotPath();
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit()) {
            qCInfo(lcStore) << "timing: snapshot saved," << bytes.size() << "bytes in" << storeClock() - began << "ms";
        }
    });
}

void Catalog::bumpCatalog()
{
    ++m_catalogRevision;
    Q_EMIT catalogRevisionChanged();
    Q_EMIT revisionChanged();
}

void Catalog::bumpState()
{
    for (auto it = m_apps.cbegin(); it != m_apps.cend(); ++it) {
        if (it.value()) {
            Q_EMIT it.value()->stateChanged();
        }
    }
    ++m_stateRevision;
    Q_EMIT stateRevisionChanged();
    Q_EMIT revisionChanged();
}

void Catalog::stateChangedFor(const QString &key)
{
    if (auto a = m_apps.value(key)) {
        Q_EMIT a->stateChanged();
    }
    Q_EMIT appStateChanged(key);
}

const Record *Catalog::record(const QString &key) const
{
    auto it = m_records.constFind(key);
    if (it != m_records.cend()) {
        return &it.value();
    }
    auto loose = m_loose.constFind(key);
    return loose == m_loose.cend() ? nullptr : &loose.value();
}

std::optional<FlatpakUpdate> Catalog::pendingUpdate(const QString &appId, bool system) const
{
    for (const FlatpakUpdate &u : m_flatpak->pendingUpdates()) {
        if (u.id == appId && u.system == system) {
            return u;
        }
    }
    return std::nullopt;
}

void Catalog::refreshLooseUpdates()
{
    QSet<QString> listed;
    for (const QString &key : std::as_const(m_sorted)) {
        const Record *r = record(key);
        if (r && !r->flatpakId.isEmpty()) {
            listed.insert(r->flatpakId);
        }
    }
    QHash<QString, Record> loose;
    // The person's own copy comes first in the list, so it names the app
    // when both installations have one.
    for (const FlatpakUpdate &u : m_flatpak->pendingUpdates()) {
        const QString key = looseKey(u.id);
        if (listed.contains(u.id) || loose.contains(key)) {
            continue;
        }
        Record r;
        r.key = key;
        r.flatpakId = u.id;
        r.flatpakRef = u.ref;
        r.flatRemotes = {u.origin};
        r.flatRefs = {u.ref};
        r.hasFlat = true;
        r.flatName = u.name.isEmpty() ? u.id : u.name;
        r.flatIcon = u.icon.isEmpty() ? QString() : QUrl::fromLocalFile(u.icon).toString();
        r.searchName = r.flatName.toLower();
        loose.insert(key, r);
    }
    // Installed apps no catalogue lists, updated in the last month, so
    // Updated recently has them by name after the Store is opened again.
    const qint64 since = QDateTime::currentDateTime().addDays(-30).toMSecsSinceEpoch();
    for (const FlatpakDeployed &d : m_flatpak->deployedApps()) {
        const QString key = looseKey(d.id);
        if (listed.contains(d.id) || loose.contains(key) || d.deployed < since) {
            continue;
        }
        Record r;
        r.key = key;
        r.flatpakId = d.id;
        r.flatpakRef = d.ref;
        r.flatRemotes = {d.origin};
        r.flatRefs = {d.ref};
        r.hasFlat = true;
        r.flatName = d.name.isEmpty() ? d.id : d.name;
        r.flatIcon = d.icon.isEmpty() ? QString() : QUrl::fromLocalFile(d.icon).toString();
        r.searchName = r.flatName.toLower();
        loose.insert(key, r);
    }
    // One that has just updated stays known, so its page and the line
    // under its button still have a name until the Store closes.
    for (auto it = m_loose.cbegin(); it != m_loose.cend(); ++it) {
        if (!loose.contains(it.key()) && !listed.contains(it->flatpakId)) {
            loose.insert(it.key(), it.value());
        }
    }
    m_loose = std::move(loose);
}

QString Catalog::keyFor(const QString &id) const
{
    const QString key = normalise(id);
    if (m_records.contains(key)) {
        return key;
    }
    return m_aliases.value(key);
}

StoreApp *Catalog::app(const QString &key)
{
    if (key.isEmpty()) {
        return nullptr;
    }
    if (auto existing = m_apps.value(key)) {
        return existing;
    }
    const QString found = keyFor(key);
    const QString k = found.isEmpty() ? key : found;
    if (auto existing = m_apps.value(k)) {
        return existing;
    }
    auto a = new StoreApp(this, k);
    QJSEngine::setObjectOwnership(a, QJSEngine::CppOwnership);
    m_apps.insert(k, a);
    return a;
}

QString Catalog::resolve(const QString &query) const
{
    QString q = query.trimmed();
    // appstream://org.kde.krita, appstream:org.kde.krita and the
    // apt-style appstream:krita all name the same app.
    if (q.startsWith(QLatin1String("appstream:"), Qt::CaseInsensitive)) {
        q = q.mid(10);
        while (q.startsWith(QLatin1Char('/'))) {
            q.remove(0, 1);
        }
        q = q.section(QLatin1Char('?'), 0, 0);
    }
    if (q.startsWith(QLatin1String("app/"))) {
        q = q.section(QLatin1Char('/'), 1, 1);
    }
    return keyFor(q);
}

QString Catalog::source(const QString &key) const
{
    const Record *r = record(key);
    if (!r) {
        return {};
    }
    const QString installedFrom = installedSource(key);
    if (!installedFrom.isEmpty()) {
        return installedFrom;
    }
    // Neither Flathub's version nor Debian's package of it: the helper's.
    if (r->curated && !r->curated->installer.isEmpty()) {
        return QStringLiteral("apt");
    }
    const QString chosen = m_states.value(key).chosenSource;
    const bool hasApt = r->hasApt;
    const bool hasFlat = r->hasFlat || (!r->flatpakId.isEmpty() && flathubAvailable());
    if (chosen == QLatin1String("apt") && hasApt) {
        return chosen;
    }
    if (chosen == QLatin1String("flatpak") && hasFlat) {
        return chosen;
    }
    if (r->curated && r->curated->prefer == QLatin1String("apt") && hasApt) {
        return QStringLiteral("apt");
    }
    // Flathub apps run in a sandbox and are usually newer, so they win when
    // an app is in both catalogues.
    if (hasFlat && r->hasFlat) {
        return QStringLiteral("flatpak");
    }
    if (hasApt) {
        return QStringLiteral("apt");
    }
    return hasFlat ? QStringLiteral("flatpak") : QString();
}

QString Catalog::flatRemote(const QString &key) const
{
    const Record *r = record(key);
    if (!r) {
        return {};
    }
    if (!r->flatpakId.isEmpty() && m_flatpak->installed().contains(r->flatpakId)) {
        const QString origin = m_flatpak->origins().value(r->flatpakId);
        if (!origin.isEmpty()) {
            return origin;
        }
    }
    // Only installed for everyone, which may be from a source of its own.
    if (!r->flatpakId.isEmpty()) {
        if (const auto system = pendingUpdate(r->flatpakId, true)) {
            return system->origin;
        }
    }
    const QString chosen = m_states.value(key).chosenRemote;
    if (!chosen.isEmpty() && r->flatRemotes.contains(chosen)) {
        return chosen;
    }
    if (r->flatRemotes.isEmpty() && r->curated && !r->curated->source.isEmpty()) {
        return ownSource(*r->curated);
    }
    return r->flatRemotes.value(0, QString::fromLatin1(flathubRemote));
}

QString Catalog::flatRef(const QString &key) const
{
    const Record *r = record(key);
    if (!r) {
        return {};
    }
    if (!r->flatpakId.isEmpty() && m_flatpak->installed().contains(r->flatpakId)) {
        const QString installed = m_flatpak->installedRefs().value(r->flatpakId);
        if (!installed.isEmpty()) {
            return installed;
        }
    }
    const qsizetype at = r->flatRemotes.indexOf(flatRemote(key));
    return at >= 0 ? r->flatRefs.value(at, r->flatpakRef) : r->flatpakRef;
}

QString Catalog::sourceTitle(const QString &remote) const
{
    for (const FlatpakSource &s : m_flatpak->sources()) {
        if (s.name == remote) {
            return s.title;
        }
    }
    // A source of the installation everyone shares, which only the update
    // check reads.
    for (const FlatpakUpdate &u : m_flatpak->pendingUpdates()) {
        if (u.origin == remote) {
            return u.originTitle;
        }
    }
    for (const Curated &c : std::as_const(m_curated)) {
        if (c.source == remote && !c.sourceTitle.isEmpty()) {
            return c.sourceTitle;
        }
    }
    return remote == QLatin1String(flathubRemote) ? QStringLiteral("Flathub") : remote;
}

QString Catalog::installedSource(const QString &key) const
{
    const Record *r = record(key);
    if (!r) {
        return {};
    }
    if (!r->flatpakId.isEmpty() && (m_flatpak->installed().contains(r->flatpakId) || systemFlatpaks().contains(r->flatpakId))) {
        return QStringLiteral("flatpak");
    }
    if (!r->packages.isEmpty() && m_packagekit->installed().contains(aptPackage(*r))) {
        return QStringLiteral("apt");
    }
    return {};
}

QStringList Catalog::installedCopies(const QString &key) const
{
    QStringList out;
    const Record *r = record(key);
    if (!r) {
        return out;
    }
    if (!r->flatpakId.isEmpty() && m_flatpak->installed().contains(r->flatpakId)) {
        out << QStringLiteral("flatpak");
    }
    if (!r->flatpakId.isEmpty() && systemFlatpaks().contains(r->flatpakId)) {
        out << QStringLiteral("system");
    }
    if (!r->packages.isEmpty() && m_packagekit->installed().contains(aptPackage(*r))) {
        out << QStringLiteral("apt");
    }
    return out;
}

QSet<QString> Catalog::systemFlatpaks() const
{
    const qint64 now = storeClock();
    if (m_systemFlatpaksRead >= 0 && now - m_systemFlatpaksRead < 3000) {
        return m_systemFlatpaks;
    }
    m_systemFlatpaksRead = now;
    m_systemFlatpaks.clear();
    const QDir apps(QStringLiteral("/var/lib/flatpak/app"));
    const QStringList ids = apps.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &id : ids) {
        if (QFileInfo::exists(apps.filePath(id + QStringLiteral("/current/active")))) {
            m_systemFlatpaks.insert(id);
        }
    }
    return m_systemFlatpaks;
}

QString Catalog::aptPackage(const Record &r) const
{
    if (r.curated && !r.curated->installer.isEmpty()) {
        const QSet<QString> installed = m_packagekit->installed();
        for (const QString &p : r.packages) {
            if (installed.contains(p)) {
                return p;
            }
        }
    }
    return r.packages.value(0);
}

bool Catalog::usesInstaller(const QString &key) const
{
    const Record *r = record(key);
    return r && r->curated && !r->curated->installer.isEmpty() && installedSource(key) != QLatin1String("flatpak");
}

bool Catalog::runsInstaller(const QString &key) const
{
    return std::any_of(m_jobs.cbegin(), m_jobs.cend(), [&key](const Job &j) {
        return j.running && !j.installer.isEmpty() && j.keys.contains(key);
    });
}

QString Catalog::ownSource(const Curated &c, bool *here, bool *enabled) const
{
    const auto plain = [](QString url) {
        url = url.trimmed().toLower();
        while (url.endsWith(QLatin1Char('/'))) {
            url.chop(1);
        }
        return url;
    };
    for (const FlatpakSource &s : m_flatpak->sources()) {
        if (!s.system && !s.fromFile && !c.sourceUrl.isEmpty() && plain(s.url) == plain(c.sourceUrl)) {
            if (here) {
                *here = true;
            }
            if (enabled) {
                *enabled = s.enabled;
            }
            return s.name;
        }
    }
    return c.source;
}

bool Catalog::needsSource(const QString &key) const
{
    const Record *r = record(key);
    if (!r || !r->curated || r->curated->source.isEmpty() || !r->flatRemotes.isEmpty() || isInstalled(key)) {
        return false;
    }
    bool here = false;
    bool enabled = false;
    ownSource(*r->curated, &here, &enabled);
    return !here || !enabled;
}

void Catalog::onSourceFinished(const QString &op, const QString &name, bool ok, const QString &error)
{
    if (op != QLatin1String("add") && op != QLatin1String("enable")) {
        return;
    }
    // onFinished changes the list of jobs, so theirs are gathered first.
    QList<int> ended;
    FlatpakBatch batch;
    for (Job &j : m_jobs) {
        if (j.awaiting != name) {
            continue;
        }
        j.awaiting.clear();
        if (ok && !m_cancelled.contains(j.id)) {
            batch.append({j.id, j.remote, j.targets.value(0)});
        } else {
            ended << j.id;
        }
    }
    if (!batch.isEmpty()) {
        m_flatpak->install(batch);
    }
    for (int id : std::as_const(ended)) {
        onFinished(id, false, m_cancelled.contains(id) ? QString::fromLatin1(cancelledMarker) : error);
    }
}

bool Catalog::needsRestart(const QString &key) const
{
    return usesInstaller(key) && isInstalled(key) && SteamInstaller::restartPending();
}

bool Catalog::restartPending() const
{
    return SteamInstaller::restartPending();
}

void Catalog::restartComputer()
{
    SteamInstaller::restartComputer();
}

bool Catalog::isInstalled(const QString &key) const
{
    return !installedSource(key).isEmpty();
}

bool Catalog::hasUpdate(const QString &key) const
{
    const Record *r = record(key);
    if (!r) {
        return false;
    }
    const QString from = installedSource(key);
    if (from == QLatin1String("flatpak")) {
        return m_flatpak->updates().contains(r->flatpakId) || m_flatpak->systemUpdates().contains(r->flatpakId);
    }
    if (from == QLatin1String("apt")) {
        const QSet<QString> pending = m_packagekit->updates();
        return std::any_of(r->packages.cbegin(), r->packages.cend(), [&pending](const QString &p) {
            return pending.contains(p);
        });
    }
    return false;
}

QString Catalog::installedVersion(const QString &key) const
{
    const Record *r = record(key);
    const QString from = r ? installedSource(key) : QString();
    if (from == QLatin1String("apt")) {
        return m_packagekit->installedVersion(aptPackage(*r));
    }
    if (from == QLatin1String("flatpak")) {
        const auto d = deployedCopy(r->flatpakId);
        return d ? d->version : QString();
    }
    return {};
}

std::optional<FlatpakDeployed> Catalog::deployedCopy(const QString &appId) const
{
    // The person's own copy comes first, as it is the one that runs.
    const FlatpakDeployedList all = m_flatpak->deployedApps();
    for (const FlatpakDeployed &d : all) {
        if (d.id == appId) {
            return d;
        }
    }
    return std::nullopt;
}

qint64 Catalog::installedSize(const QString &key) const
{
    const Record *r = record(key);
    if (r && installedSource(key) == QLatin1String("flatpak")) {
        return m_flatpak->installedSizes().value(r->flatpakId, -1);
    }
    if (r && !r->packages.isEmpty() && installedSource(key) == QLatin1String("apt")) {
        return m_sizes->size(aptPackage(*r));
    }
    return -1;
}

qint64 Catalog::appSize(const QString &key) const
{
    const Record *r = record(key);
    return r && !r->packages.isEmpty() ? m_sizes->size(r->packages.constFirst()) : -1;
}

QStringList Catalog::wildosApps() const
{
    QStringList out;
    for (const QString &id : m_wildos) {
        const QString key = keyFor(id);
        if (!key.isEmpty() && !out.contains(key)) {
            out << key;
        }
    }
    return out;
}

QStringList Catalog::wildosPackages() const
{
    QStringList out;
    for (const Curated &c : m_curated) {
        if (m_wildos.contains(c.key) && !c.packages.isEmpty()) {
            out << c.packages.constFirst();
        }
    }
    return out;
}

bool Catalog::isOptional(const QString &key) const
{
    const Record *r = record(key);
    return r && r->curated && r->curated->optional;
}

void Catalog::reinstallWildOS()
{
    for (const QString &key : wildosApps()) {
        const Record *r = record(key);
        if (r && !isInstalled(key) && !isOptional(key)) {
            install(key);
        }
    }
}

int Catalog::updateCount() const
{
    return updates().size();
}

int Catalog::workingCount() const
{
    int count = 0;
    for (const Job &j : m_jobs) {
        count += j.keys.size();
    }
    return count;
}

int Catalog::updateAllProgress() const
{
    // One figure for every app "Update all" started, so its button can show
    // a single ring.
    int sum = 0;
    int count = 0;
    bool any = false;
    for (const Job &j : m_jobs) {
        if (!j.all) {
            continue;
        }
        any = true;
        for (const QString &key : j.keys) {
            sum += qMax(0, m_states.value(key).progress);
            ++count;
        }
    }
    if (!any) {
        return -1;
    }
    return count > 0 ? sum / count : 0;
}

bool Catalog::flathubAvailable() const
{
    return !m_flatpak->appstreamDirs().isEmpty() || !m_flatInputs.isEmpty();
}

QVariantList Catalog::appCategories() const
{
    QVariantList out;
    for (const CategoryDef &d : appCategoryDefs()) {
        out << QVariantMap{{QStringLiteral("id"), QString::fromLatin1(d.id)}, {QStringLiteral("label"), tr(d.label)}};
    }
    return out;
}

QVariantList Catalog::gameCategories() const
{
    QVariantList out;
    for (const CategoryDef &d : gameCategoryDefs()) {
        out << QVariantMap{{QStringLiteral("id"), QString::fromLatin1(d.id)}, {QStringLiteral("label"), tr(d.label)}};
    }
    return out;
}

QString Catalog::categoryLabel(const QString &id) const
{
    for (const CategoryDef &d : appCategoryDefs()) {
        if (id == QLatin1String(d.id)) {
            return tr(d.label);
        }
    }
    for (const CategoryDef &d : gameCategoryDefs()) {
        if (id == QLatin1String(d.id)) {
            return tr(d.label);
        }
    }
    if (id == QLatin1String("games")) {
        return tr("Games");
    }
    return tr("All apps");
}

QString Catalog::pickImage(const QVariantList &images, int width, int height) const
{
    QString best;
    int bestWidth = 0;
    QString largest;
    int largestWidth = -1;
    for (const QVariant &v : images) {
        const QVariantMap m = v.toMap();
        const int w = m.value(QStringLiteral("width")).toInt();
        const int h = m.value(QStringLiteral("height")).toInt();
        const QString url = m.value(QStringLiteral("url")).toString();
        // Sizes the catalogue leaves out (often the original) count as large.
        const int effective = w > 0 ? w : 100000;
        if (effective > largestWidth) {
            largest = url;
            largestWidth = effective;
        }
        const bool fits = w <= 0 || (w >= width && (h <= 0 || h >= height));
        if (fits && (best.isEmpty() || effective < bestWidth)) {
            best = url;
            bestWidth = effective;
        }
    }
    return best.isEmpty() ? largest : best;
}

QStringList Catalog::homeSwaps() const
{
    QStringList out;
    for (const QString &k : m_homeSwaps) {
        const QString key = keyFor(k);
        if (!key.isEmpty()) {
            out << key;
        }
    }
    return out;
}

QStringList Catalog::homeInstalled() const
{
    QStringList out;
    for (const QString &k : m_homeInstalled) {
        const QString key = keyFor(k);
        if (!key.isEmpty() && isInstalled(key) && !out.contains(key)) {
            out << key;
        }
        if (out.size() == 4) {
            return out;
        }
    }
    for (const QString &key : installedApps()) {
        if (!out.contains(key)) {
            out << key;
        }
        if (out.size() == 4) {
            break;
        }
    }
    return out;
}

QStringList Catalog::swaps() const
{
    QStringList out;
    for (const Curated &c : m_curated) {
        const QString key = keyFor(c.key);
        if (!c.insteadOf.isEmpty() && !key.isEmpty()) {
            out << key;
        }
    }
    return out;
}

QStringList Catalog::essentials() const
{
    QStringList out;
    for (const QString &k : m_essentials) {
        const QString key = keyFor(k);
        if (!key.isEmpty()) {
            out << key;
        }
    }
    return out;
}

QStringList Catalog::featured(const QString &list) const
{
    QStringList out;
    for (const QString &k : m_featured.value(list)) {
        const QString key = keyFor(k);
        if (!key.isEmpty() && !out.contains(key)) {
            out << key;
        }
    }
    return out;
}

QStringList Catalog::category(const QString &id, int limit) const
{
    bool known = false;
    for (const auto *defs : {&appCategoryDefs(), &gameCategoryDefs()}) {
        for (const CategoryDef &d : *defs) {
            known = known || id == QLatin1String(d.id);
        }
    }
    const QString list = known ? id : id.startsWith(QLatin1String("game")) ? allGames : allApps;
    const QStringList &all = m_categories[list];
    return limit > 0 ? all.mid(0, limit) : all;
}

QString curatedText(const QString &english)
{
    return english.isEmpty() ? english : QCoreApplication::translate("Curated", english.toUtf8().constData());
}

QStringList Catalog::swapMatches(const QString &text) const
{
    const QString q = text.trimmed().toLower();
    QStringList out;
    if (q.size() < 2) {
        return out;
    }
    for (const Curated &c : m_curated) {
        QStringList words = c.aliases;
        words << c.insteadOf << curatedText(c.insteadOf);
        const bool hit = std::any_of(words.cbegin(), words.cend(), [&q](const QString &w) {
            const QString lw = w.toLower();
            return !lw.isEmpty() && (lw.contains(q) || q.contains(lw));
        });
        const QString key = keyFor(c.key);
        if (hit && !key.isEmpty() && !c.insteadOf.isEmpty() && !out.contains(key)) {
            out << key;
        }
    }
    return out;
}

QStringList Catalog::search(const QString &text) const
{
    const QString q = text.trimmed().toLower();
    if (q.isEmpty()) {
        return {};
    }
    QElapsedTimer took;
    took.start();
    // Matched against text gathered when the catalogue was built, rather
    // than through AppStream, so it runs as someone types and works from the
    // snapshot before either catalogue has loaded.
    const QStringList words = q.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QList<QPair<uint, QString>> scored;
    for (auto it = m_records.cbegin(); it != m_records.cend(); ++it) {
        const Record &r = it.value();
        uint score = 0;
        if (r.searchName == q) {
            score = 1000000;
        } else if (r.searchName.startsWith(q)) {
            score = 500000;
        } else if (r.searchName.contains(QLatin1Char(' ') + q)) {
            score = 200000;
        } else if (r.searchName.contains(q)) {
            score = 100000;
        }
        bool all = true;
        for (const QString &w : words) {
            if (!r.searchName.contains(w) && !r.searchText.contains(w)) {
                all = false;
                break;
            }
        }
        if (!score && !all) {
            continue;
        }
        if (all) {
            score += 10000;
        }
        scored.append({score + uint(r.quality) * 10, it.key()});
    }
    std::sort(scored.begin(), scored.end(), [](const auto &a, const auto &b) {
        if (a.first != b.first) {
            return a.first > b.first;
        }
        return a.second < b.second;
    });
    QStringList out;
    out.reserve(scored.size());
    for (const auto &s : std::as_const(scored)) {
        out << s.second;
    }
    // Apps that stand in for the Windows app someone typed come first.
    const QStringList swapsFirst = swapMatches(q);
    for (auto it = swapsFirst.crbegin(); it != swapsFirst.crend(); ++it) {
        out.removeAll(*it);
        out.prepend(*it);
    }
    qCInfo(lcStore) << "timing: search" << q << "took" << took.elapsed() << "ms," << out.size() << "results";
    return out;
}

QStringList Catalog::installedApps() const
{
    QElapsedTimer took;
    took.start();
    // Names are read once each rather than in every comparison: an installed
    // app's name comes from KDE's service cache.
    QList<QPair<QString, QString>> named;
    for (const QString &key : m_sorted) {
        if (isInstalled(key)) {
            named.append({const_cast<Catalog *>(this)->app(key)->name(), key});
        }
    }
    QCollator collator(RegionLocale::collation());
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(named.begin(), named.end(), [&collator](const auto &a, const auto &b) {
        return collator.compare(a.first, b.first) < 0;
    });
    QStringList out;
    for (const auto &n : std::as_const(named)) {
        out << n.second;
    }
    qCInfo(lcStore) << "timing: installed list took" << took.elapsed() << "ms";
    return out;
}

QStringList Catalog::updates() const
{
    QStringList out;
    // Only installed apps can have updates; there are far fewer of those.
    const QSet<QString> flat = m_flatpak->updates();
    const QSet<QString> system = m_flatpak->systemUpdates();
    const QSet<QString> apt = m_packagekit->updates();
    if (flat.isEmpty() && system.isEmpty() && apt.isEmpty()) {
        return out;
    }
    for (const QString &key : m_sorted) {
        if (hasUpdate(key)) {
            out << key;
        }
    }
    QStringList loose;
    for (auto it = m_loose.cbegin(); it != m_loose.cend(); ++it) {
        if (hasUpdate(it.key())) {
            loose << it.key();
        }
    }
    std::sort(loose.begin(), loose.end(), [this](const QString &a, const QString &b) {
        return m_loose.value(a).searchName < m_loose.value(b).searchName;
    });
    return out + loose;
}

qint64 Catalog::updatedTime(const QString &key) const
{
    const Record *r = record(key);
    const QString from = installedSource(key);
    if (!r || from.isEmpty()) {
        return -1;
    }
    if (from == QLatin1String("flatpak")) {
        const auto d = deployedCopy(r->flatpakId);
        return d ? d->deployed : m_flatpak->updatedTimes().value(r->flatpakId, -1);
    }
    // dpkg rewrites a package's file list each time it unpacks a version.
    const QString package = aptPackage(*r);
    for (const QString &name : {package + QStringLiteral(".list"), package + QStringLiteral(":amd64.list")}) {
        const QFileInfo info(QStringLiteral("/var/lib/dpkg/info/") + name);
        if (info.exists()) {
            return info.lastModified().toMSecsSinceEpoch();
        }
    }
    return -1;
}

qint64 Catalog::updateSize(const QString &key) const
{
    const Record *r = record(key);
    if (!r || installedSource(key) != QLatin1String("flatpak")) {
        return -1;
    }
    const qint64 own = m_flatpak->updateSizes().value(r->flatpakId, -1);
    const auto system = pendingUpdate(r->flatpakId, true);
    if (own >= 0 && system && system->size >= 0) {
        return own + system->size;
    }
    return own >= 0 ? own : system ? system->size : -1;
}

qint64 Catalog::updatesBytes() const
{
    qint64 total = 0;
    bool any = false;
    for (const QString &key : updates()) {
        const qint64 size = updateSize(key);
        if (size > 0) {
            total += size;
            any = true;
        }
    }
    return any ? total : -1;
}

QStringList Catalog::recentlyUpdated(int limit) const
{
    // Cleared entries stay hidden; ones older than a month drop off anyway.
    const qint64 since = std::max(QDateTime::currentDateTime().addDays(-30).toMSecsSinceEpoch(), m_recentClearedAt + 1);
    QList<QPair<qint64, QString>> found;
    for (const QString &key : m_sorted) {
        if (!isInstalled(key) || hasUpdate(key)) {
            continue;
        }
        const qint64 when = updatedTime(key);
        if (when >= since) {
            found.append({when, key});
        }
    }
    for (auto it = m_loose.cbegin(); it != m_loose.cend(); ++it) {
        if (!isInstalled(it.key()) || hasUpdate(it.key())) {
            continue;
        }
        const qint64 when = updatedTime(it.key());
        if (when >= since) {
            found.append({when, it.key()});
        }
    }
    std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) {
        return a.first > b.first;
    });
    QStringList out;
    for (const auto &f : std::as_const(found)) {
        if (limit > 0 && out.size() >= limit) {
            break;
        }
        out << f.second;
    }
    return out;
}

void Catalog::clearRecent()
{
    m_recentClearedAt = QDateTime::currentMSecsSinceEpoch();
    QSettings().setValue(recentClearedKey, m_recentClearedAt);
    Q_EMIT recentClearedAtChanged();
}

QStringList Catalog::workingApps() const
{
    QStringList out;
    for (const Job &j : m_jobs) {
        for (const QString &key : j.keys) {
            if (!out.contains(key)) {
                out << key;
            }
        }
    }
    return out;
}

QStringList Catalog::matching(const QStringList &categories, int limit) const
{
    QStringList out;
    for (const QString &key : m_sorted) {
        const Record &r = m_records[key];
        if (std::any_of(categories.cbegin(), categories.cend(), [&r](const QString &c) {
                return r.categories.contains(c);
            })) {
            out << key;
            if (limit > 0 && out.size() >= limit) {
                break;
            }
        }
    }
    return out;
}

QString Catalog::dayText(qint64 msecs) const
{
    if (msecs <= 0) {
        return {};
    }
    const QDate day = QDateTime::fromMSecsSinceEpoch(msecs).date();
    const QDate today = QDate::currentDate();
    if (day == today) {
        return tr("Today");
    }
    if (day == today.addDays(-1)) {
        return tr("Yesterday");
    }
    if (day > today.addDays(-7)) {
        return QLocale(catalogLanguage()).dayName(day.dayOfWeek(), QLocale::ShortFormat);
    }
    return RegionLocale::time().toString(day, QLocale::ShortFormat);
}

QString Catalog::sizeText(qint64 bytes) const
{
    if (bytes < 0) {
        return {};
    }
    return RegionLocale::numeric().formattedDataSize(bytes, bytes >= 1000 * 1000 * 1000 ? 1 : 0, QLocale::DataSizeSIFormat);
}

void Catalog::setAutoUpdate(bool on)
{
    if (on == m_autoUpdate) {
        return;
    }
    m_autoUpdate = on;
    Q_EMIT autoUpdateChanged();
    // The timer is switched on for every account by the package, so one
    // account turns it off for itself by masking it.
    const QString unit = QStringLiteral("wildos-store-update.timer");
    const QString script = on ? QStringLiteral("systemctl --user unmask %1; systemctl --user start %1").arg(unit)
                              : QStringLiteral("systemctl --user stop %1; systemctl --user mask %1").arg(unit);
    QProcess::startDetached(QStringLiteral("sh"), {QStringLiteral("-c"), script});
}

void Catalog::pause(const QString &key)
{
    if (runsInstaller(key)) {
        return;
    }
    for (const Job &j : std::as_const(m_jobs)) {
        if (j.keys.contains(key) && j.running) {
            m_pausing.insert(j.id);
            AppState &s = m_states[key];
            s.stopping = true;
            s.resumeAfterStop = false;
            stateChangedFor(key);
            break;
        }
    }
    cancel(key);
}

void Catalog::fetchDetails(const QString &key)
{
    const Record *r = record(key);
    if (!r) {
        return;
    }
    const QString from = source(key);
    // What the helper installs comes from Valve, which PackageKit only
    // knows about once it is installed.
    if (usesInstaller(key) && !isInstalled(key)) {
        return;
    }
    // Nothing to ask until its source is here.
    if (needsSource(key)) {
        return;
    }
    if (from == QLatin1String("apt")) {
        m_packagekit->fetchDetails(key, r->packages);
    } else if (from == QLatin1String("flatpak") && !r->flatpakId.isEmpty()) {
        const QString remote = flatRemote(key);
        AppState &s = m_states[key];
        // Another source has its own build, with its own permissions and
        // sizes.
        if (s.detailsRemote != remote) {
            s.detailsRemote = remote;
            s.flatpakMetadata.clear();
            s.metadataFailed = false;
            s.planTotal = -1;
            s.planShared = -1;
            s.planInstalled = -1;
            s.planRuntime.clear();
        }
        const QString asked = remote + QLatin1Char('/') + r->flatpakId;
        // Asked once per run: neither the permissions nor the sizes change
        // while the Store is open.
        if (!s.flatpakMetadata.isEmpty() && (s.planTotal >= 0 || isInstalled(key))) {
            return;
        }
        if (m_detailsAsked.contains(asked)) {
            return;
        }
        if (!isInstalled(key) && loadDetails(key)) {
            qCInfo(lcStore) << "timing: details for" << r->flatpakId << "read from disk";
            stateChangedFor(key);
            return;
        }
        m_detailsAsked.insert(asked, storeClock());
        m_flatpak->fetchDetails(r->flatpakId, remote, flatRef(key));
    }
}

namespace
{
QString detailsPath(const QString &remote, const QString &flatpakId)
{
    const QString name = remote == QLatin1String(flathubRemote) ? flatpakId : remote + QLatin1Char('-') + flatpakId;
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/wildos-store/details/") + name + QStringLiteral(".json");
}

// flatpak touches this file whenever the installation changes; sizes worked
// out before then may count a runtime that is now installed.
qint64 installationChanged()
{
    return QFileInfo(FlatpakBackend::userDataDir() + QStringLiteral("/.changed")).lastModified().toMSecsSinceEpoch();
}
}

bool Catalog::loadDetails(const QString &key)
{
    // An app page opened again, in this run or a later one, gets its
    // permissions and sizes from disk while Flathub's catalogue and the
    // installation are as they were when they were fetched.
    const Record *r = record(key);
    QFile file(detailsPath(flatRemote(key), r->flatpakId));
    if (m_flatInputs.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    if (o.value(QStringLiteral("inputs")).toString() != m_flatInputs || o.value(QStringLiteral("saved")).toInteger() < installationChanged()
        || o.value(QStringLiteral("metadata")).toString().isEmpty() || o.value(QStringLiteral("total")).toInteger(-1) < 0) {
        return false;
    }
    AppState &s = m_states[key];
    s.flatpakMetadata = o.value(QStringLiteral("metadata")).toString();
    s.metadataFailed = false;
    s.planTotal = o.value(QStringLiteral("total")).toInteger(-1);
    s.planShared = o.value(QStringLiteral("shared")).toInteger(-1);
    s.planInstalled = o.value(QStringLiteral("installed")).toInteger(-1);
    s.planRuntime = o.value(QStringLiteral("runtime")).toString();
    return true;
}

void Catalog::saveDetails(const QString &key)
{
    const Record *r = record(key);
    const AppState &s = m_states[key];
    if (!r || r->flatpakId.isEmpty() || m_flatInputs.isEmpty() || s.flatpakMetadata.isEmpty() || s.planTotal < 0 || isInstalled(key)) {
        return;
    }
    const QJsonObject o{
        {QStringLiteral("inputs"), m_flatInputs},
        {QStringLiteral("saved"), QDateTime::currentMSecsSinceEpoch()},
        {QStringLiteral("metadata"), s.flatpakMetadata},
        {QStringLiteral("total"), s.planTotal},
        {QStringLiteral("shared"), s.planShared},
        {QStringLiteral("installed"), s.planInstalled},
        {QStringLiteral("runtime"), s.planRuntime},
    };
    const QString path = detailsPath(flatRemote(key), r->flatpakId);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void Catalog::onPlan(const QString &appId, const QString &remote, const FlatpakPlan &plan)
{
    for (auto it = m_records.cbegin(); it != m_records.cend(); ++it) {
        if (it->flatpakId == appId && remote == flatRemote(it.key())) {
            AppState &s = m_states[it.key()];
            s.planTotal = plan.total;
            s.planShared = plan.shared;
            s.planRuntime = plan.runtime;
            s.planInstalled = plan.installed;
            stateChangedFor(it.key());
            saveDetails(it.key());
        }
    }
}

void Catalog::install(const QString &key)
{
    const Record *r = record(key);
    if (r && m_states.value(key).stopping) {
        m_states[key].resumeAfterStop = true;
        return;
    }
    if (!r || isInstalled(key) || m_states.value(key).busy || m_states.value(key).queued) {
        return;
    }
    const QString from = source(key);
    if (usesInstaller(key)) {
        // Queued with the PackageKit jobs, as both need apt's lock.
        enqueue(JobKind::Install, QStringLiteral("apt"), {key}, {});
        m_jobs.last().installer = r->curated->installer;
    } else if (from == QLatin1String("flatpak")) {
        enqueue(JobKind::Install, from, {key}, {flatRef(key)}, false, flatRemote(key));
    } else if (from == QLatin1String("apt")) {
        enqueue(JobKind::Install, from, {key}, r->packages);
    }
}

void Catalog::remove(const QString &key)
{
    remove(key, installedCopies(key));
}

void Catalog::remove(const QString &key, const QStringList &copies)
{
    const Record *r = record(key);
    if (!r || m_states.value(key).busy || m_states.value(key).queued) {
        return;
    }
    const QStringList present = installedCopies(key);
    if (copies.contains(QLatin1String("flatpak")) && present.contains(QLatin1String("flatpak"))) {
        enqueue(JobKind::Remove, QStringLiteral("flatpak"), {key}, {flatRef(key)});
    }
    if (copies.contains(QLatin1String("system")) && present.contains(QLatin1String("system"))) {
        enqueue(JobKind::Remove, QStringLiteral("flatpak-system"), {key}, {r->flatpakId});
    }
    if (copies.contains(QLatin1String("apt")) && present.contains(QLatin1String("apt"))) {
        enqueue(JobKind::Remove, QStringLiteral("apt"), {key}, PackageKitBackend::withTransitional(r->packages));
    }
}

void Catalog::removeSystemFlatpak(int job, const QString &appId)
{
    onProgress(job, -1, QStringLiteral("remove"), {}, -1, -1);
    auto process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process, job, appId](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        m_systemFlatpaksRead = -1;
        StoreApp::forgetServices();
        const bool ok = status == QProcess::NormalExit && code == 0 && !systemFlatpaks().contains(appId);
        if (!ok) {
            qCWarning(lcStore) << "flatpak uninstall --system" << appId << "failed:" << process->readAllStandardError();
        }
        onFinished(job, ok, ok ? QString() : tr("The Flathub version installed for everyone on this PC wasn't removed. Removing it needs the administrator password."));
    });
    process->start(QStringLiteral("flatpak"), {QStringLiteral("uninstall"), QStringLiteral("--system"), QStringLiteral("--noninteractive"), QStringLiteral("-y"), appId});
}

void Catalog::update(const QString &key)
{
    const Record *r = record(key);
    if (!r || !hasUpdate(key) || m_states.value(key).busy || m_states.value(key).queued) {
        return;
    }
    const QString from = installedSource(key);
    if (from == QLatin1String("flatpak")) {
        // Each copy that has an update, the person's own first: an app can
        // be installed both for them and for everyone.
        if (m_flatpak->updates().contains(r->flatpakId)) {
            enqueue(JobKind::Update, from, {key}, {flatRef(key)});
        }
        if (const auto system = pendingUpdate(r->flatpakId, true)) {
            enqueue(JobKind::Update, from, {key}, {system->ref});
            m_jobs.last().system = true;
        }
    } else {
        enqueue(JobKind::Update, from, {key}, r->packages);
    }
}

void Catalog::cancel(const QString &key)
{
    for (int i = 0; i < m_jobs.size(); ++i) {
        Job &j = m_jobs[i];
        if (!j.keys.contains(key)) {
            continue;
        }
        if (j.running) {
            // Past its password prompt the helper runs as root and can't
            // be stopped from here; StoreApp shows no stop button for it.
            if (!j.installer.isEmpty() || j.source == QLatin1String("flatpak-system")) {
                return;
            }
            m_cancelled.insert(j.id);
            if (j.source == QLatin1String("flatpak")) {
                m_flatpak->cancel(j.id);
            } else {
                m_packagekit->cancel(j.id);
            }
            return;
        }
        const Job gone = m_jobs.takeAt(i);
        for (const QString &k : gone.keys) {
            AppState &s = m_states[k];
            s.queued = false;
            s.busy = false;
            s.progress = -1;
            s.phase.clear();
            stateChangedFor(k);
        }
        bumpState();
        Q_EMIT updateAllProgressChanged();
        return;
    }
}

void Catalog::installEssentials()
{
    for (const QString &key : essentials()) {
        install(key);
    }
}

void Catalog::updateAll()
{
    QStringList aptKeys, aptPackages, flatKeys, systemKeys;
    const QSet<QString> pending = m_packagekit->updates();
    const QSet<QString> flatPending = m_flatpak->updates();
    const QSet<QString> systemPending = m_flatpak->systemUpdates();
    for (const QString &key : updates()) {
        AppState &s = m_states[key];
        const Record *r = record(key);
        if (s.busy || s.queued || !r) {
            continue;
        }
        if (installedSource(key) == QLatin1String("flatpak")) {
            if (flatPending.contains(r->flatpakId)) {
                flatKeys << key;
            }
            if (systemPending.contains(r->flatpakId)) {
                systemKeys << key;
            }
        } else {
            aptKeys << key;
            for (const QString &p : r->packages) {
                if (pending.contains(p)) {
                    aptPackages << p;
                }
            }
        }
    }
    if (!flatKeys.isEmpty()) {
        // An empty list updates every Flathub app and runtime together, so
        // shared runtimes are fetched once.
        enqueue(JobKind::Update, QStringLiteral("flatpak"), flatKeys, {}, true);
    }
    if (!systemKeys.isEmpty()) {
        // The same for the installation everyone shares, after the person's
        // own and behind one password prompt.
        enqueue(JobKind::Update, QStringLiteral("flatpak"), systemKeys, {}, true);
        m_jobs.last().system = true;
    }
    if (!aptKeys.isEmpty()) {
        enqueue(JobKind::Update, QStringLiteral("apt"), aptKeys, aptPackages, true);
    }
}

void Catalog::refresh()
{
    if (m_checking) {
        return;
    }
    m_checking = true;
    m_checkParts = 2;
    m_checkOk = true;
    Q_EMIT checkChanged();
    m_packagekit->refresh();
    m_flatpak->refreshAppstream();
}

void Catalog::checkPartDone(bool ok)
{
    // PackageKit also refreshes by itself when the Store starts; only a
    // check someone asked for is reported.
    if (!m_checking) {
        return;
    }
    m_checkOk = m_checkOk && ok;
    if (--m_checkParts > 0) {
        return;
    }
    m_checking = false;
    m_checkResult = m_checkOk ? QStringLiteral("ok") : QStringLiteral("failed");
    m_checkedAt = ClockFormat::time(QTime::currentTime());
    Q_EMIT checkChanged();
}

void Catalog::openSettings(const QString &page)
{
    QProcess::startDetached(QStringLiteral("wildos-settings"), {QStringLiteral("--page"), page});
}

QString Catalog::flathubAppFor(const QString &file) const
{
    const QString link = LocalPackage::flathubLink(file);
    if (!link.isEmpty()) {
        return link == QLatin1String("flathub") ? QString() : link;
    }
    return LocalPackage::flathubApp(file);
}

QVariantMap Catalog::installedOutside(const QString &text) const
{
    const QString wanted = text.trimmed();
    if (wanted.size() < 3) {
        return {};
    }
    KService::Ptr found;
    const KService::List services = KApplicationTrader::query([](const KService::Ptr &service) {
        return !service->noDisplay();
    });
    for (const KService::Ptr &service : services) {
        const QString id = service->desktopEntryName();
        // Wild OS's own apps and Windows mode's are Settings' already, and
        // Start sends those there itself.
        if (id.startsWith(QLatin1String("org.wildos.")) || id.startsWith(QLatin1String("wildos-"))
            || !service->property<QString>(QStringLiteral("X-Flatpak")).isEmpty() || !keyFor(id).isEmpty()) {
            continue;
        }
        if (id.compare(wanted, Qt::CaseInsensitive) == 0) {
            found = service;
            break;
        }
        if (!found && service->name().startsWith(wanted, Qt::CaseInsensitive)) {
            found = service;
        }
    }
    if (!found) {
        return {};
    }
    return {{QStringLiteral("id"), found->desktopEntryName()}, {QStringLiteral("name"), found->name()}};
}

Catalog::Job *Catalog::job(int id)
{
    for (Job &j : m_jobs) {
        if (j.id == id) {
            return &j;
        }
    }
    return nullptr;
}

void Catalog::enqueue(JobKind kind, const QString &source, const QStringList &keys, const QStringList &targets, bool all, const QString &remote)
{
    Job job{m_nextJob++, kind, source, keys, targets};
    job.all = all;
    job.remote = remote;
    const QString action = kind == JobKind::Install ? QStringLiteral("install") : kind == JobKind::Remove ? QStringLiteral("remove") : QStringLiteral("update");
    for (const QString &key : keys) {
        AppState &s = m_states[key];
        s.queued = true;
        s.paused = false;
        s.action = action;
        s.error.clear();
        s.progress = -1;
        s.secondsLeft = -1;
        s.rateStarted = -1;
        s.detail.clear();
        s.doneBytes = -1;
        s.totalBytes = -1;
        s.phase = QStringLiteral("queued");
        stateChangedFor(key);
    }
    m_jobs.append(job);
    bumpState();
    Q_EMIT updateAllProgressChanged();
    scheduleRun();
}

void Catalog::scheduleRun()
{
    // Installs asked for together (Install all, or clicks in quick
    // succession) are started together, so Flathub ones share a transaction.
    if (m_runQueued) {
        return;
    }
    m_runQueued = true;
    QTimer::singleShot(0, this, [this] {
        m_runQueued = false;
        runNext();
    });
}

void Catalog::runNext()
{
    // Wild OS packages and Flathub apps go through different systems, so one
    // of each can run at once.
    for (const QString &src : {QStringLiteral("flatpak"), QStringLiteral("apt"), QStringLiteral("flatpak-system")}) {
        const bool running = std::any_of(m_jobs.cbegin(), m_jobs.cend(), [&src](const Job &j) {
            return j.running && j.source == src;
        });
        if (running) {
            continue;
        }
        QList<int> ids;
        for (const Job &j : std::as_const(m_jobs)) {
            if (j.running || j.source != src) {
                continue;
            }
            if (ids.isEmpty()) {
                ids << j.id;
                if (!(src == QLatin1String("flatpak") && j.kind == JobKind::Install)) {
                    break;
                }
                continue;
            }
            // Further Flathub installs join the first one's transaction.
            if (j.kind == JobKind::Install) {
                ids << j.id;
            }
        }
        if (!ids.isEmpty()) {
            start(ids);
        }
    }
}

void Catalog::start(const QList<int> &ids)
{
    FlatpakBatch batch;
    for (int id : ids) {
        Job *j = job(id);
        if (!j) {
            continue;
        }
        j->running = true;
        m_jobStarted.insert(j->id, storeClock());
        for (const QString &key : std::as_const(j->keys)) {
            AppState &s = m_states[key];
            s.queued = false;
            s.busy = true;
            s.phase = QStringLiteral("prepare");
            stateChangedFor(key);
        }
        if (j->source == QLatin1String("flatpak-system")) {
            removeSystemFlatpak(j->id, j->targets.value(0));
        } else if (j->source == QLatin1String("flatpak")) {
            switch (j->kind) {
            case JobKind::Install: {
                const QString key = j->keys.value(0);
                if (!needsSource(key)) {
                    batch.append({j->id, j->remote, j->targets.value(0)});
                    break;
                }
                bool here = false;
                const Curated &c = *record(key)->curated;
                j->awaiting = ownSource(c, &here);
                j->remote = j->awaiting;
                if (here) {
                    m_flatpak->setSourceEnabled(j->awaiting, true);
                } else {
                    m_flatpak->addSource(j->awaiting, ownSourceFile(c.source));
                }
                break;
            }
            case JobKind::Remove:
                m_flatpak->uninstall(j->id, j->targets.value(0));
                break;
            case JobKind::Update:
                m_flatpak->update(j->id, j->targets, j->system);
                break;
            }
        } else if (!j->installer.isEmpty()) {
            m_steam->install(j->id);
        } else {
            switch (j->kind) {
            case JobKind::Install:
                m_packagekit->install(j->id, j->targets);
                break;
            case JobKind::Remove:
                m_packagekit->remove(j->id, j->targets);
                break;
            case JobKind::Update:
                m_packagekit->update(j->id, j->targets);
                break;
            }
        }
    }
    if (!batch.isEmpty()) {
        qCInfo(lcStore) << "timing: Flathub install of" << batch.size() << "apps in one transaction";
        m_flatpak->install(batch);
    }
    bumpState();
}

void Catalog::onProgress(int id, int percent, const QString &phase, const QString &detail, qint64 done, qint64 total)
{
    const Job *j = job(id);
    if (!j) {
        return;
    }
    for (const QString &key : j->keys) {
        AppState &s = m_states[key];
        // The bar only ever moves forward; a step that cannot say how far it
        // has got leaves the last figure in place.
        if (percent >= 0) {
            s.progress = qMax(s.progress, percent);
        }
        s.phase = phase;
        s.detail = detail;
        if (total > 0) {
            s.totalBytes = total;
            s.doneBytes = qMax(s.doneBytes, done);
            // Time left from the average speed since the download began,
            // once there is enough of it to go on.
            const qint64 now = storeClock();
            if (s.rateStarted < 0 && s.doneBytes > 0) {
                s.rateStarted = now;
                s.rateStartBytes = s.doneBytes;
            } else if (s.rateStarted >= 0 && now - s.rateStarted > 2000 && s.doneBytes > s.rateStartBytes) {
                const double perMs = double(s.doneBytes - s.rateStartBytes) / double(now - s.rateStarted);
                s.secondsLeft = qint64(double(s.totalBytes - s.doneBytes) / perMs / 1000.0);
            }
        }
        stateChangedFor(key);
    }
    if (j->all) {
        Q_EMIT updateAllProgressChanged();
    }
}

void Catalog::onFinished(int id, bool ok, const QString &error)
{
    Job *found = job(id);
    if (!found) {
        return;
    }
    // A batch is one Flathub transaction: cancelling one app in it stops
    // the others too, and they go back in the queue to start again.
    if (!ok && error == QLatin1String(cancelledMarker) && !m_cancelled.contains(id)) {
        found->running = false;
        for (const QString &key : std::as_const(found->keys)) {
            AppState &s = m_states[key];
            s.busy = false;
            s.queued = true;
            s.phase = QStringLiteral("queued");
            stateChangedFor(key);
        }
        scheduleRun();
        return;
    }
    const bool cancelled = m_cancelled.remove(id);
    // Stopped with its stop button, or cut off from Flathub: either way it
    // can carry on from what it already fetched.
    const bool paused = m_pausing.remove(id) || (!ok && (error == QCoreApplication::translate("FlatpakBackend", "Couldn't reach Flathub. Check you're online.")
                                                       || error == QCoreApplication::translate("FlatpakBackend", "Couldn't reach the place this app downloads from. Check you're online.")));
    Job j = *found;
    m_jobs.removeIf([id](const Job &x) {
        return x.id == id;
    });
    qCInfo(lcStore) << "timing: job" << id << j.source << j.targets << (ok ? "finished" : cancelled ? "cancelled" : "failed") << "after"
                    << storeClock() - m_jobStarted.take(id) << "ms";
    for (const QString &key : std::as_const(j.keys)) {
        AppState &s = m_states[key];
        // Removing both copies of an app is two jobs. Until the last is
        // over the app stays busy, and a failure stays shown.
        const auto more = std::find_if(m_jobs.cbegin(), m_jobs.cend(), [&key](const Job &x) {
            return x.keys.contains(key);
        });
        if (more != m_jobs.cend()) {
            if (!ok && !cancelled) {
                s.error = error;
                Q_EMIT failed(key, error);
            }
            stateChangedFor(key);
            continue;
        }
        s.busy = false;
        s.queued = false;
        s.progress = -1;
        s.phase.clear();
        s.detail.clear();
        s.doneBytes = -1;
        s.totalBytes = -1;
        s.rateStarted = -1;
        s.secondsLeft = -1;
        s.paused = paused && j.kind != JobKind::Remove;
        s.stopping = false;
        // A failed first half of removing both copies keeps its error.
        s.error = !(ok || cancelled || s.paused) ? error : j.kind == JobKind::Remove ? s.error : QString();
        if (ok && j.kind == JobKind::Remove) {
            s.chosenSource.clear();
            s.chosenRemote.clear();
            s.planTotal = -1;
            s.planRuntime.clear();
        }
        stateChangedFor(key);
        if (ok && j.kind == JobKind::Install) {
            Q_EMIT installed(key);
        } else if (!ok && !cancelled && !paused) {
            Q_EMIT failed(key, error);
        }
    }
    // Sizes of apps on the same runtime change once it is installed.
    if (ok && j.source == QLatin1String("flatpak")) {
        for (auto &s : m_states) {
            s.planTotal = -1;
            s.planShared = -1;
            s.planRuntime.clear();
        }
        m_detailsAsked.clear();
    }
    bumpState();
    Q_EMIT updateAllProgressChanged();
    scheduleRun();
    if (ok) {
        saveSnapshot();
    }
    for (const QString &key : std::as_const(j.keys)) {
        if (m_states[key].resumeAfterStop) {
            m_states[key].resumeAfterStop = false;
            install(key);
        }
    }
}
