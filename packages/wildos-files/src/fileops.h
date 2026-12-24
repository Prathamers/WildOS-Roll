#pragma once

#include "shortcuts.h"

#include <KIO/AskUserActionInterface>
#include <KIO/OpenWithHandlerInterface>
#include <KIO/UntrustedProgramHandlerInterface>
#include <QHash>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQmlEngine>
#include <QSet>
#include <QUrl>
#include <QVariantMap>

#include <optional>

class KCoreDirLister;
class KJob;
class KJobUiDelegate;
class Sharer;
namespace KIO
{
class CopyJob;
}

// Answers KIO's questions (a name clash while copying, a file it cannot
// read) through Files' own dialogs instead of KDE's widget dialogs.
class Asker : public KIO::AskUserActionInterface
{
    Q_OBJECT

public:
    explicit Asker(QObject *parent);

    void askUserRename(KJob *job, const QString &title, const QUrl &src, const QUrl &dest, KIO::RenameDialog_Options options,
                       KIO::filesize_t sizeSrc, KIO::filesize_t sizeDest, const QDateTime &ctimeSrc, const QDateTime &ctimeDest,
                       const QDateTime &mtimeSrc, const QDateTime &mtimeDest) override;
    void askUserSkip(KJob *job, KIO::SkipDialog_Options options, const QString &errorText) override;
    void askUserDelete(const QList<QUrl> &urls, DeletionType deletionType, ConfirmationType confirmationType, QWidget *parent) override;
    void requestUserMessageBox(MessageDialogType type, const QString &text, const QString &title, const QString &primaryActionText,
                               const QString &secondaryActionText, const QString &primaryActionIconName, const QString &secondaryActionIconName,
                               const QString &dontAskAgainName, const QString &details, QWidget *parent) override;
    void askIgnoreSslErrors(const QVariantMap &sslErrorData, QWidget *parent) override;

private:
    // Files' own in-window question, for when the system clash dialog
    // (wildos-portal) is not there.
    void askInWindow(KJob *job, const QString &title, const QUrl &src, const QUrl &dest, KIO::RenameDialog_Options options,
                     KIO::filesize_t sizeSrc, KIO::filesize_t sizeDest, const QDateTime &ctimeSrc, const QDateTime &ctimeDest,
                     const QDateTime &mtimeSrc, const QDateTime &mtimeDest);
    static QUrl keepBothUrl(const QUrl &dest, bool isDir);
};

// "Open with" for a file no app claims: Files' own chooser instead of
// KOpenWithDialog. The job is let go and the chooser opens the file.
class OpenWithAsker : public KIO::OpenWithHandlerInterface
{
    Q_OBJECT

public:
    explicit OpenWithAsker(QObject *parent);
    void promptUserForApplication(KJob *job, const QList<QUrl> &urls, const QString &mimeType) override;
};

// A shortcut (.desktop file) that is not marked as trusted: asked in a
// Wild OS dialog rather than KIO's widget one.
class UntrustedAsker : public KIO::UntrustedProgramHandlerInterface
{
    Q_OBJECT

public:
    explicit UntrustedAsker(QObject *parent);
    void showUntrustedProgramWarning(KJob *job, const QString &programName) override;
};

// Everything Files does to files: open, copy, move, rename, delete,
// restore, share. One instance serves every window.
class FileOps : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool canPaste READ canPaste NOTIFY clipboardChanged)
    Q_PROPERTY(int binCount READ binCount NOTIFY binCountChanged)
    Q_PROPERTY(QVariantMap prompt READ prompt NOTIFY promptChanged)
    Q_PROPERTY(QObject *activeWindow READ activeWindow WRITE setActiveWindow NOTIFY activeWindowChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoChanged)
    Q_PROPERTY(QString undoText READ undoText NOTIFY undoChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY undoChanged)
    Q_PROPERTY(QString redoText READ redoText NOTIFY undoChanged)

public:
    static FileOps *instance();
    static FileOps *create(QQmlEngine *, QJSEngine *);

    bool canPaste() const;
    bool isCut(const QUrl &url) const { return m_cut.contains(url); }
    int binCount() const { return m_binCount; }
    QVariantMap prompt() const { return m_prompts.isEmpty() ? QVariantMap() : m_prompts.constFirst(); }
    QObject *activeWindow() const { return m_activeWindow; }
    void setActiveWindow(QObject *window);
    // For a question in that window: minimised or behind others nobody would
    // see it, and the copy would wait for ever.
    Q_INVOKABLE void callAttention();
    bool canUndo() const { return !m_undo.isEmpty(); }
    // "Undo move", "Undo delete": names the last thing done, as on Windows.
    QString undoText() const;
    bool canRedo() const { return !m_redo.isEmpty(); }
    QString redoText() const;

    Q_INVOKABLE void open(const QList<QUrl> &urls);
    Q_INVOKABLE QVariantList appsFor(const QUrl &url) const;
    Q_INVOKABLE QVariantList allApps() const;
    Q_INVOKABLE QString defaultAppName(const QUrl &url) const;
    Q_INVOKABLE void openWith(const QList<QUrl> &urls, const QString &appId, bool makeDefault);
    Q_INVOKABLE void openTerminal(const QUrl &folder);

    Q_INVOKABLE void copy(const QList<QUrl> &urls);
    Q_INVOKABLE void cut(const QList<QUrl> &urls);
    Q_INVOKABLE void copyPaths(const QList<QUrl> &urls);
    Q_INVOKABLE void paste(const QUrl &folder);
    Q_INVOKABLE int dropAction(const QList<QUrl> &urls, const QUrl &folder, int modifiers) const;
    Q_INVOKABLE void drop(const QList<QUrl> &urls, const QUrl &folder, int action);
    // Where in its window the last drop landed, for the menu a drag with the
    // right button ends in.
    Q_INVOKABLE void watchDrops(QObject *window);
    Q_INVOKABLE QPointF dropPoint() const { return m_dropPoint; }
    bool eventFilter(QObject *watched, QEvent *event) override;
    // What the menu of a right-button drag offers there (dropmenu.h).
    Q_INVOKABLE QVariantMap dropChoices(const QList<QUrl> &urls, const QUrl &folder) const;
    // A drag out of a browser: the formats to read from it, and whether it
    // carried web addresses, now shortcuts in the folder.
    Q_INVOKABLE QStringList webFormats() const;
    Q_INVOKABLE bool dropWeb(const QVariantMap &data, const QUrl &folder);

    Q_INVOKABLE void trash(const QList<QUrl> &urls);
    Q_INVOKABLE void deleteForGood(const QList<QUrl> &urls);
    Q_INVOKABLE void restore(const QList<QUrl> &urls);
    Q_INVOKABLE void emptyBin();
    // Takes back the last move, copy, rename, delete to the Recycle Bin, new
    // folder, file or shortcut made in any Files window. Copies and new items go
    // to the Recycle Bin rather than being deleted for good.
    Q_INVOKABLE void undo();
    // Does again what Undo took back, until something new is done.
    Q_INVOKABLE void redo();

    // Rename takes the name as shown: with extensions hidden, the hidden
    // extension is kept, as on Windows.
    Q_INVOKABLE QString editableName(const QUrl &url, const QString &fileName, bool isDir) const;
    Q_INVOKABLE void rename(const QUrl &url, const QString &fileName, bool isDir, const QString &typed);
    Q_INVOKABLE void newFolder(const QUrl &folder);
    // The New menu: Folder, Shortcut and the document types that have an
    // app to open them (see newitems.cpp).
    Q_INVOKABLE QVariantList newFileTypes() const;
    Q_INVOKABLE void newFile(const QUrl &folder, const QString &id);
    Q_INVOKABLE QVariantMap checkShortcut(const QString &target) const;
    Q_INVOKABLE void newShortcut(const QUrl &folder, const QString &target, const QString &name);
    // The address or path on the clipboard to start the dialog with, and the
    // page's title when the browser gave one: { text, name }.
    Q_INVOKABLE QVariantMap clipboardLocation() const;
    // Shortcuts to these, in the folder or, without one, beside each item.
    Q_INVOKABLE void createShortcuts(const QList<QUrl> &urls, const QUrl &folder = QUrl());

    Q_INVOKABLE QVariantList shareTargets(const QList<QUrl> &urls);
    Q_INVOKABLE void share(int index);

    // The file menu (DialogFileMenu.dc.html), see fileextras.cpp.
    Q_INVOKABLE void compress(const QList<QUrl> &urls);
    // Compress to > ZIP File, 7z File or TAR File: format is "zip", "7z"
    // or "tar".
    Q_INVOKABLE void compressAs(const QList<QUrl> &urls, const QString &format);
    // Archive (wildos-archive): Compress... opens its New archive with the
    // selection, Extract here unpacks archives beside themselves. Without
    // Archive, Files extracts them itself (extractjob.h), as it always does
    // for Extract to.
    Q_INVOKABLE bool canUseArchive() const;
    Q_INVOKABLE bool areArchives(const QList<QUrl> &urls) const;
    Q_INVOKABLE void compressWith(const QList<QUrl> &urls);
    Q_INVOKABLE void extractHere(const QList<QUrl> &urls);
    // Extract to: the folder it suggests, a check of what was typed
    // ({ ok, path, error }), a folder picker that answers with
    // extractFolderChosen, and the extraction itself.
    Q_INVOKABLE QString extractDestination(const QUrl &archive) const;
    Q_INVOKABLE QVariantMap checkExtractDestination(const QUrl &archive, const QString &typed) const;
    Q_INVOKABLE void chooseExtractFolder(QObject *window, const QString &start);
    Q_INVOKABLE void extractAll(const QUrl &archive, const QString &destination, bool show);
    Q_INVOKABLE bool canWriteIn(const QUrl &folder) const;
    Q_INVOKABLE QVariantList sendTargets(const QList<QUrl> &urls) const;
    Q_INVOKABLE void sendTo(const QList<QUrl> &urls, const QString &kind, const QUrl &target);
    Q_INVOKABLE bool canPinToStart() const;
    Q_INVOKABLE void pinToStart(const QList<QUrl> &urls);
    // Properties: network sharing through Samba user shares.
    Q_INVOKABLE QVariantMap networkShare(const QUrl &folder) const;
    // Settings at Firewall, where File sharing installs what sharing needs.
    Q_INVOKABLE void openSharingSettings() const;
    Q_INVOKABLE void setNetworkShare(const QUrl &folder, bool shared);
    Q_INVOKABLE void applyProperties(const QUrl &url, const QString &fileName, bool isDir, const QString &typed, bool hidden);

    // Advanced protection, see protectionops.cpp: a copy without personal
    // details, and opening a file in the safe box.
    Q_INVOKABLE bool canRemoveDetails(const QList<QUrl> &urls) const;
    Q_INVOKABLE void removeDetails(const QList<QUrl> &urls);
    Q_INVOKABLE QVariantMap safeBoxPlan(const QUrl &url) const;
    Q_INVOKABLE void openInSafeBox(const QUrl &url);

    Q_INVOKABLE void answer(const QString &choice, bool applyToAll);
    Q_INVOKABLE void ejectDrive(const QString &udi);
    // Map network drive: { ok, url, name, message } for what was typed.
    Q_INVOKABLE QVariantMap checkNetworkDrive(const QString &text) const;
    // Adds the share to This computer and the sidebar and returns its
    // address to open.
    Q_INVOKABLE QUrl mapNetworkDrive(const QString &text);
    Q_INVOKABLE bool isNetworkDrive(const QString &udi) const;
    Q_INVOKABLE void disconnectNetworkDrive(const QString &udi);
    // An SMB share, which becomes a folder every app can open: mapping it
    // ends in networkDriveResult. Connecting again with a user name and
    // password after it asked for them.
    Q_INVOKABLE bool isFolderShare(const QUrl &address) const;
    Q_INVOKABLE void connectNetworkDrive(const QUrl &address, const QString &user, const QString &password);

    void ask(const QVariantMap &prompt, std::function<void(const QString &, bool)> reply);

Q_SIGNALS:
    void clipboardChanged();
    void binCountChanged();
    void promptChanged();
    void activeWindowChanged();
    void undoChanged();
    void failed(const QString &message);
    // A failure Files has no plain words of its own for: a sentence anyone
    // can read, with what the system reported kept for "Details".
    void failedInDetail(const QString &message, const QString &detail);
    void notice(const QString &message);
    void needsFormat(const QString &udi, const QString &name);
    // state: "connected" (opens at folder), "password" or "failed".
    void networkDriveResult(const QUrl &address, const QString &state, const QString &message, const QUrl &folder);
    // Items that just appeared in a folder because of the user, to select
    // (and with rename, to start renaming) once they are listed.
    void created(const QUrl &folder, const QList<QUrl> &urls, bool rename);
    // No app is set for these files; the window shows its app chooser.
    void chooseAppRequested(const QList<QUrl> &urls);
    void extractFolderChosen(const QString &path);
    // Extract to finished with Show extracted files ticked.
    void showFolder(const QUrl &folder);

private:
    explicit FileOps(QObject *parent = nullptr);
    KJobUiDelegate *delegate();
    void startExtract(const QString &archive, const QString &destination, bool here, bool show);
    void reportLaunch(KJob *job);
    void askToRun(const QUrl &url);
    // Hands a program or script to App Bridge's "Do you want to run this
    // file?"; false when App Bridge isn't installed.
    bool runPrompt(const QUrl &url, bool safeBox);
    // A shortcut whose Exec line only GNOME reads (desktopexec.h).
    bool runLenientShortcut(const QUrl &url);
    void watchJob(KJob *job, const QString &verb);
    void transfer(const QList<QUrl> &urls, const QUrl &folder, bool move);
    void startTransfer(const QList<QUrl> &urls, const QUrl &folder, bool move);
    // Moves into the folder dest, or with as, the one item to the address
    // dest; one job for what is renamed and one for what is copied.
    QList<KIO::CopyJob *> moveJobs(const QList<QUrl> &urls, const QUrl &dest, bool as);
    KIO::CopyJob *safeTransfer(const QList<QUrl> &urls, const QUrl &dest, bool as, bool move);
    QString uniqueName(const QUrl &folder, const QString &base, const QString &suffix) const;
    QUrl childUrl(const QUrl &folder, const QString &name) const;
    void putNew(const QUrl &folder, const QUrl &url, const QByteArray &data, bool rename);
    struct NewShortcut {
        QUrl folder;
        Shortcuts::Target target;
        QString name;
    };
    void putShortcuts(const QList<NewShortcut> &list);
    // Names being written, so a second paste in quick succession does not
    // pick one of them again.
    QSet<QUrl> m_writing;
    // Paste with a lone web address on the clipboard: a shortcut to it.
    bool pasteWeb(const QUrl &folder);
    bool hasWebLink() const;
    void updateCut();

    struct UndoStep {
        enum Kind { Move, Copy, Rename, Trash, NewFolder, NewFile, NewShortcut };
        Kind kind;
        // Where each item was, and where it is now. A copy or a new item
        // was nowhere before.
        QList<QPair<QUrl, QUrl>> items;
        // A copy or new folder taken back: where it went in the Recycle
        // Bin, so Redo can put it back.
        QList<QPair<QUrl, QUrl>> binned;
    };
    using Binned = std::function<void(const QList<QPair<QUrl, QUrl>> &)>;
    // A new action (fresh) clears what Redo could do; Redo itself does not.
    void remember(UndoStep::Kind kind, const QList<QPair<QUrl, QUrl>> &items, bool fresh = true);
    void bin(const QList<QUrl> &urls, const Binned &done);
    static QString stepText(UndoStep::Kind kind, bool redo);

    Sharer *m_sharer;
    KCoreDirLister *m_bin;
    int m_binCount = 0;
    QSet<QUrl> m_cut;
    mutable std::optional<bool> m_webLink;
    QList<UndoStep> m_undo;
    QList<UndoStep> m_redo;
    QList<QVariantMap> m_prompts;
    QList<std::function<void(const QString &, bool)>> m_replies;
    QPointer<QObject> m_activeWindow;
    QPointF m_dropPoint;
};
