// The parts of FileOps behind the file menu and Properties that
// DialogFileMenu.dc.html added: Compress to ZIP file, Send to, Pin to Start,
// network sharing and the Properties dialog's OK.

#include "fileops.h"

#include "drives.h"
#include "extractjob.h"
#include "format.h"
#include "linkeddevices.h"
#include "settings.h"
#include "zipjob.h"

#include <KApplicationTrader>
#include <KIO/CommandLauncherJob>
#include <KIO/CopyJob>
#include <KIO/JobTracker>
#include <KJobTrackerInterface>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QWindow>

namespace
{
QString folderPath(const QUrl &folder, const QString &name)
{
    return folder.path() + (folder.path().endsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) + name;
}

bool bluetoothPresent()
{
    return !QDir(QStringLiteral("/sys/class/bluetooth")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System).isEmpty()
        && !QStandardPaths::findExecutable(QStringLiteral("bluedevil-sendfile")).isEmpty();
}

bool mailPresent()
{
    return !QStandardPaths::findExecutable(QStringLiteral("xdg-email")).isEmpty()
        && KApplicationTrader::preferredService(QStringLiteral("x-scheme-handler/mailto"));
}

// Samba user shares: what Windows calls sharing a folder on the network.
// They need Samba installed and the usershare directory it creates.
bool sambaPresent()
{
    return !QStandardPaths::findExecutable(QStringLiteral("net")).isEmpty() && QDir(QStringLiteral("/var/lib/samba/usershares")).exists();
}

QString runNet(const QStringList &args, QString *error = nullptr)
{
    QProcess net;
    net.start(QStringLiteral("net"), QStringList{QStringLiteral("usershare")} + args);
    if (!net.waitForFinished(8000) || net.exitCode() != 0) {
        if (error) {
            *error = QString::fromLocal8Bit(net.readAllStandardError()).trimmed();
        }
        return QString();
    }
    return QString::fromLocal8Bit(net.readAllStandardOutput());
}

// The share's name and path for each of this account's user shares.
QList<QPair<QString, QString>> userShares()
{
    QList<QPair<QString, QString>> shares;
    QString name;
    const QStringList lines = runNet({QStringLiteral("info")}).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString text = line.trimmed();
        if (text.startsWith(QLatin1Char('[')) && text.endsWith(QLatin1Char(']'))) {
            name = text.mid(1, text.size() - 2);
        } else if (text.startsWith(QLatin1String("path=")) && !name.isEmpty()) {
            shares.append({name, QDir::cleanPath(text.mid(5))});
        }
    }
    return shares;
}
}

bool FileOps::canWriteIn(const QUrl &folder) const
{
    return folder.isLocalFile() && QFileInfo(folder.toLocalFile()).isWritable();
}

void FileOps::compress(const QList<QUrl> &urls)
{
    compressAs(urls, QStringLiteral("zip"));
}

void FileOps::compressAs(const QList<QUrl> &urls, const QString &format)
{
    if (urls.isEmpty() || !urls.constFirst().isLocalFile()) {
        return;
    }
    static const QStringList formats = {QStringLiteral("zip"), QStringLiteral("7z"), QStringLiteral("tar")};
    if (!formats.contains(format)) {
        return;
    }
    // Named after the item, as File Explorer does: "Budget 2026.zip".
    const QFileInfo first(urls.constFirst().toLocalFile());
    const QString base = first.isDir() ? first.fileName() : first.completeBaseName().isEmpty() ? first.fileName() : first.completeBaseName();
    const QUrl folder = QUrl::fromLocalFile(first.absolutePath());
    if (!QFileInfo(first.absolutePath()).isWritable()) {
        Q_EMIT failed(format == QLatin1String("zip")
                ? QCoreApplication::translate("FileOps", "You cannot save in this folder, so the ZIP file has nowhere to go. Copy the items somewhere of yours first.")
                : QCoreApplication::translate("FileOps", "You cannot save in this folder, so the compressed file has nowhere to go. Copy the items somewhere of yours first."));
        return;
    }
    QUrl target = folder;
    target.setPath(folderPath(folder, uniqueName(folder, base, QLatin1Char('.') + format)));

    auto job = new ZipJob(urls, target, format, this);
    if (auto tracker = KIO::getJobTracker()) {
        tracker->registerJob(job);
    }
    connect(job, &KJob::result, this, [this, job, folder, target] {
        if (job->error() == 0) {
            // Windows leaves the new archive selected with its name ready
            // to change.
            Q_EMIT created(folder, {target}, true);
        } else if (job->error() != KJob::KilledJobError) {
            Q_EMIT failed(job->errorText());
        }
    });
    job->start();
}

bool FileOps::canUseArchive() const
{
    return !QStandardPaths::findExecutable(QStringLiteral("wildos-archive")).isEmpty();
}

bool FileOps::areArchives(const QList<QUrl> &urls) const
{
    // The types Archive opens, by their contents first and then by name, so
    // a .tgz or a .zip with an odd ending is still found.
    static const QStringList types = {
        QStringLiteral("application/zip"), QStringLiteral("application/x-7z-compressed"), QStringLiteral("application/vnd.rar"),
        QStringLiteral("application/x-tar"), QStringLiteral("application/x-compressed-tar"), QStringLiteral("application/x-bzip2-compressed-tar"),
        QStringLiteral("application/x-bzip-compressed-tar"), QStringLiteral("application/x-xz-compressed-tar"),
        QStringLiteral("application/x-zstd-compressed-tar"), QStringLiteral("application/x-lzma-compressed-tar"), QStringLiteral("application/gzip"),
        QStringLiteral("application/x-bzip2"), QStringLiteral("application/x-bzip"), QStringLiteral("application/x-xz"),
        QStringLiteral("application/zstd"), QStringLiteral("application/x-lzma"), QStringLiteral("application/x-cpio"),
        QStringLiteral("application/vnd.ms-cab-compressed"), QStringLiteral("application/x-lha"),
    };
    if (urls.isEmpty()) {
        return false;
    }
    static QMimeDatabase db;
    for (const QUrl &url : urls) {
        if (!url.isLocalFile()) {
            return false;
        }
        const QFileInfo info(url.toLocalFile());
        if (!info.isFile()) {
            return false;
        }
        const QMimeType mime = db.mimeTypeForFile(info);
        const bool known = std::any_of(types.cbegin(), types.cend(), [&](const QString &type) {
            return mime.inherits(type);
        });
        if (!known) {
            return false;
        }
    }
    return true;
}

void FileOps::compressWith(const QList<QUrl> &urls)
{
    QStringList args{QStringLiteral("--compress")};
    for (const QUrl &url : urls) {
        if (url.isLocalFile()) {
            args.append(url.toLocalFile());
        }
    }
    if (!QProcess::startDetached(QStringLiteral("wildos-archive"), args)) {
        Q_EMIT failed(QCoreApplication::translate("FileOps", "Archive could not be opened."));
    }
}

void FileOps::extractHere(const QList<QUrl> &urls)
{
    QStringList args{QStringLiteral("--extract-here")};
    for (const QUrl &url : urls) {
        if (url.isLocalFile()) {
            args.append(url.toLocalFile());
        }
    }
    if (args.size() < 2) {
        return;
    }
    if (!QFileInfo(QFileInfo(urls.value(0).toLocalFile()).absolutePath()).isWritable()) {
        Q_EMIT failed(QCoreApplication::translate("FileOps", "You cannot save in this folder, so there is nowhere to extract to. Copy the archive somewhere of yours first."));
        return;
    }
    // Archive asks for a password and what to do when the folder is already
    // there; without it Files does the extracting.
    if (canUseArchive()) {
        if (QProcess::startDetached(QStringLiteral("wildos-archive"), args)) {
            return;
        }
    }
    for (const QString &path : args.mid(1)) {
        startExtract(path, QFileInfo(path).absolutePath(), true, false);
    }
}

namespace
{
// "Holiday photos" for Holiday photos.zip and Holiday photos.tar.gz.
QString archiveBaseName(const QString &path)
{
    static QMimeDatabase db;
    const QString name = QFileInfo(path).fileName();
    const QString suffix = db.suffixForFileName(name);
    QString base = suffix.isEmpty() ? QFileInfo(path).completeBaseName() : name.chopped(suffix.size() + 1);
    if (base.isEmpty() || base.startsWith(QLatin1Char('.'))) {
        base = name;
    }
    return base;
}

QString expandPath(const QString &typed, const QString &relativeTo)
{
    QString path = typed.trimmed();
    if (path == QLatin1String("~") || path.startsWith(QLatin1String("~/"))) {
        path = QDir::homePath() + path.mid(1);
    } else if (path.startsWith(QLatin1String("file:"))) {
        path = QUrl(path).toLocalFile();
    }
    if (path.isEmpty()) {
        return QString();
    }
    return QDir::cleanPath(QDir(relativeTo).absoluteFilePath(path));
}
}

QString FileOps::extractDestination(const QUrl &archive) const
{
    // Beside the archive, as File Explorer suggests, or in Downloads when
    // that folder cannot be saved in (a disc, someone else's folder).
    const QString path = archive.toLocalFile();
    QString folder = QFileInfo(path).absolutePath();
    if (!QFileInfo(folder).isWritable()) {
        folder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    }
    return QDir(folder).filePath(archiveBaseName(path));
}

QVariantMap FileOps::checkExtractDestination(const QUrl &archive, const QString &typed) const
{
    const QString path = expandPath(typed, QFileInfo(archive.toLocalFile()).absolutePath());
    QVariantMap check{{QStringLiteral("ok"), false}, {QStringLiteral("path"), path}};
    if (path.isEmpty()) {
        check[QStringLiteral("error")] = QCoreApplication::translate("FileOps", "Type the folder to extract the files to.");
        return check;
    }
    const QFileInfo info(path);
    if (info.exists() && !info.isDir()) {
        check[QStringLiteral("error")] = QCoreApplication::translate("FileOps", "There is a file with that name. Choose a folder.");
        return check;
    }
    // The nearest folder that is already there has to take new things.
    QFileInfo existing = info;
    while (!existing.exists() && existing.absoluteFilePath() != QDir::rootPath()) {
        existing = QFileInfo(existing.absolutePath());
    }
    if (!existing.isDir() || !existing.isWritable()) {
        check[QStringLiteral("error")] = QCoreApplication::translate("FileOps", "You cannot save in this folder. Choose one of yours, such as Downloads.");
        return check;
    }
    check[QStringLiteral("ok")] = true;
    return check;
}

void FileOps::chooseExtractFolder(QObject *window, const QString &start)
{
    QString from = start;
    while (!from.isEmpty() && !QFileInfo(from).isDir() && from != QDir::rootPath()) {
        from = QFileInfo(from).absolutePath();
    }
    auto *dialog = new QFileDialog(nullptr, QCoreApplication::translate("FileOps", "Extract to"), from.isEmpty() ? QDir::homePath() : from);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(QFileDialog::Directory);
    dialog->setOption(QFileDialog::ShowDirsOnly);
    dialog->setAcceptMode(QFileDialog::AcceptOpen);
    connect(dialog, &QFileDialog::urlSelected, this, [this](const QUrl &url) {
        if (url.isLocalFile()) {
            Q_EMIT extractFolderChosen(url.toLocalFile());
        }
    });
    if (auto *parent = qobject_cast<QWindow *>(window)) {
        dialog->winId();
        if (dialog->windowHandle()) {
            dialog->windowHandle()->setTransientParent(parent);
        }
    }
    dialog->open();
}

void FileOps::extractAll(const QUrl &archive, const QString &destination, bool show)
{
    const QVariantMap check = checkExtractDestination(archive, destination);
    if (!check.value(QStringLiteral("ok")).toBool()) {
        Q_EMIT failed(check.value(QStringLiteral("error")).toString());
        return;
    }
    startExtract(archive.toLocalFile(), check.value(QStringLiteral("path")).toString(), false, show);
}

void FileOps::startExtract(const QString &archive, const QString &destination, bool here, bool show)
{
    // Everything is unpacked into an empty hidden folder first, on the same
    // drive as where it ends up, then moved into place in one go: a
    // cancelled or failed extraction leaves nothing half done, and Extract
    // here can tell whether the archive holds one folder (which goes
    // straight in) or loose files (which get a folder of their own).
    const bool merge = !here && QFileInfo(destination).isDir();
    const QString base = here || merge ? destination : QFileInfo(destination).absolutePath();
    if (!QDir().mkpath(base)) {
        Q_EMIT failed(QCoreApplication::translate("FileOps", "You cannot save in this folder, so there is nowhere to extract to. Copy the archive somewhere of yours first."));
        return;
    }
    QTemporaryDir temp(QDir(base).filePath(QStringLiteral(".extracting-XXXXXX")));
    if (!temp.isValid()) {
        Q_EMIT failed(QCoreApplication::translate("FileOps", "You cannot save in this folder, so there is nowhere to extract to. Copy the archive somewhere of yours first."));
        return;
    }
    temp.setAutoRemove(false);
    const QString into = temp.path();

    auto job = new ExtractJob(archive, into, this);
    if (auto tracker = KIO::getJobTracker()) {
        tracker->registerJob(job);
    }
    connect(job, &KJob::result, this, [this, job, archive, destination, base, into, here, merge, show] {
        if (job->error() == KJob::KilledJobError) {
            return;
        }
        if (job->error() == ExtractJob::PasswordNeeded) {
            Q_EMIT failed(canUseArchive()
                    ? QCoreApplication::translate("FileOps", "%1 is protected with a password. Open it in Archive to type the password.").arg(QFileInfo(archive).fileName())
                    : QCoreApplication::translate("FileOps", "%1 is protected with a password, which Files cannot open. The Archive app can.").arg(QFileInfo(archive).fileName()));
            return;
        }
        if (job->error()) {
            Q_EMIT failedInDetail(job->errorText(), job->detail());
            return;
        }
        QDir dir(into);
        const QStringList top = dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        if (top.isEmpty()) {
            dir.removeRecursively();
            Q_EMIT notice(QCoreApplication::translate("FileOps", "There was nothing in %1 to extract.").arg(QFileInfo(archive).fileName()));
            return;
        }
        const QUrl baseUrl = QUrl::fromLocalFile(base);
        const auto done = [this, show](const QUrl &folder, const QUrl &result) {
            if (show) {
                Q_EMIT showFolder(result);
            } else {
                Q_EMIT created(folder, {result}, false);
            }
        };
        if (here) {
            QString target;
            if (top.size() == 1) {
                const QFileInfo only(dir.filePath(top.constFirst()));
                const QString suffix = only.isDir() || only.completeSuffix().isEmpty() ? QString() : QLatin1Char('.') + only.suffix();
                target = QDir(base).filePath(uniqueName(baseUrl, top.constFirst().chopped(suffix.size()), suffix));
                QFile::rename(only.absoluteFilePath(), target);
                dir.removeRecursively();
            } else {
                target = QDir(base).filePath(uniqueName(baseUrl, archiveBaseName(archive), QString()));
                QDir().rename(into, target);
            }
            Q_EMIT created(baseUrl, {QUrl::fromLocalFile(target)}, false);
            return;
        }
        if (!merge) {
            if (!QDir().rename(into, destination)) {
                dir.removeRecursively();
                Q_EMIT failed(QCoreApplication::translate("FileOps", "You cannot save in this folder, so there is nowhere to extract to. Copy the archive somewhere of yours first."));
                return;
            }
            done(QUrl::fromLocalFile(QFileInfo(destination).absolutePath()), QUrl::fromLocalFile(destination));
            return;
        }
        // Into a folder that is already there: a move, which asks about
        // anything with the same name as a copy does.
        QList<QUrl> items;
        for (const QString &name : top) {
            items.append(QUrl::fromLocalFile(dir.filePath(name)));
        }
        auto move = KIO::move(items, QUrl::fromLocalFile(destination));
        move->setUiDelegate(delegate());
        connect(move, &KJob::result, this, [move, into, destination, done] {
            QDir(into).removeRecursively();
            if (!move->error()) {
                done(QUrl::fromLocalFile(QFileInfo(destination).absolutePath()), QUrl::fromLocalFile(destination));
            }
        });
        watchJob(move, QCoreApplication::translate("FileOps", "extract"));
    });
    job->start();
}

QVariantList FileOps::sendTargets(const QList<QUrl> &urls) const
{
    QVariantList list;
    if (urls.isEmpty()) {
        return list;
    }
    bool local = true;
    bool onlyFiles = true;
    for (const QUrl &url : urls) {
        local = local && url.isLocalFile();
        onlyFiles = onlyFiles && url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile();
    }
    const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (local && !desktop.isEmpty() && QDir::cleanPath(desktop) != QDir::homePath() && QFileInfo(desktop).isDir()) {
        list.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("desktop")}, {QStringLiteral("text"), QCoreApplication::translate("FileOps", "Desktop (create shortcut)")},
                                {QStringLiteral("icon"), QStringLiteral("desktop")}});
    }
    if (local) {
        list.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("zip")}, {QStringLiteral("text"), QCoreApplication::translate("FileOps", "Compressed (zipped) folder")},
                                {QStringLiteral("icon"), QStringLiteral("zip")}});
    }
    // Mail and Bluetooth carry files, not folders; each appears only when
    // the computer can actually do it.
    if (onlyFiles && mailPresent()) {
        list.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("mail")}, {QStringLiteral("text"), QCoreApplication::translate("FileOps", "Mail recipient")},
                                {QStringLiteral("icon"), QStringLiteral("mail")}});
    }
    if (onlyFiles && bluetoothPresent()) {
        list.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("bluetooth")}, {QStringLiteral("text"), QCoreApplication::translate("FileOps", "Bluetooth device")},
                                {QStringLiteral("icon"), QStringLiteral("bluetooth")}});
    }
    // Linked phones and PCs by name, then a PC nearby that is not linked,
    // which is asked first (wildos-link).
    if (onlyFiles && LinkedDevices::installed()) {
        list.append(LinkedDevices::sendTargets());
        list.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("nearby")},
                                {QStringLiteral("text"), QCoreApplication::translate("FileOps", "PC nearby…")},
                                {QStringLiteral("icon"), QStringLiteral("send")}});
    }
    const auto drives = Drives::instance()->list();
    for (const Drive &drive : drives) {
        if (drive.removable && drive.mounted && !drive.mountPath.isEmpty()) {
            list.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("drive")}, {QStringLiteral("text"), drive.name},
                                    {QStringLiteral("themeIcon"), drive.themeIcon + QStringLiteral(",drive-removable-media")},
                                    {QStringLiteral("target"), QUrl::fromLocalFile(drive.mountPath)}});
        }
    }
    return list;
}

void FileOps::sendTo(const QList<QUrl> &urls, const QString &kind, const QUrl &target)
{
    if (urls.isEmpty()) {
        return;
    }
    if (kind == QLatin1String("desktop")) {
        createShortcuts(urls, QUrl::fromLocalFile(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)));
        Q_EMIT notice(urls.size() == 1 ? QCoreApplication::translate("FileOps", "Shortcut added to the desktop") : QCoreApplication::translate("FileOps", "Shortcuts added to the desktop"));
    } else if (kind == QLatin1String("zip")) {
        compress(urls);
    } else if (kind == QLatin1String("mail")) {
        QStringList args;
        for (const QUrl &url : urls) {
            args << QStringLiteral("--attach") << url.toLocalFile();
        }
        if (!QProcess::startDetached(QStringLiteral("xdg-email"), args)) {
            Q_EMIT failed(QCoreApplication::translate("FileOps", "Your mail app could not be opened."));
        }
    } else if (kind == QLatin1String("bluetooth")) {
        QStringList args;
        for (const QUrl &url : urls) {
            args << QStringLiteral("-f") << url.toLocalFile();
        }
        if (!QProcess::startDetached(QStringLiteral("bluedevil-sendfile"), args)) {
            Q_EMIT failed(QCoreApplication::translate("FileOps", "Bluetooth could not be started."));
        }
    } else if (kind == QLatin1String("linked") && target.scheme() == QLatin1String("wildos-link")) {
        const int sent = LinkedDevices::send(target.path(), urls);
        if (sent == 0) {
            Q_EMIT failed(QCoreApplication::translate("FileOps", "The files did not go. Check the device is connected with Send files on."));
        } else if (sent < urls.size()) {
            Q_EMIT failed(QCoreApplication::translate("FileOps", "Some files did not go. Only files on this PC can be sent."));
        }
    } else if (kind == QLatin1String("drive") && target.isValid()) {
        drop(urls, target, Qt::CopyAction);
    }
}

bool FileOps::canPinToStart() const
{
    auto bus = QDBusConnection::sessionBus().interface();
    if (!bus) {
        return false;
    }
    const QString service = QStringLiteral("org.kde.ActivityManager");
    return bus->isServiceRegistered(service) || bus->activatableServiceNames().value().contains(service);
}

void FileOps::pinToStart(const QList<QUrl> &urls)
{
    // Start's pinned apps are the activity manager's favourites, the list
    // Start's own "Pin to Start" adds to (org.wildos.start main.qml uses
    // Kicker's KAStats favourites model). Files and folders are linked under
    // the documents agent, which that model lists alongside apps.
    for (const QUrl &url : urls) {
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.ActivityManager"), QStringLiteral("/ActivityManager/Resources/Linking"),
                                                      QStringLiteral("org.kde.ActivityManager.ResourcesLinking"), QStringLiteral("LinkResourceToActivity"));
        message << QStringLiteral("org.kde.plasma.favorites.documents") << url.toString() << QStringLiteral(":global");
        const QDBusMessage reply = QDBusConnection::sessionBus().call(message, QDBus::Block, 3000);
        if (reply.type() == QDBusMessage::ErrorMessage) {
            Q_EMIT failed(QCoreApplication::translate("FileOps", "Start could not be reached, so nothing was pinned. Try again in a moment."));
            return;
        }
    }
    Q_EMIT notice(QCoreApplication::translate("FileOps", "Pinned to Start"));
}

void FileOps::openSharingSettings() const
{
    auto job = new KIO::CommandLauncherJob(QStringLiteral("wildos-settings"), {QStringLiteral("--page"), QStringLiteral("firewall")});
    job->setDesktopName(QStringLiteral("org.wildos.settings"));
    job->start();
}

QVariantMap FileOps::networkShare(const QUrl &folder) const
{
    QVariantMap state{{QStringLiteral("available"), sambaPresent()}, {QStringLiteral("shared"), false},
                      {QStringLiteral("computer"), QSysInfo::machineHostName()}};
    if (!state.value(QStringLiteral("available")).toBool() || !folder.isLocalFile()) {
        return state;
    }
    const QString path = QDir::cleanPath(folder.toLocalFile());
    const auto shares = userShares();
    for (const auto &share : shares) {
        if (share.second == path) {
            state[QStringLiteral("shared")] = true;
            state[QStringLiteral("name")] = share.first;
        }
    }
    return state;
}

void FileOps::setNetworkShare(const QUrl &folder, bool shared)
{
    const QString path = QDir::cleanPath(folder.toLocalFile());
    QString error;
    if (shared) {
        // Share names cannot hold these characters; the folder's own name
        // without them is what other computers see.
        QString name = QFileInfo(path).fileName();
        static const QString banned = QStringLiteral("%<>*?|/\\+=;:\",");
        for (const QChar c : banned) {
            name.remove(c);
        }
        if (name.isEmpty()) {
            name = QStringLiteral("Shared");
        }
        const auto shares = userShares();
        QString unique = name;
        for (int n = 2; std::any_of(shares.cbegin(), shares.cend(), [&unique](const auto &s) { return s.first.compare(unique, Qt::CaseInsensitive) == 0; }); ++n) {
            unique = QStringLiteral("%1 %2").arg(name).arg(n);
        }
        runNet({QStringLiteral("add"), unique, path, QString(), QStringLiteral("Everyone:R"), QStringLiteral("guest_ok=n")}, &error);
    } else {
        const auto shares = userShares();
        for (const auto &share : shares) {
            if (share.second == path) {
                runNet({QStringLiteral("delete"), share.first}, &error);
            }
        }
    }
    if (!error.isEmpty()) {
        Q_EMIT failed(QCoreApplication::translate("FileOps", "Network sharing did not change. Your account may need to be allowed to share folders (the sambashare group)."));
    }
}

void FileOps::applyProperties(const QUrl &url, const QString &fileName, bool isDir, const QString &typed, bool hidden)
{
    // The name as typed keeps the extension hidden from view, and Hidden
    // is a leading dot, as on every Linux system.
    const QString visible = Format::visibleName(fileName, isDir, Settings::instance()->showExtensions());
    QString name = typed.trimmed().isEmpty() ? visible : typed.trimmed();
    if (name.contains(QLatin1Char('/'))) {
        Q_EMIT failed(QCoreApplication::translate("FileOps", "A name cannot contain /. Try a different name."));
        return;
    }
    name += fileName.mid(visible.size());
    while (name.startsWith(QLatin1Char('.'))) {
        name.remove(0, 1);
    }
    if (name.isEmpty()) {
        Q_EMIT failed(QCoreApplication::translate("FileOps", "A name cannot be just dots. Try a different name."));
        return;
    }
    if (hidden) {
        name.prepend(QLatin1Char('.'));
    }
    if (name == fileName) {
        return;
    }
    const QUrl folder = KIO::upUrl(url);
    QUrl target = folder;
    target.setPath(folderPath(folder, name));
    if (target.isLocalFile() && QFileInfo::exists(target.toLocalFile())) {
        Q_EMIT failed(QCoreApplication::translate("FileOps", "There is already an item called \"%1\" here. Pick a different name.").arg(name));
        return;
    }
    auto job = KIO::moveAs(url, target, KIO::HideProgressInfo);
    job->setUiDelegate(delegate());
    connect(job, &KJob::result, this, [this, job, folder, target] {
        if (!job->error()) {
            Q_EMIT created(folder, {target}, false);
        }
    });
    watchJob(job, QCoreApplication::translate("FileOps", "rename this"));
}
