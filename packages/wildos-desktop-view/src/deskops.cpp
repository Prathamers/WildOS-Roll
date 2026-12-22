#include "deskops.h"
#include "dropmenu.h"
#include "regionlocale.h"
#include "desktopexec.h"
#include "weblinks.h"

#include "format.h"

#include <KApplicationTrader>
#include <KConfigGroup>
#include <KCoreDirLister>
#include <KDesktopFile>
#include <KDirWatch>
#include <KFileUtils>
#include <KIO/ApplicationLauncherJob>
#include <KIO/CommandLauncherJob>
#include <KIO/CopyJob>
#include <KIO/DeleteJob>
#include <KIO/EmptyTrashJob>
#include <KIO/JobTracker>
#include <KIO/MkdirJob>
#include <KIO/OpenUrlJob>
#include <KIO/Paste>
#include <KIO/RestoreJob>
#include <KIO/StoredTransferJob>
#include <KJobTrackerInterface>
#include <KJobUiDelegate>
#include <KService>
#include <KSharedConfig>
#include <KTerminalLauncherJob>
#include <KUrlMimeData>
#include <KWaylandExtras>
#include <KWindowSystem>
#include <KX11Extras>
#include <QClipboard>
#include <QCollator>
#include <QCoreApplication>
#include <QDBusPendingCall>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QMimeDatabase>
#include <QPointer>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QWindow>

namespace
{
QString folderName(const QUrl &url)
{
    if (url.isLocalFile()) {
        const QString path = QDir::cleanPath(url.toLocalFile());
        if (path == QDir::homePath()) {
            return QCoreApplication::translate("DeskOps", "Home");
        }
        if (path == QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation))) {
            return QCoreApplication::translate("DeskOps", "The desktop");
        }
    }
    const QString name = url.adjusted(QUrl::StripTrailingSlash).fileName();
    return name.isEmpty() ? QCoreApplication::translate("DeskOps", "This folder") : name;
}

// Whether an ELF file asks for a program loader (PT_INTERP). Programs
// built as position independent executables, which is most of them now,
// share their MIME type with libraries, and this is what tells them apart.
bool namesInterpreter(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray head = file.read(64);
    if (head.size() < 52 || !head.startsWith("\x7f" "ELF")) {
        return false;
    }
    const bool wide = head.at(4) == 2;
    const bool little = head.at(5) == 1;
    auto number = [little](const QByteArray &bytes, qsizetype at, int size) {
        quint64 value = 0;
        for (int i = 0; i < size; ++i) {
            value = (value << 8) | quint8(bytes.at(at + (little ? size - 1 - i : i)));
        }
        return value;
    };
    if (wide && head.size() < 64) {
        return false;
    }
    const quint64 offset = wide ? number(head, 32, 8) : number(head, 28, 4);
    const qsizetype entrySize = qsizetype(number(head, wide ? 54 : 42, 2));
    const qsizetype entries = qsizetype(number(head, wide ? 56 : 44, 2));
    if (entrySize < 4 || entrySize > 64 || entries == 0 || entries > 4096 || offset > quint64(file.size()) || !file.seek(qint64(offset))) {
        return false;
    }
    const QByteArray table = file.read(entrySize * entries);
    for (qsizetype at = 0; at + entrySize <= table.size(); at += entrySize) {
        if (number(table, at, 4) == 3) {
            return true;
        }
    }
    return false;
}

// The processor an ELF file is built for (e_machine), or 0 when it is not
// ELF. A download for another processor, such as an ARM AppImage on a PC,
// fails with "Exec format error" only after KIO has counted the launch as a
// success, so nobody would hear about it unless it is caught before then.
quint16 elfMachine(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return 0;
    }
    const QByteArray head = file.read(20);
    if (head.size() < 20 || quint8(head.at(0)) != 0x7f || head.mid(1, 3) != "ELF") {
        return 0;
    }
    const quint16 a = quint8(head.at(18));
    const quint16 b = quint8(head.at(19));
    return head.at(5) == 1 ? quint16(a | (b << 8)) : quint16(b | (a << 8));
}

#if defined(__x86_64__)
constexpr quint16 hostMachine = 62;
#elif defined(__aarch64__)
constexpr quint16 hostMachine = 183;
#else
constexpr quint16 hostMachine = 0;
#endif

// A Linux program or AppImage that a double click would run. Scripts are
// told apart by isScript, since they run in Terminal.
bool isLinuxProgram(const QUrl &url, const QMimeType &type)
{
    if (!url.isLocalFile()) {
        return false;
    }
    const QString name = type.name();
    if (name == QLatin1String("application/x-executable") || type.inherits(QStringLiteral("application/vnd.appimage"))
        || type.inherits(QStringLiteral("application/x-iso9660-appimage"))) {
        return true;
    }
    return name == QLatin1String("application/x-sharedlib") && namesInterpreter(url.toLocalFile());
}

// A shell script or an installer made from one (.sh, .run).
bool isScript(const QUrl &url, const QMimeType &type)
{
    return url.isLocalFile() && type.inherits(QStringLiteral("application/x-shellscript"));
}

QVariantMap appEntry(const KService::Ptr &service)
{
    return {
        {QStringLiteral("id"), service->storageId()},
        {QStringLiteral("name"), service->name()},
        {QStringLiteral("icon"), service->icon()},
    };
}

QString filesConfigPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/wildosfilesrc");
}

QString globalsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/kdeglobals");
}

QString edgeConfigPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/wildosedgewidgetsrc");
}
}

DeskAsker::DeskAsker(QObject *parent)
    : KIO::AskUserActionInterface(parent)
{
}

void DeskAsker::askUserRename(KJob *job, const QString &, const QUrl &, const QUrl &dest, KIO::RenameDialog_Options options,
                              KIO::filesize_t sizeSrc, KIO::filesize_t sizeDest, const QDateTime &, const QDateTime &,
                              const QDateTime &mtimeSrc, const QDateTime &mtimeDest)
{
    const bool multiple = options & KIO::RenameDialog_MultipleItems;
    const bool folders = (options & KIO::RenameDialog_SourceIsDirectory) && (options & KIO::RenameDialog_DestIsDirectory);
    const bool itself = options & KIO::RenameDialog_OverwriteItself;
    const QString name = Format::visibleName(dest.fileName(), folders, DeskOps::instance()->showExtensions());
    const QString where = folderName(KIO::upUrl(dest));

    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("conflict");
    prompt[QStringLiteral("multiple")] = multiple;
    if (folders) {
        prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "Merge folders?");
        prompt[QStringLiteral("text")] = QCoreApplication::translate("DeskOps", "%1 already has a folder called \"%2\". Merging puts what you are copying inside it; files with the same name will be asked about one by one.").arg(where, name);
        prompt[QStringLiteral("replace")] = QCoreApplication::translate("DeskOps", "Merge folders");
    } else if (itself) {
        prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "This is the same file");
        prompt[QStringLiteral("text")] = QCoreApplication::translate("DeskOps", "\"%1\" is already here. Keep both to make a copy next to it.").arg(name);
    } else {
        prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "Replace or skip files");
        prompt[QStringLiteral("text")] = QCoreApplication::translate("DeskOps", "%1 already has a file called \"%2\".").arg(where, name);
        prompt[QStringLiteral("replace")] = QCoreApplication::translate("DeskOps", "Replace the file");
        prompt[QStringLiteral("incoming")] = Format::size(qint64(sizeSrc)) + QStringLiteral(", ") + Format::date(mtimeSrc);
        prompt[QStringLiteral("existing")] = Format::size(qint64(sizeDest)) + QStringLiteral(", ") + Format::date(mtimeDest);
    }
    prompt[QStringLiteral("canReplace")] = !itself && (options & KIO::RenameDialog_Overwrite);
    prompt[QStringLiteral("canSkip")] = bool(options & KIO::RenameDialog_Skip) || multiple;
    prompt[QStringLiteral("canKeepBoth")] = !(options & KIO::RenameDialog_NoRename);

    QPointer<KJob> guard(job);
    DeskOps::instance()->ask(prompt, [this, guard, dest](const QString &choice, bool all) {
        if (!guard) {
            return;
        }
        if (choice == QStringLiteral("replace")) {
            Q_EMIT askUserRenameResult(all ? KIO::Result_OverwriteAll : KIO::Result_Overwrite, QUrl(), guard);
        } else if (choice == QStringLiteral("skip")) {
            Q_EMIT askUserRenameResult(all ? KIO::Result_AutoSkip : KIO::Result_Skip, QUrl(), guard);
        } else if (choice == QStringLiteral("both")) {
            if (all) {
                Q_EMIT askUserRenameResult(KIO::Result_AutoRename, QUrl(), guard);
            } else {
                const QUrl folder = KIO::upUrl(dest);
                QUrl renamed = folder;
                renamed.setPath(folder.path() + (folder.path().endsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/"))
                                + KFileUtils::suggestName(folder, dest.fileName()));
                Q_EMIT askUserRenameResult(KIO::Result_Rename, renamed, guard);
            }
        } else {
            Q_EMIT askUserRenameResult(KIO::Result_Cancel, QUrl(), guard);
        }
    });
}

void DeskAsker::askUserSkip(KJob *job, KIO::SkipDialog_Options options, const QString &errorText)
{
    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("skip");
    prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "A file could not be copied");
    prompt[QStringLiteral("text")] = errorText;
    prompt[QStringLiteral("multiple")] = bool(options & KIO::SkipDialog_MultipleItems);
    QPointer<KJob> guard(job);
    DeskOps::instance()->ask(prompt, [this, guard](const QString &choice, bool all) {
        if (!guard) {
            return;
        }
        if (choice == QStringLiteral("skip")) {
            Q_EMIT askUserSkipResult(all ? KIO::Result_AutoSkip : KIO::Result_Skip, guard);
        } else if (choice == QStringLiteral("retry")) {
            Q_EMIT askUserSkipResult(KIO::Result_Retry, guard);
        } else {
            Q_EMIT askUserSkipResult(KIO::Result_Cancel, guard);
        }
    });
}

void DeskAsker::askUserDelete(const QList<QUrl> &urls, DeletionType deletionType, ConfirmationType, QWidget *parent)
{
    if (deletionType == Trash) {
        Q_EMIT askUserDeleteResult(true, urls, deletionType, parent);
        return;
    }
    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("confirm");
    prompt[QStringLiteral("title")] = deletionType == EmptyTrash ? QCoreApplication::translate("DeskOps", "Empty the Recycle Bin?") : QCoreApplication::translate("DeskOps", "Delete for good?");
    prompt[QStringLiteral("text")] = QCoreApplication::translate("DeskOps", "You cannot undo this.");
    prompt[QStringLiteral("primary")] = deletionType == EmptyTrash ? QCoreApplication::translate("DeskOps", "Empty Recycle Bin") : QCoreApplication::translate("DeskOps", "Delete for good");
    DeskOps::instance()->ask(prompt, [this, urls, deletionType, parent](const QString &choice, bool) {
        Q_EMIT askUserDeleteResult(choice == QStringLiteral("primary"), urls, deletionType, parent);
    });
}

void DeskAsker::requestUserMessageBox(MessageDialogType type, const QString &text, const QString &title, const QString &primaryActionText,
                                      const QString &secondaryActionText, const QString &, const QString &, const QString &,
                                      const QString &, QWidget *)
{
    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("confirm");
    prompt[QStringLiteral("title")] = title;
    prompt[QStringLiteral("text")] = text;
    prompt[QStringLiteral("primary")] = primaryActionText.isEmpty() ? QCoreApplication::translate("DeskOps", "Continue") : primaryActionText;
    if (type == QuestionTwoActions || type == WarningTwoActions || !secondaryActionText.isEmpty()) {
        prompt[QStringLiteral("secondary")] = secondaryActionText;
    }
    prompt[QStringLiteral("informational")] = type == Information || type == Error;
    DeskOps::instance()->ask(prompt, [this](const QString &choice, bool) {
        // KMessageDialog: PrimaryAction 3, SecondaryAction 4, Cancel 2.
        Q_EMIT messageBoxResult(choice == QStringLiteral("primary") ? 3 : choice == QStringLiteral("secondary") ? 4 : 2);
    });
}

void DeskAsker::askIgnoreSslErrors(const QVariantMap &sslErrorData, QWidget *)
{
    const QString host = sslErrorData.value(QStringLiteral("hostname")).toString();
    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("confirm");
    prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "This connection may not be safe");
    prompt[QStringLiteral("text")] = host.isEmpty()
        ? QCoreApplication::translate("DeskOps", "The server's security certificate cannot be checked, so someone could be listening in. Only carry on if you trust this place.")
        : QCoreApplication::translate("DeskOps", "%1's security certificate cannot be checked, so someone could be listening in. Only carry on if you trust this place.").arg(host);
    prompt[QStringLiteral("primary")] = QCoreApplication::translate("DeskOps", "Connect anyway");
    DeskOps::instance()->ask(prompt, [this](const QString &choice, bool) {
        Q_EMIT askIgnoreSslErrorsResult(choice == QStringLiteral("primary") ? 1 : 0);
    });
}

DeskOpenWithAsker::DeskOpenWithAsker(QObject *parent)
    : KIO::OpenWithHandlerInterface(parent)
{
}

void DeskOpenWithAsker::promptUserForApplication(KJob *, const QList<QUrl> &urls, const QString &)
{
    Q_EMIT canceled();
    Q_EMIT DeskOps::instance()->chooseAppRequested(urls);
}

DeskUntrustedAsker::DeskUntrustedAsker(QObject *parent)
    : KIO::UntrustedProgramHandlerInterface(parent)
{
}

void DeskUntrustedAsker::showUntrustedProgramWarning(KJob *, const QString &programName)
{
    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("confirm");
    prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "Run %1?").arg(programName);
    prompt[QStringLiteral("text")] = QCoreApplication::translate("DeskOps", "This shortcut starts a program and did not come with Wild OS or the Store. Only run it if you know where it came from.");
    prompt[QStringLiteral("primary")] = QCoreApplication::translate("DeskOps", "Run");
    DeskOps::instance()->ask(prompt, [this](const QString &choice, bool) {
        Q_EMIT result(choice == QStringLiteral("primary"));
    });
}

DeskOps *DeskOps::instance()
{
    static DeskOps *ops = new DeskOps;
    return ops;
}

DeskOps *DeskOps::create(QQmlEngine *, QJSEngine *)
{
    auto ops = instance();
    QJSEngine::setObjectOwnership(ops, QJSEngine::CppOwnership);
    return ops;
}

DeskOps::DeskOps(QObject *parent)
    : QObject(parent)
    , m_bin(new KCoreDirLister(this))
{
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &DeskOps::updateCut);
    updateCut();

    // Files writes its View settings without notifying, and KDE's own pages
    // write SingleClick the same way, so the files themselves are watched.
    readView();
    KDirWatch::self()->addFile(filesConfigPath());
    KDirWatch::self()->addFile(globalsPath());
    // The widgets' layout, for the icons to keep clear of the stacks.
    readEdgeStacks();
    KDirWatch::self()->addFile(edgeConfigPath());
    connect(KDirWatch::self(), &KDirWatch::dirty, this, [this](const QString &path) {
        if (path == filesConfigPath() || path == globalsPath()) {
            readView();
        } else if (path == edgeConfigPath()) {
            readEdgeStacks();
        }
    });
    connect(KDirWatch::self(), &KDirWatch::created, this, [this](const QString &path) {
        if (path == filesConfigPath() || path == globalsPath()) {
            readView();
        } else if (path == edgeConfigPath()) {
            readEdgeStacks();
        }
    });
    connect(KDirWatch::self(), &KDirWatch::deleted, this, [this](const QString &path) {
        if (path == edgeConfigPath()) {
            readEdgeStacks();
        }
    });

    // A quiet listing of the Recycle Bin keeps its desktop icon full or
    // empty.
    m_bin->setAutoErrorHandlingEnabled(false);
    m_bin->setShowHiddenFiles(true);
    auto recount = [this] {
        const int n = int(m_bin->items().size());
        if (n != m_binCount) {
            m_binCount = n;
            Q_EMIT binCountChanged();
            // An emptied bin has nothing left to put back.
            if (n == 0 && m_undo.removeIf([](const UndoStep &step) { return step.kind == QLatin1String("delete"); }) > 0) {
                Q_EMIT undoChanged();
            }
        }
    };
    connect(m_bin, &KCoreDirLister::newItems, this, recount);
    connect(m_bin, &KCoreDirLister::itemsDeleted, this, recount);
    connect(m_bin, &KCoreDirLister::clear, this, recount);
    connect(m_bin, &KCoreDirLister::completed, this, recount);
    m_bin->openUrl(QUrl(QStringLiteral("trash:/")));
}

void DeskOps::readEdgeStacks()
{
    QVariantMap stacks;
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosedgewidgetsrc"), KConfig::SimpleConfig);
    config->reparseConfiguration();
    const KConfigGroup general(config, QStringLiteral("General"));
    // With Reserve on the stacks take their space from the screen like the
    // taskbar does, so the area the icons get is already clear of them.
    if (edgeWidgets() && general.readEntry("Enabled", false) && !general.readEntry("Reserve", false)) {
        const KConfigGroup displays(config, QStringLiteral("Display"));
        for (const QString &display : displays.groupList()) {
            const KConfigGroup group = displays.group(display);
            // A side stack is 232 wide and a strip along the top or bottom
            // 110 high, gaps included (wildos-edgewidgets EdgeMetrics).
            const auto reach = [&group](const char *key, int size) {
                return group.readEntry(key, QStringList()).isEmpty() ? 0 : size;
            };
            stacks.insert(display, QVariantMap{
                {QStringLiteral("left"), reach("Left", 232)},
                {QStringLiteral("right"), reach("Right", 232)},
                {QStringLiteral("top"), reach("Top", 110)},
                {QStringLiteral("bottom"), reach("Bottom", 110)},
            });
        }
    }
    if (stacks != m_edgeStacks) {
        m_edgeStacks = stacks;
        Q_EMIT edgeStacksChanged();
    }
}

void DeskOps::readView()
{
    KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("wildosfilesrc"));
    config->reparseConfiguration();
    const KConfigGroup group(config, QStringLiteral("View"));
    const bool extensions = group.readEntry("ShowExtensions", false);
    const bool hidden = group.readEntry("ShowHidden", false);
    const QString underline = group.readEntry("UnderlineTitles", QStringLiteral("hover")) == QLatin1String("always")
        ? QStringLiteral("always") : QStringLiteral("hover");
    const KConfig globals(QStringLiteral("kdeglobals"), KConfig::NoGlobals);
    const bool single = KConfigGroup(&globals, QStringLiteral("KDE")).readEntry("SingleClick", false);
    if (extensions != m_showExtensions || hidden != m_showHidden || single != m_singleClick || underline != m_underlineTitles) {
        m_showExtensions = extensions;
        m_showHidden = hidden;
        m_singleClick = single;
        m_underlineTitles = underline;
        Q_EMIT viewChanged();
    }
}

void DeskOps::ask(const QVariantMap &prompt, std::function<void(const QString &, bool)> reply)
{
    m_prompts.append(prompt);
    m_replies.append(std::move(reply));
    if (m_prompts.size() == 1) {
        Q_EMIT promptChanged();
    }
}

void DeskOps::setActiveView(QObject *view)
{
    if (m_activeView == view) {
        return;
    }
    if (m_activeView) {
        disconnect(m_activeView, &QObject::destroyed, this, nullptr);
    }
    m_activeView = view;
    // A screen unplugged takes its desktop with it; the primary screen's
    // desktop then shows the questions.
    if (view) {
        connect(view, &QObject::destroyed, this, &DeskOps::activeViewChanged);
    }
    Q_EMIT activeViewChanged();
}

void DeskOps::answer(const QString &choice, bool applyToAll)
{
    if (m_prompts.isEmpty()) {
        return;
    }
    m_prompts.removeFirst();
    auto reply = m_replies.takeFirst();
    Q_EMIT promptChanged();
    reply(choice, applyToAll);
}

// The desktop's copies count as Files', as Explorer's do: their progress goes
// on its taskbar button, and Plasma has none. The tracker reads the name as it
// takes the job, so the jobs are made with HideProgressInfo, which leaves
// handing them over to this.
static void showProgress(KJob *job)
{
    job->setProperty("desktopFileName", QStringLiteral("org.wildos.files"));
    if (auto tracker = KIO::getJobTracker()) {
        tracker->registerJob(job);
    }
}

void DeskOps::watchJob(KJob *job, const QString &verb)
{
    showProgress(job);
    connect(job, &KJob::result, this, [this, job, verb] {
        if (!job->error() || job->error() == KIO::ERR_USER_CANCELED || job->error() == KJob::KilledJobError) {
            return;
        }
        QString message = job->errorString();
        switch (job->error()) {
        case KIO::ERR_ACCESS_DENIED:
        case KIO::ERR_WRITE_ACCESS_DENIED:
        case KIO::ERR_CANNOT_WRITE:
            message = QCoreApplication::translate("DeskOps", "You do not have permission to %1 here.").arg(verb);
            break;
        case KIO::ERR_DISK_FULL:
            message = QCoreApplication::translate("DeskOps", "There is not enough free space to %1 this.").arg(verb);
            break;
        case KIO::ERR_DOES_NOT_EXIST:
            message = QCoreApplication::translate("DeskOps", "The item is no longer there. It may have been moved or deleted.");
            break;
        default:
            break;
        }
        Q_EMIT failed(message);
    });
}

void DeskOps::open(const QList<QUrl> &urls)
{
    for (const QUrl &given : urls) {
        const QUrl url = Shortcuts::follow(given);
        // wildos: addresses (This computer) are pages inside Files, not
        // places KIO can reach, so they go straight to Files.
        if (url.scheme() == QLatin1String("wildos")) {
            auto job = new KIO::CommandLauncherJob(QStringLiteral("wildos-files"), {url.toString()});
            job->setDesktopName(QStringLiteral("org.wildos.files"));
            job->setUiDelegate(delegate());
            job->start();
            continue;
        }
        // A Windows program goes to the app that runs Windows programs (App
        // Bridge): KIO counts an .exe as something that would run itself and
        // refuses it outright rather than passing it to that app.
        const QMimeType type = QMimeDatabase().mimeTypeForUrl(url);
        if (type.inherits(QStringLiteral("application/x-ms-dos-executable")) || type.inherits(QStringLiteral("application/x-msi"))
            || type.inherits(QStringLiteral("application/x-msdownload")) || type.inherits(QStringLiteral("application/vnd.microsoft.portable-executable"))) {
            if (const KService::Ptr runner = KApplicationTrader::preferredService(type.name())) {
                auto job = new KIO::ApplicationLauncherJob(runner);
                job->setUrls({url});
                job->setUiDelegate(delegate());
                job->start();
                continue;
            }
        }
        // A downloaded program asks first, as in Files.
        if (isLinuxProgram(url, type)) {
            askToRun(url);
            continue;
        }
        // A script or installer asks too and then runs in Terminal, as in
        // Files; shortcuts (.desktop files) still start what they point at.
        if (isScript(url, type) && runPrompt(url)) {
            continue;
        }
        // A Windows Internet shortcut (.url) opens the page it points at
        // in the default browser, or a steam:// one in Steam.
        if (WebLinks::isInternetShortcut(url)) {
            const QUrl page = WebLinks::internetShortcut(url.toLocalFile());
            if (!page.isEmpty()) {
                auto job = new KIO::OpenUrlJob(page);
                job->setUiDelegate(delegate());
                reportLaunch(job);
                job->start();
                continue;
            }
        }
        if (runLenientShortcut(url)) {
            continue;
        }
        auto job = new KIO::OpenUrlJob(url);
        job->setUiDelegate(delegate());
        // KIO only starts an app shortcut when executables may run; the
        // shortcut itself is still checked, and one that is not trusted
        // asks first (DeskUntrustedAsker).
        const bool shortcut = url.isLocalFile() && QMimeDatabase().mimeTypeForUrl(url).name() == QLatin1String("application/x-desktop");
        job->setRunExecutables(shortcut);
        reportLaunch(job);
        job->start();
    }
}

bool DeskOps::runLenientShortcut(const QUrl &url)
{
    if (!url.isLocalFile() || QMimeDatabase().mimeTypeForUrl(url).name() != QLatin1String("application/x-desktop")) {
        return false;
    }
    const QString path = url.toLocalFile();
    const DesktopExec::Command command = DesktopExec::lenient(path);
    if (command.argv.isEmpty()) {
        return false;
    }
    const auto start = [this, command]() {
        KIO::CommandLauncherJob *job = command.terminal
            ? new KIO::CommandLauncherJob(QStringLiteral("wildos-terminal"), QStringList{QStringLiteral("-e")} + command.argv)
            : new KIO::CommandLauncherJob(command.argv.constFirst(), command.argv.mid(1));
        job->setWorkingDirectory(command.workdir);
        reportLaunch(job);
        job->start();
    };
    // Trusted as KIO trusts a shortcut: marked as a program, or installed
    // with the system. Any other asks once, and is then marked.
    if (QFileInfo(path).isExecutable() || path.startsWith(QLatin1String("/usr/"))) {
        start();
        return true;
    }
    const QString name = KDesktopFile(path).readName();
    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("confirm");
    prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "Run %1?").arg(name.isEmpty() ? url.fileName() : name);
    prompt[QStringLiteral("text")] = QCoreApplication::translate("DeskOps", "This shortcut starts a program and did not come with Wild OS or the Store. Only run it if you know where it came from.");
    prompt[QStringLiteral("primary")] = QCoreApplication::translate("DeskOps", "Run");
    prompt[QStringLiteral("cancelDefault")] = true;
    ask(prompt, [path, start](const QString &choice, bool) {
        if (choice != QLatin1String("primary")) {
            return;
        }
        QFile file(path);
        file.setPermissions(file.permissions() | QFileDevice::ExeOwner);
        start();
    });
    return true;
}

void DeskOps::askToRun(const QUrl &url)
{
    const QString path = url.toLocalFile();
    const QString name = url.fileName();
    const quint16 machine = elfMachine(path);
    if (machine != 0 && hostMachine != 0 && machine != hostMachine) {
        Q_EMIT failed(QCoreApplication::translate("DeskOps", "%1 is made for a different type of processor, so it cannot run on this PC. "
                                     "Download the version marked x86_64 or amd64 instead.").arg(name));
        return;
    }
    // An AppImage opens its installer, which offers to put it in Start or
    // just run it once, as a setup program would.
    const QMimeType type = QMimeDatabase().mimeTypeForFile(path);
    if ((type.inherits(QStringLiteral("application/vnd.appimage")) || type.inherits(QStringLiteral("application/x-iso9660-appimage")))
        && KService::serviceByDesktopName(QStringLiteral("org.wildos.appimage"))) {
        const QStringList arguments = {QStringLiteral("--appimage"), path};
        auto job = new KIO::CommandLauncherJob(QStringLiteral("wildos-appbridge"), arguments);
        job->setDesktopName(QStringLiteral("org.wildos.appimage"));
        reportLaunch(job);
        job->start();
        return;
    }
    if (runPrompt(url)) {
        return;
    }
    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("confirm");
    prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "Run %1?").arg(name);
    prompt[QStringLiteral("text")] = QCoreApplication::translate("DeskOps", "This is a program that did not come with Wild OS or the Store, and nothing has checked it. "
                                                    "It can open and change any of your files. Only run it if you trust where it came from.");
    prompt[QStringLiteral("primary")] = QCoreApplication::translate("DeskOps", "Run");
    prompt[QStringLiteral("cancelDefault")] = true;
    ask(prompt, [this, path, name](const QString &choice, bool) {
        if (choice != QLatin1String("primary")) {
            return;
        }
        // Downloads arrive without the execute bit. Drives formatted for
        // Windows cannot keep it, and setPermissions can report success there.
        if (!QFileInfo(path).isExecutable()) {
            QFile file(path);
            file.setPermissions(file.permissions() | QFileDevice::ExeOwner);
        }
        if (!QFileInfo(path).isExecutable()) {
            Q_EMIT failed(QCoreApplication::translate("DeskOps", "%1 cannot run from here. Copy it to a folder in Home, such as Downloads, and try again.").arg(name));
            return;
        }
        // The executable and arguments overload quotes the path. A bare {}
        // picked the shell command one, which splits names with spaces or
        // brackets, such as a second download saved as "app (1).AppImage".
        auto job = new KIO::CommandLauncherJob(path, QStringList());
        job->setWorkingDirectory(QFileInfo(path).absolutePath());
        reportLaunch(job);
        job->start();
    });
}

bool DeskOps::runPrompt(const QUrl &url)
{
    // App Bridge asks "Do you want to run this file?" as in Files; without
    // it, programs get the plain question and scripts open in their editor.
    if (!KService::serviceByDesktopName(QStringLiteral("org.wildos.runfile"))) {
        return false;
    }
    auto job = new KIO::CommandLauncherJob(QStringLiteral("wildos-appbridge"), {QStringLiteral("--run"), url.toLocalFile()});
    job->setDesktopName(QStringLiteral("org.wildos.runfile"));
    reportLaunch(job);
    job->start();
    return true;
}

void DeskOps::openInFiles(const QList<QUrl> &urls)
{
    if (urls.isEmpty()) {
        return;
    }
    const KService::Ptr files = KService::serviceByDesktopName(QStringLiteral("org.wildos.files"));
    if (!files) {
        open(urls);
        return;
    }
    // wildos: addresses are pages inside Files that KIO cannot reach, and
    // handing one to a launcher job sends it to kioexec to download, which
    // fails and leaves Files never opening. They go to Files as arguments.
    QStringList pages;
    for (const QUrl &url : urls) {
        if (url.scheme() == QLatin1String("wildos")) {
            pages.append(url.toString());
        }
    }
    if (!pages.isEmpty()) {
        QStringList arguments;
        for (const QUrl &url : urls) {
            arguments.append(url.scheme() == QLatin1String("wildos") ? url.toString() : url.toString(QUrl::PreferLocalFile));
        }
        auto job = new KIO::CommandLauncherJob(QStringLiteral("wildos-files"), arguments);
        job->setDesktopName(QStringLiteral("org.wildos.files"));
        job->setUiDelegate(delegate());
        job->start();
        return;
    }
    // One launch, one window with a tab for each folder, as Files opens
    // what it is given.
    auto job = new KIO::ApplicationLauncherJob(files);
    job->setUrls(urls);
    job->setUiDelegate(delegate());
    reportLaunch(job);
    job->start();
}

QVariantList DeskOps::appsFor(const QUrl &url) const
{
    QVariantList list;
    const QString mime = QMimeDatabase().mimeTypeForUrl(url).name();
    const auto services = KApplicationTrader::queryByMimeType(mime);
    for (const KService::Ptr &service : services) {
        if (!service->noDisplay() && list.size() < 8) {
            list.append(appEntry(service));
        }
    }
    return list;
}

QVariantList DeskOps::allApps() const
{
    QVariantList list;
    auto services = KApplicationTrader::query([](const KService::Ptr &service) {
        return !service->noDisplay() && !service->exec().isEmpty();
    });
    QCollator collator(RegionLocale::collation());
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(services.begin(), services.end(), [&collator](const KService::Ptr &a, const KService::Ptr &b) {
        return collator.compare(a->name(), b->name()) < 0;
    });
    for (const KService::Ptr &service : std::as_const(services)) {
        list.append(appEntry(service));
    }
    return list;
}

QString DeskOps::defaultAppName(const QUrl &url) const
{
    const QString mime = QMimeDatabase().mimeTypeForUrl(url).name();
    const KService::Ptr service = KApplicationTrader::preferredService(mime);
    return service ? service->name() : QString();
}

void DeskOps::openWith(const QList<QUrl> &urls, const QString &appId, bool makeDefault)
{
    const KService::Ptr service = KService::serviceByStorageId(appId);
    if (!service || urls.isEmpty()) {
        return;
    }
    if (makeDefault) {
        const QString mime = QMimeDatabase().mimeTypeForUrl(urls.constFirst()).name();
        KApplicationTrader::setPreferredService(mime, service);
    }
    auto job = new KIO::ApplicationLauncherJob(service);
    job->setUrls(urls);
    job->setUiDelegate(delegate());
    reportLaunch(job);
    job->start();
}

void DeskOps::openTerminal(const QUrl &folder)
{
    // The terminal chosen in kdeglobals: Wild OS sets its own, which is
    // started with --workdir. KTerminalLauncherJob only passes the folder to
    // Konsole, and falls back to Konsole whenever the TerminalService entry
    // is not in the app cache yet, so Wild OS Terminal is started directly.
    const QString path = folder.toLocalFile();
    const KConfigGroup general(KSharedConfig::openConfig(QStringLiteral("kdeglobals")), QStringLiteral("General"));
    const bool ours = general.readEntry("TerminalService") == QLatin1String("org.wildos.terminal.desktop")
        || general.readEntry("TerminalApplication").section(QLatin1Char(' '), 0, 0).endsWith(QLatin1String("wildos-terminal"));
    if (ours && !QStandardPaths::findExecutable(QStringLiteral("wildos-terminal")).isEmpty()) {
        auto job = new KIO::CommandLauncherJob(QStringLiteral("wildos-terminal"), {QStringLiteral("--workdir"), path});
        job->setDesktopName(QStringLiteral("org.wildos.terminal"));
        job->setWorkingDirectory(path);
        reportLaunch(job);
        job->start();
        return;
    }
    auto job = new KTerminalLauncherJob(QString());
    job->setWorkingDirectory(path);
    reportLaunch(job);
    job->start();
}

void DeskOps::openSettings(const QString &page)
{
    auto job = new KIO::CommandLauncherJob(QStringLiteral("wildos-settings"), {QStringLiteral("--page"), page});
    job->setDesktopName(QStringLiteral("org.wildos.settings"));
    connect(job, &KJob::result, this, [this, job] {
        if (job->error()) {
            Q_EMIT failed(QCoreApplication::translate("DeskOps", "Settings could not be opened. It may not be installed."));
        }
    });
    job->start();
}

bool DeskOps::edgeWidgets() const
{
    return QFile::exists(QStringLiteral("/usr/bin/wildos-edgewidgets"));
}

void DeskOps::editEdgeWidgets()
{
    // Written first: the widgets' service only starts while this is on.
    KSharedConfig::Ptr config = KSharedConfig::openConfig(QStringLiteral("wildosedgewidgetsrc"), KConfig::SimpleConfig);
    KConfigGroup general = config->group(QStringLiteral("General"));
    if (!general.readEntry("Enabled", false)) {
        general.writeEntry("Enabled", true, KConfig::Notify);
        config->sync();
    }
    // The app's D-Bus activation file starts its user service if it is not
    // running yet.
    QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(QStringLiteral("org.wildos.EdgeWidgets"),
                                                                           QStringLiteral("/org/wildos/EdgeWidgets"),
                                                                           QStringLiteral("org.wildos.EdgeWidgets"), QStringLiteral("Edit")));
}

bool DeskOps::canPaste() const
{
    const QMimeData *data = QGuiApplication::clipboard()->mimeData();
    return data && (data->hasUrls() || hasWebLink());
}

void DeskOps::updateCut()
{
    const QMimeData *data = QGuiApplication::clipboard()->mimeData();
    QSet<QUrl> cut;
    if (data && data->hasUrls() && KIO::isClipboardDataCut(data)) {
        const auto urls = KUrlMimeData::urlsFromMimeData(data);
        cut = QSet<QUrl>(urls.cbegin(), urls.cend());
    }
    m_cut = cut;
    m_webLink.reset();
    Q_EMIT clipboardChanged();
}

void DeskOps::copy(const QList<QUrl> &urls)
{
    if (urls.isEmpty()) {
        return;
    }
    auto data = new QMimeData;
    KUrlMimeData::setUrls(urls, urls, data);
    KIO::setClipboardDataCut(data, false);
    QGuiApplication::clipboard()->setMimeData(data);
}

void DeskOps::cut(const QList<QUrl> &urls)
{
    if (urls.isEmpty()) {
        return;
    }
    auto data = new QMimeData;
    KUrlMimeData::setUrls(urls, urls, data);
    KIO::setClipboardDataCut(data, true);
    QGuiApplication::clipboard()->setMimeData(data);
}

void DeskOps::copyPaths(const QList<QUrl> &urls)
{
    QStringList paths;
    for (const QUrl &url : urls) {
        paths.append(QLatin1Char('"') + (url.isLocalFile() ? url.toLocalFile() : url.toDisplayString()) + QLatin1Char('"'));
    }
    QGuiApplication::clipboard()->setText(paths.join(QLatin1Char('\n')));
}

void DeskOps::paste(const QUrl &folder)
{
    if (pasteWeb(folder)) {
        return;
    }
    const QMimeData *data = QGuiApplication::clipboard()->mimeData();
    if (!data || !data->hasUrls()) {
        return;
    }
    const QList<QUrl> urls = KUrlMimeData::urlsFromMimeData(data);
    const bool move = KIO::isClipboardDataCut(data);
    transfer(urls, folder, move);
    if (move) {
        // A cut can only be pasted once, as on Windows.
        QGuiApplication::clipboard()->clear();
    }
}

int DeskOps::dropAction(const QList<QUrl> &urls, const QUrl &folder, int modifiers) const
{
    if (modifiers & Qt::ControlModifier) {
        return Qt::CopyAction;
    }
    if (modifiers & Qt::ShiftModifier) {
        return Qt::MoveAction;
    }
    if (urls.isEmpty() || !folder.isLocalFile() || folder.scheme() == QStringLiteral("trash")) {
        return folder.scheme() == QStringLiteral("trash") ? Qt::MoveAction : Qt::CopyAction;
    }
    // Windows moves within a drive and copies between drives.
    const QStorageInfo target(folder.toLocalFile());
    for (const QUrl &url : urls) {
        if (!url.isLocalFile() || QStorageInfo(url.toLocalFile()).rootPath() != target.rootPath()) {
            return Qt::CopyAction;
        }
    }
    return Qt::MoveAction;
}

void DeskOps::drop(const QList<QUrl> &urls, const QUrl &folder, int action)
{
    if (urls.isEmpty()) {
        return;
    }
    if (folder.scheme() == QStringLiteral("trash")) {
        trash(urls);
        return;
    }
    QList<QUrl> moving;
    for (const QUrl &url : urls) {
        // Some apps put a title line among the addresses; it is not a place
        // to copy from.
        if (!url.isValid() || url.scheme().isEmpty()) {
            continue;
        }
        // Dropping a folder onto itself, or an item where it already is,
        // does nothing.
        if (action == Qt::MoveAction && KIO::upUrl(url).adjusted(QUrl::StripTrailingSlash) == folder.adjusted(QUrl::StripTrailingSlash)) {
            continue;
        }
        if (url.matches(folder, QUrl::StripTrailingSlash) || url.isParentOf(folder)) {
            continue;
        }
        moving.append(url);
    }
    if (!moving.isEmpty()) {
        transfer(moving, folder, action == Qt::MoveAction);
    }
}

QVariantMap DeskOps::dropChoices(const QList<QUrl> &urls, const QUrl &folder) const
{
    return DropMenu::choices(urls, folder, dropAction(urls, folder, 0) == Qt::MoveAction);
}

void DeskOps::transfer(const QList<QUrl> &urls, const QUrl &folder, bool move)
{
    if (urls.isEmpty()) {
        return;
    }
    KIO::CopyJob *job = move ? KIO::move(urls, folder, KIO::HideProgressInfo) : KIO::copy(urls, folder, KIO::HideProgressInfo);
    job->setUiDelegate(delegate());
    bool sameFolder = !move;
    for (const QUrl &url : urls) {
        if (KIO::upUrl(url).adjusted(QUrl::StripTrailingSlash) != folder.adjusted(QUrl::StripTrailingSlash)) {
            sameFolder = false;
        }
    }
    job->setAutoRename(sameFolder);
    auto made = std::make_shared<QList<QUrl>>();
    auto moved = std::make_shared<QList<std::pair<QUrl, QUrl>>>();
    connect(job, &KIO::CopyJob::copyingDone, this, [made, moved, urls](KIO::Job *, const QUrl &from, const QUrl &to, const QDateTime &, bool, bool) {
        made->append(to);
        // What is inside a moved folder goes back with the folder.
        if (urls.contains(from)) {
            moved->append(std::make_pair(to, from));
        }
    });
    connect(job, &KIO::CopyJob::copyingLinkDone, this, [made](KIO::Job *, const QUrl &, const QString &, const QUrl &to) {
        made->append(to);
    });
    connect(job, &KJob::result, this, [this, made, moved, move, folder] {
        if (move && !moved->isEmpty()) {
            remember(QStringLiteral("move"), *moved);
        } else if (!made->isEmpty()) {
            clearUndo();
        }
        QList<QUrl> top;
        for (const QUrl &url : std::as_const(*made)) {
            if (KIO::upUrl(url).adjusted(QUrl::StripTrailingSlash) == folder.adjusted(QUrl::StripTrailingSlash)) {
                top.append(url);
            }
        }
        if (!top.isEmpty()) {
            Q_EMIT created(folder, top, false);
        }
    });
    watchJob(job, move ? QCoreApplication::translate("DeskOps", "move files") : QCoreApplication::translate("DeskOps", "copy files"));
}

void DeskOps::trash(const QList<QUrl> &urls)
{
    bin(urls, true);
}

void DeskOps::bin(const QList<QUrl> &urls, bool undoable)
{
    if (urls.isEmpty()) {
        return;
    }
    QList<QUrl> local;
    QList<QUrl> other;
    for (const QUrl &url : urls) {
        (url.isLocalFile() ? local : other).append(url);
    }
    if (!local.isEmpty()) {
        auto job = KIO::trash(local, KIO::HideProgressInfo);
        job->setUiDelegate(delegate());
        if (!undoable) {
            watchUndo(job);
        }
        showProgress(job);
        // The job says where in the Recycle Bin each item went, which is
        // what putting it back needs.
        auto binned = std::make_shared<QList<std::pair<QUrl, QUrl>>>();
        connect(job, &KIO::CopyJob::copyingDone, this, [binned](KIO::Job *trashing, const QUrl &from, const QUrl &, const QDateTime &, bool, bool) {
            const QString now = trashing->metaData().value(QStringLiteral("trashURL-") + from.path());
            if (!now.isEmpty()) {
                binned->append(std::make_pair(QUrl(now), from));
            }
        });
        connect(job, &KJob::result, this, [this, job, local, binned, undoable] {
            if (undoable && !binned->isEmpty()) {
                remember(QStringLiteral("delete"), *binned);
            }
            if (!job->error() || job->error() == KIO::ERR_USER_CANCELED) {
                return;
            }
            QVariantMap prompt;
            prompt[QStringLiteral("kind")] = QStringLiteral("confirm");
            prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "Delete for good?");
            prompt[QStringLiteral("text")] = local.size() == 1
                ? QCoreApplication::translate("DeskOps", "This item cannot go to the Recycle Bin, so it would be deleted for good. You cannot undo this.")
                : QCoreApplication::translate("DeskOps", "These items cannot go to the Recycle Bin, so they would be deleted for good. You cannot undo this.");
            prompt[QStringLiteral("primary")] = QCoreApplication::translate("DeskOps", "Delete for good");
            ask(prompt, [this, local](const QString &choice, bool) {
                if (choice == QStringLiteral("primary")) {
                    auto del = KIO::del(local, KIO::HideProgressInfo);
                    watchJob(del, QCoreApplication::translate("DeskOps", "delete files"));
                }
            });
        });
    }
    if (!other.isEmpty()) {
        deleteForGood(other);
    }
}

void DeskOps::deleteForGood(const QList<QUrl> &urls)
{
    if (urls.isEmpty()) {
        return;
    }
    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("confirm");
    prompt[QStringLiteral("title")] = urls.size() == 1 ? QCoreApplication::translate("DeskOps", "Delete this item for good?") : QCoreApplication::translate("DeskOps", "Delete %1 items for good?").arg(urls.size());
    prompt[QStringLiteral("text")] = QCoreApplication::translate("DeskOps", "It will not go to the Recycle Bin, and you cannot undo this.");
    prompt[QStringLiteral("primary")] = QCoreApplication::translate("DeskOps", "Delete for good");
    ask(prompt, [this, urls](const QString &choice, bool) {
        if (choice == QStringLiteral("primary")) {
            clearUndo();
            auto job = KIO::del(urls, KIO::HideProgressInfo);
            watchJob(job, QCoreApplication::translate("DeskOps", "delete files"));
        }
    });
}

void DeskOps::emptyBin()
{
    QVariantMap prompt;
    prompt[QStringLiteral("kind")] = QStringLiteral("confirm");
    prompt[QStringLiteral("title")] = QCoreApplication::translate("DeskOps", "Empty the Recycle Bin?");
    prompt[QStringLiteral("text")] = m_binCount == 1 ? QCoreApplication::translate("DeskOps", "The item in the Recycle Bin will be deleted for good. You cannot undo this.")
                                                     : QCoreApplication::translate("DeskOps", "All %1 items in the Recycle Bin will be deleted for good. You cannot undo this.").arg(m_binCount);
    prompt[QStringLiteral("primary")] = QCoreApplication::translate("DeskOps", "Empty Recycle Bin");
    ask(prompt, [this](const QString &choice, bool) {
        if (choice == QStringLiteral("primary")) {
            auto job = KIO::emptyTrash();
            watchJob(job, QCoreApplication::translate("DeskOps", "empty the Recycle Bin"));
        }
    });
}

QString DeskOps::editableName(const QString &fileName, bool isDir) const
{
    return Format::visibleName(fileName, isDir, m_showExtensions);
}

void DeskOps::rename(const QUrl &url, const QString &fileName, bool isDir, const QString &typed)
{
    // A shortcut shows the name written inside it, so renaming one changes
    // that name and leaves the file as it is.
    if (url.isLocalFile() && !isDir && fileName.endsWith(QLatin1String(".desktop"))) {
        const QString name = typed.trimmed();
        KDesktopFile desktop(url.toLocalFile());
        if (name.isEmpty() || name == desktop.readName()) {
            return;
        }
        if (!QFileInfo(url.toLocalFile()).isWritable()) {
            Q_EMIT failed(QCoreApplication::translate("DeskOps", "You do not have permission to rename this shortcut."));
            return;
        }
        const QString before = desktop.readName();
        desktop.desktopGroup().writeEntry("Name", name);
        desktop.sync();
        if (!before.isEmpty()) {
            remember(QStringLiteral("rename"), {std::make_pair(url, url)}, before);
        } else {
            clearUndo();
        }
        Q_EMIT created(KIO::upUrl(url), {url}, false);
        return;
    }
    const QString visible = Format::visibleName(fileName, isDir, m_showExtensions);
    QString name = typed.trimmed();
    if (name.isEmpty() || name == visible) {
        return;
    }
    if (name.contains(QLatin1Char('/')) || name == QStringLiteral(".") || name == QStringLiteral("..")) {
        Q_EMIT failed(QCoreApplication::translate("DeskOps", "A name cannot contain / or be just dots. Try a different name."));
        return;
    }
    // The extension hidden from view stays on the file.
    name += fileName.mid(visible.size());
    const QUrl folder = KIO::upUrl(url);
    const QUrl target = childUrl(folder, name);
    if (target.isLocalFile() && QFileInfo::exists(target.toLocalFile()) && target.toLocalFile().compare(url.toLocalFile(), Qt::CaseSensitive) != 0) {
        Q_EMIT failed(QCoreApplication::translate("DeskOps", "There is already an item called \"%1\" here. Pick a different name.").arg(typed.trimmed()));
        return;
    }
    auto job = KIO::moveAs(url, target, KIO::HideProgressInfo);
    job->setUiDelegate(delegate());
    connect(job, &KJob::result, this, [this, job, folder, target, url] {
        if (!job->error()) {
            remember(QStringLiteral("rename"), {std::make_pair(target, url)});
            Q_EMIT created(folder, {target}, false);
        }
    });
    watchJob(job, QCoreApplication::translate("DeskOps", "rename this"));
}

void DeskOps::remember(const QString &kind, const QList<std::pair<QUrl, QUrl>> &items, const QString &name)
{
    m_undo.append(UndoStep{kind, items, name});
    // Further back than anyone retraces their steps.
    while (m_undo.size() > 20) {
        m_undo.removeFirst();
    }
    Q_EMIT undoChanged();
}

void DeskOps::rememberNew(const QString &kind, const QList<QUrl> &urls)
{
    QList<std::pair<QUrl, QUrl>> items;
    for (const QUrl &url : urls) {
        items.append(std::make_pair(url, QUrl()));
    }
    remember(kind, items);
}

void DeskOps::clearUndo()
{
    if (!m_undo.isEmpty()) {
        m_undo.clear();
        Q_EMIT undoChanged();
    }
}

void DeskOps::watchUndo(KJob *job)
{
    ++m_undoing;
    connect(job, &KJob::result, this, [this, job] {
        --m_undoing;
        if (job->error()) {
            clearUndo();
        }
        if (m_undoing == 0 && m_undoAgain) {
            m_undoAgain = false;
            undo();
        }
    });
}

void DeskOps::undo()
{
    if (m_undoing > 0) {
        m_undoAgain = true;
        return;
    }
    if (m_undo.isEmpty()) {
        return;
    }
    const UndoStep step = m_undo.takeLast();
    const QString kind = step.kind;
    const QList<std::pair<QUrl, QUrl>> steps = step.items;
    const QString name = step.name;
    Q_EMIT undoChanged();

    if (kind == QLatin1String("folder") || kind == QLatin1String("file") || kind == QLatin1String("shortcut")) {
        QList<QUrl> made;
        for (const auto &item : steps) {
            // One moved or deleted since has nothing left to take back.
            const QFileInfo info(item.first.toLocalFile());
            if (item.first.isLocalFile() && (info.exists() || info.isSymLink())) {
                made.append(item.first);
            }
        }
        bin(made, false);
        return;
    }
    if (kind == QLatin1String("delete")) {
        QList<QUrl> binned;
        QList<QUrl> back;
        for (const auto &item : steps) {
            binned.append(item.first);
            back.append(item.second);
        }
        auto job = KIO::restoreFromTrash(binned);
        job->setUiDelegate(delegate());
        watchUndo(job);
        connect(job, &KJob::result, this, [this, job, back] {
            if (!job->error()) {
                Q_EMIT created(KIO::upUrl(back.constFirst()), back, false);
            }
        });
        watchJob(job, QCoreApplication::translate("DeskOps", "move files"));
        return;
    }
    if (!name.isEmpty()) {
        const QUrl url = steps.constFirst().first;
        if (!QFileInfo(url.toLocalFile()).isWritable()) {
            Q_EMIT failed(QCoreApplication::translate("DeskOps", "You do not have permission to rename this shortcut."));
            return;
        }
        KDesktopFile desktop(url.toLocalFile());
        desktop.desktopGroup().writeEntry("Name", name);
        desktop.sync();
        Q_EMIT created(KIO::upUrl(url), {url}, false);
        return;
    }
    for (const auto &item : steps) {
        const QUrl was = item.second;
        auto job = KIO::moveAs(item.first, was, KIO::HideProgressInfo);
        job->setUiDelegate(delegate());
        watchUndo(job);
        connect(job, &KJob::result, this, [this, job, was] {
            if (!job->error()) {
                Q_EMIT created(KIO::upUrl(was), {was}, false);
            }
        });
        watchJob(job, kind == QLatin1String("rename") ? QCoreApplication::translate("DeskOps", "rename this") : QCoreApplication::translate("DeskOps", "move files"));
    }
}

QString DeskOps::uniqueName(const QUrl &folder, const QString &base, const QString &suffix) const
{
    if (!folder.isLocalFile()) {
        return base + suffix;
    }
    const QDir dir(folder.toLocalFile());
    QString name = base + suffix;
    for (int n = 2; dir.exists(name); ++n) {
        name = QStringLiteral("%1 (%2)%3").arg(base).arg(n).arg(suffix);
    }
    return name;
}

void DeskOps::newFolder(const QUrl &folder)
{
    const QUrl url = childUrl(folder, uniqueName(folder, QCoreApplication::translate("DeskOps", "New folder"), QString()));
    auto job = KIO::mkdir(url);
    connect(job, &KJob::result, this, [this, job, folder, url] {
        if (!job->error()) {
            rememberNew(QStringLiteral("folder"), {url});
            Q_EMIT created(folder, {url}, true);
        }
    });
    watchJob(job, QCoreApplication::translate("DeskOps", "make a folder"));
}

KJobUiDelegate *DeskOps::delegate()
{
    // KIO finds the question asker as a direct child of the job's delegate.
    auto ui = new KJobUiDelegate(KJobUiDelegate::Flags{});
    new DeskAsker(ui);
    new DeskOpenWithAsker(ui);
    new DeskUntrustedAsker(ui);
    return ui;
}

void DeskOps::reportLaunch(KJob *job)
{
    connect(job, &KJob::result, this, [this](KJob *job) {
        if (job->error() == 0 || job->error() == KIO::ERR_USER_CANCELED) {
            return;
        }
        QString message = job->errorString();
        if (job->error() == KIO::ERR_DOES_NOT_EXIST) {
            message = QCoreApplication::translate("DeskOps", "The item is no longer there. It may have been moved or deleted.");
        } else if (message.isEmpty()) {
            message = QCoreApplication::translate("DeskOps", "Wild OS could not open this.");
        }
        Q_EMIT failed(message);
    });
}

void DeskOps::bringForward(QWindow *window, QWindow *from)
{
    if (!window) {
        return;
    }
    if (KWindowSystem::isPlatformX11()) {
        KX11Extras::forceActiveWindow(window->winId());
        return;
    }
    if (KWindowSystem::isPlatformWayland() && from) {
        // The token is asked for on behalf of the desktop, which had the
        // click or key press that led here.
        const quint32 serial = KWaylandExtras::lastInputSerial(from);
        auto connection = std::make_shared<QMetaObject::Connection>();
        *connection = connect(KWaylandExtras::self(), &KWaylandExtras::xdgActivationTokenArrived, this,
                              [connection, serial, window = QPointer<QWindow>(window)](int arrived, const QString &token) {
                                  if (quint32(arrived) != serial) {
                                      return;
                                  }
                                  QObject::disconnect(*connection);
                                  if (window) {
                                      KWindowSystem::setCurrentXdgActivationToken(token);
                                      KWindowSystem::activateWindow(window);
                                  }
                              });
        KWaylandExtras::requestXdgActivationToken(from, serial, QString());
        return;
    }
    window->requestActivate();
}
