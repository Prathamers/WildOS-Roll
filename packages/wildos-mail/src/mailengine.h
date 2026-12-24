#pragma once

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <camel/camel.h>

#include <atomic>
#include <functional>
#include <memory>

#include "accounts.h"
#include "models.h"
#include "muted.h"
#include "savedsearches.h"

#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(mailLog)

class QQmlEngine;
class QJSEngine;

// An import, export, backup or restore under way, shared with the worker
// thread doing it: the worker counts and names what it is on, the window
// pauses or cancels it.
struct Transfer {
    QString kind;
    std::atomic<int> done{0};
    std::atomic<int> total{0};
    std::atomic<bool> paused{false};
    std::atomic<bool> cancelled{false};
    mutable QMutex lock;
    QString title;
    QString account;
    void setTitle(const QString &text, const QString &address = {});
    // Waits while paused; false once cancelled.
    bool carryOn() const;
};

// Everything Mail knows about accounts, folders and messages, on top of
// Camel (evolution-data-server's mail library). Camel's calls block, so they
// run on worker threads; their results come back to the window's thread as
// plain rows for the models.
class MailEngine : public QObject
{
    Q_OBJECT
    // Hands the same data to other programs on this PC (dataservice.cpp).
    friend class DataService;
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QVariantList accounts READ accountList NOTIFY accountsChanged)
    Q_PROPERTY(bool hasAccounts READ hasAccounts NOTIFY accountsChanged)
    Q_PROPERTY(FolderModel *folders READ folders CONSTANT)
    Q_PROPERTY(MessageModel *messages READ messages CONSTANT)
    Q_PROPERTY(QString folderTitle READ folderTitle NOTIFY folderChanged)
    Q_PROPERTY(QString folderRole READ folderRole NOTIFY folderChanged)
    Q_PROPERTY(QString folderAccount READ folderAccount NOTIFY folderChanged)
    Q_PROPERTY(QString folderName READ folderName NOTIFY folderChanged)
    Q_PROPERTY(QString selected READ selected WRITE select NOTIFY selectedChanged)
    // Every selected message: one, or several picked with Ctrl and Shift.
    Q_PROPERTY(QStringList selection READ selection NOTIFY selectedChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoChanged)
    Q_PROPERTY(bool online READ online NOTIFY onlineChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(int trackersThisWeek READ trackersThisWeek NOTIFY trackersChanged)
    Q_PROPERTY(int photosCleaned READ photosCleaned NOTIFY trackersChanged)
    Q_PROPERTY(QVariantList problems READ problems NOTIFY problemsChanged)
    Q_PROPERTY(QString searchText READ searchText NOTIFY searchChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchChanged)
    // Where search looks and how it is narrowed (the Search in menu and the
    // buttons under the box): scope (all, current, inbox or sent),
    // includeDeleted, server, from, date (week, month, year or custom, with
    // dateFrom and dateTo), folder (an account and folder key, with
    // folderName), attachments, unread and flagged.
    Q_PROPERTY(QVariantMap searchOptions READ searchOptions NOTIFY searchChanged)
    // Message text is still being read, or the server still asked.
    Q_PROPERTY(bool searchBusy READ searchBusy NOTIFY searchBusyChanged)
    Q_PROPERTY(int outboxCount READ outboxCount NOTIFY outboxChanged)
    Q_PROPERTY(QString syncStatus READ syncStatus NOTIFY syncStatusChanged)
    Q_PROPERTY(bool passwordInWallet READ passwordInWallet CONSTANT)
    // The folder on view hasn't been read from this PC yet, so an empty
    // list means "wait", not "this folder is empty".
    Q_PROPERTY(bool rowsPending READ rowsPending NOTIFY rowsPendingChanged)
    // When an account last heard from its server without an error.
    Q_PROPERTY(QDateTime lastUpdated READ lastUpdated NOTIFY lastUpdatedChanged)

public:
    // True while a refresh asked of the accounts is still running, held for
    // at least a moment so a quick one still shows the icon turning.
    Q_PROPERTY(bool syncing READ syncing NOTIFY syncingChanged)
    // Rules for mail arriving in an Inbox, applied on this PC in order, the
    // first that matches winning: [{name, enabled, field (from, to or
    // subject), contains, action (move, read, flag, archive or delete),
    // accountId and folder for move}]. Kept in rules.json beside
    // accounts.json.
    Q_PROPERTY(QVariantList rules READ rules NOTIFY rulesChanged)
    // Settings > Mail > Junk email, as Outlook has them: addresses, or whole
    // domains written "@example.com". Mail from a blocked sender goes to
    // Junk email; mail from a safe sender is never left there.
    Q_PROPERTY(QStringList blockedSenders READ blockedSenders NOTIFY junkListsChanged)
    Q_PROPERTY(QStringList safeSenders READ safeSenders NOTIFY junkListsChanged)
    // Conversations whose replies skip the Inbox, newest first: [{id,
    // subject, account, since}].
    Q_PROPERTY(QVariantList mutedConversations READ mutedConversations NOTIFY mutedChanged)
    // Searches kept under a name, in the folder pane's order: [{id, name,
    // ready}], ready naming one of those Mail offers (unread, flagged or
    // attachments). savedSearch is the one on show, and searchIsSaved
    // whether it is on show as it was saved.
    Q_PROPERTY(QVariantList savedSearches READ savedSearches NOTIFY savedSearchesChanged)
    Q_PROPERTY(QString savedSearch READ savedSearch NOTIFY searchChanged)
    Q_PROPERTY(bool searchIsSaved READ searchIsSaved NOTIFY searchChanged)
    // The account new mail is sent from unless another is chosen ("Send new
    // mail from this account"); the first account when none is set.
    Q_PROPERTY(QString defaultAccount READ defaultAccount WRITE setDefaultAccount NOTIFY accountsChanged)
    // Import, export, backup or restore under way (one at a time): what it
    // is doing ("Importing Old laptop.mbox"), empty when idle; its kind
    // (import, export, backup or restore), the address mail is going into
    // or coming out of, and how far it is (total 0 while still counting).
    Q_PROPERTY(QString transferStatus READ transferStatus NOTIFY transferChanged)
    Q_PROPERTY(QString transferKind READ transferKind NOTIFY transferChanged)
    Q_PROPERTY(QString transferAccount READ transferAccount NOTIFY transferChanged)
    Q_PROPERTY(int transferDone READ transferDone NOTIFY transferChanged)
    Q_PROPERTY(int transferTotal READ transferTotal NOTIFY transferChanged)
    Q_PROPERTY(bool transferPaused READ transferPaused NOTIFY transferChanged)
    // Named signatures (MailMsSetSignatures.dc): [{id, name, html}], in
    // signatures.json beside accounts.json.
    Q_PROPERTY(QVariantList signatures READ signatures NOTIFY signaturesChanged)
    static MailEngine *instance();
    static MailEngine *create(QQmlEngine *, QJSEngine *);

    QVariantList accountList() const;
    bool hasAccounts() const
    {
        return !m_store.accounts().isEmpty();
    }
    FolderModel *folders() const
    {
        return m_folderModel;
    }
    MessageModel *messages() const
    {
        return m_messageModel;
    }
    QString folderTitle() const;
    QString folderRole() const
    {
        return m_folderRole;
    }
    QString folderAccount() const
    {
        return m_folderAccount;
    }
    QString folderName() const
    {
        return m_folderFullName;
    }
    QString selected() const
    {
        return m_selected;
    }
    void select(const QString &key);
    QStringList selection() const
    {
        return m_selection;
    }
    bool canUndo() const
    {
        return !m_undoStack.isEmpty();
    }
    bool online() const
    {
        return m_online;
    }
    bool loading() const
    {
        return m_loading > 0;
    }
    int trackersThisWeek() const;
    QVariantList problems() const;
    QString searchText() const
    {
        return m_searchText;
    }
    bool searching() const
    {
        return !m_searchText.isEmpty() || !m_savedSearch.isEmpty();
    }
    QVariantMap searchOptions() const
    {
        return m_searchOptions;
    }
    bool searchBusy() const
    {
        return m_searchPasses > 0;
    }
    int outboxCount() const;
    QString syncStatus() const
    {
        return m_syncStatus;
    }
    bool passwordInWallet() const
    {
        return AccountStore::walletExists();
    }
    bool rowsPending() const;
    QDateTime lastUpdated() const
    {
        return m_lastUpdated;
    }

    // Favourites have no account: openFolder("", "inbox") shows every
    // account's inbox together.
    Q_INVOKABLE void openFolder(const QString &accountId, const QString &fullName);
    // The folder that was open when Mail last closed, or the Inbox.
    Q_INVOKABLE void openLastFolder();
    Q_INVOKABLE void toggleExpanded(const QString &accountId);
    // Opens or closes a folder that has others in it.
    Q_INVOKABLE void toggleFolder(const QString &accountId, const QString &fullName);
    // The folder pane's order of accounts: this one goes to place `to`,
    // counting from 0, and stays there the next time Mail opens.
    Q_INVOKABLE void moveAccount(const QString &accountId, int to);
    Q_INVOKABLE int accountIndex(const QString &accountId) const;
    // Ctrl+click adds or takes away one message; Shift+click takes
    // everything from the last one clicked.
    Q_INVOKABLE void toggleSelect(const QString &key);
    Q_INVOKABLE void extendSelect(const QString &key);
    Q_INVOKABLE void selectAll();
    QString afterRemoving(const QString &key) const;

    // The same actions on several messages at once.
    Q_INVOKABLE void removeKeys(const QStringList &keys);
    // Shift+Delete: gone from the server at once, with no Deleted items
    // copy and no Undo.
    Q_INVOKABLE void deleteKeysForGood(const QStringList &keys);
    Q_INVOKABLE void archiveKeys(const QStringList &keys);
    Q_INVOKABLE void junkKeys(const QStringList &keys);
    Q_INVOKABLE void moveKeys(const QStringList &keys, const QString &fullName);
    Q_INVOKABLE void setReadKeys(const QStringList &keys, bool read);
    Q_INVOKABLE void setFlaggedKeys(const QStringList &keys, bool flagged);
    // Puts the last delete, archive or move back.
    Q_INVOKABLE void undo();

    // A folder's right-click menu.
    Q_INVOKABLE void markFolderRead(const QString &accountId, const QString &fullName);
    Q_INVOKABLE void renameFolder(const QString &accountId, const QString &fullName, const QString &name);
    // Moves a folder, with its subfolders, under newParent ("" for the top).
    Q_INVOKABLE void moveFolder(const QString &accountId, const QString &fullName, const QString &newParent);
    Q_INVOKABLE void deleteFolder(const QString &accountId, const QString &fullName);
    Q_INVOKABLE void emptyFolder(const QString &accountId, const QString &fullName);
    Q_INVOKABLE void refresh();
    bool syncing() const { return m_syncing > 0 || m_syncHold.isActive(); }
    int m_syncing = 0;
    QTimer m_syncHold;

    Q_INVOKABLE void setRead(const QString &key, bool read);
    Q_INVOKABLE void toggleRead(const QString &key);
    Q_INVOKABLE void toggleFlag(const QString &key);
    Q_INVOKABLE void togglePin(const QString &key);
    // Puts a category on the messages, or takes it off.
    Q_INVOKABLE void setCategory(const QStringList &keys, const QString &name, bool on);
    Q_INVOKABLE void remove(const QString &key);
    Q_INVOKABLE void archive(const QString &key);
    Q_INVOKABLE void reportJunk(const QString &key);
    Q_INVOKABLE void notJunk(const QString &key);
    Q_INVOKABLE void moveTo(const QString &key, const QString &fullName);
    Q_INVOKABLE void snooze(const QString &key, const QDateTime &until);
    Q_INVOKABLE QVariantList moveTargets(const QString &accountId) const;
    // A folder inside parentFullName, or at the top when it's empty.
    Q_INVOKABLE void createFolder(const QString &accountId, const QString &name, const QString &parentFullName = {});
    // Any folder can sit in Favourites beside Inbox, Sent items and Drafts.
    Q_INVOKABLE bool isFavourite(const QString &accountId, const QString &fullName) const;
    Q_INVOKABLE void setFavourite(const QString &accountId, const QString &fullName, bool on);
    Q_INVOKABLE QString accountForKey(const QString &key) const;

    Q_INVOKABLE void search(const QString &text);
    // Enter in the search box: when this PC has fewer than five results,
    // the server is asked as well, even with Search in > server off.
    Q_INVOKABLE void searchEntered();
    // The best matches from the search index for the suggestions under the
    // box: [{key, subject, from, date}].
    Q_INVOKABLE QVariantList topMessages(const QString &text, int limit = 3) const;
    Q_INVOKABLE void clearSearch();
    Q_INVOKABLE void setSearchOption(const QString &name, const QVariant &value);
    // Several at once, searching again only once.
    Q_INVOKABLE void setSearchOptions(const QVariantMap &values);
    // The senders in the results so far, most frequent first, for the From
    // button: [{name, address}].
    Q_INVOKABLE QVariantList searchSenders() const;
    // Every folder search can be narrowed to: [{key, name}].
    Q_INVOKABLE QVariantList searchFolderChoices() const;
    // Whether a message sits in Deleted items or Junk, which results name.
    Q_INVOKABLE bool inBinOrJunk(const QString &key) const;
    // In the account's Drafts folder: opened, it carries on being written.
    Q_INVOKABLE bool isDraft(const QString &key) const;
    // For People and Tasks, from the summaries on this PC as search is,
    // without touching the message list. Mail from or to an address,
    // newest first, answered with foundWith: [{key, subject, preview,
    // time, unread}].
    Q_INVOKABLE void findWith(const QString &address, int limit);
    // Every flagged message, answered with flaggedFound: [{key, subject,
    // from, date}].
    Q_INVOKABLE void findFlagged();

    // Account setup. testAccount connects with the settings given and
    // answers through accountTested, whose details carry the number returned
    // here; saveAccount keeps an account that passed. For an account Mail
    // already has (settings with its id), no password means the one it keeps.
    Q_INVOKABLE int testAccount(const QVariantMap &settings, const QString &password);
    // Gives up on that test, which then answers nothing.
    Q_INVOKABLE void cancelTest(int test);
    Q_INVOKABLE void saveAccount(const QVariantMap &settings, const QString &password);
    Q_INVOKABLE void updateAccount(const QVariantMap &settings);
    // New servers, user names or password (empty keeps it) for an account
    // Mail has. Only those change, and Mail reconnects with them at once.
    Q_INVOKABLE void changeServers(const QVariantMap &settings, const QString &password);
    Q_INVOKABLE void removeAccount(const QString &id);
    Q_INVOKABLE void signInAgain(const QString &id, const QString &password);
    // The calendars, contacts and task lists of an account signed in with
    // Microsoft, from the sign-in Mail already keeps.
    Q_INVOKABLE void addMicrosoftCalendar(const QString &id);
    QVariantList rules() const
    {
        return m_rules;
    }
    Q_INVOKABLE void setRules(const QVariantList &rules);
    // The rules applied to everything in the account's Inbox now (every
    // account's when empty), not only to new mail.
    Q_INVOKABLE void runRules(const QString &accountId = {});
    // One rule run on the Inbox now, whether or not it is on.
    Q_INVOKABLE void runRule(const QString &id);
    // How many messages in the account's Inbox a rule (as being edited) fits.
    Q_INVOKABLE int countRuleMatches(const QVariantMap &rule) const;

    // Outlook's Sweep for the sender of key in its folder: 0 moves all their
    // messages now; 1 also every future one; 2 always keeps only the latest;
    // 3 always moves what is older than 10 days. target is a folder's full
    // name, or empty for Deleted items. 1 to 3 become rules.
    Q_INVOKABLE void sweep(const QString &key, int choice, const QString &target);
    Q_INVOKABLE QString senderOf(const QString &key) const;
    Q_INVOKABLE QString senderNameOf(const QString &key) const;
    // Subject, sender, date and preview of a listed message, for making an
    // event or a task from it.
    Q_INVOKABLE QVariantMap messageInfo(const QString &key) const;

    QStringList blockedSenders() const
    {
        return m_blocked;
    }
    QStringList safeSenders() const
    {
        return m_safe;
    }
    Q_INVOKABLE void addBlockedSender(const QString &entry);
    Q_INVOKABLE void addSafeSender(const QString &entry);
    Q_INVOKABLE void removeBlockedSender(const QString &entry);
    Q_INVOKABLE void removeSafeSender(const QString &entry);
    // The right-click menu's Block sender: the sender is blocked and this
    // message goes to Junk email. Never block sender makes them safe.
    Q_INVOKABLE void blockSender(const QString &key);
    Q_INVOKABLE void neverBlockSender(const QString &key);

    // Muting archives what the Inbox has of a message's conversation, and
    // does the same, read and without a notification, with what comes in it
    // later. It ends when the person replies.
    QVariantList mutedConversations() const;
    Q_INVOKABLE bool isMuted(const QString &key) const;
    // False for a message that says nothing of which conversation it is in.
    Q_INVOKABLE bool canMute(const QString &key) const;
    Q_INVOKABLE void muteConversation(const QString &key);
    Q_INVOKABLE void unmuteConversation(const QString &key);
    // By the id in mutedConversations.
    Q_INVOKABLE void unmute(const QString &id);

    QVariantList savedSearches() const;
    QString savedSearch() const
    {
        return m_savedSearch;
    }
    bool searchIsSaved() const;
    // Keeps the search on show, with everything that narrows it.
    Q_INVOKABLE void saveSearch(const QString &name);
    // One of those Mail offers: unread, flagged or attachments.
    Q_INVOKABLE void addReadySearch(const QString &ready);
    Q_INVOKABLE void openSavedSearch(const QString &id);
    Q_INVOKABLE void renameSavedSearch(const QString &id, const QString &name);
    Q_INVOKABLE void removeSavedSearch(const QString &id);
    Q_INVOKABLE void moveSavedSearch(const QString &id, int to);
    // Called by the folder pane, the one place the counts show: the copy
    // without a window never opens every folder to count them.
    Q_INVOKABLE void countSavedSearches();

    // Outlook's dated flags: the message is flagged and shows in Tasks on
    // that day. An invalid date flags without one.
    Q_INVOKABLE void flagFor(const QStringList &keys, const QDateTime &due);
    Q_INVOKABLE void completeFlag(const QStringList &keys);
    Q_INVOKABLE void clearFlag(const QStringList &keys);

    // The raw message, headers and all, answered with sourceReady.
    Q_INVOKABLE void loadSource(const QString &key);
    Q_INVOKABLE bool saveText(const QUrl &file, const QString &text) const;
    // Automatic replies: from Microsoft's server for a Microsoft account,
    // otherwise sent by Mail. Answered with autoReplyLoaded and
    // autoReplySaved: {enabled, message, start, end, outside, server,
    // personal, needsSignIn, error}.
    QString defaultAccount() const;
    void setDefaultAccount(const QString &id);
    QVariantList signatures() const
    {
        return m_signatures;
    }
    Q_INVOKABLE QString addSignature(const QString &name);
    Q_INVOKABLE void saveSignature(const QString &id, const QString &name, const QString &html);
    Q_INVOKABLE void removeSignature(const QString &id);
    // The signature an account adds to a new message or a reply, as HTML.
    QString signatureFor(const QString &accountId, bool reply) const;
    QString transferStatus() const;
    QString transferKind() const;
    QString transferAccount() const;
    int transferDone() const;
    int transferTotal() const;
    bool transferPaused() const;
    Q_INVOKABLE void pauseTransfer(bool paused);
    // Stops after the message it is on; what already went across stays.
    Q_INVOKABLE void cancelTransfer();
    // Mail from Outlook data files (.pst, through readpst), mbox files
    // (Thunderbird keeps each folder as one), .eml files, or a folder of
    // any of them, copied into an "Imported" folder of the account with
    // their folders kept, so it lands on its server too.
    Q_INVOKABLE void importMail(const QString &accountId, const QList<QUrl> &files);
    // The other mail apps on this PC whose mail can be brought in:
    // [{id, name}] for Thunderbird and Evolution when they hold any.
    Q_INVOKABLE QVariantList mailApps() const;
    // Every mail folder of that app into Imported, under the app's name.
    Q_INVOKABLE void importApp(const QString &accountId, const QString &appId);
    // The folders chosen as .mbox files, which every mail app opens, in a
    // folder per account inside the folder chosen: {accountId: [full
    // names]}, an empty list for every folder of that account.
    Q_INVOKABLE void exportMail(const QVariantMap &choice, const QUrl &folder);
    // One .tar.gz with every account's mail as mbox, contacts as vCard,
    // calendars as iCalendar, the accounts' settings, rules, signatures and
    // Mail's settings. No password or sign-in token goes in it.
    Q_INVOKABLE void backUp(const QUrl &file);
    // Puts a backup back alongside what is here: rules, signatures and
    // settings are added to, mail goes into Imported in the account with
    // the same address, contacts and events are added.
    Q_INVOKABLE void restore(const QUrl &file);
    Q_INVOKABLE void loadAutoReply(const QString &accountId);
    Q_INVOKABLE void saveAutoReply(const QString &accountId, const QVariantMap &settings);
    Q_INVOKABLE QVariantMap account(const QString &id) const;
    Q_INVOKABLE static QString initialsOf(const QString &name)
    {
        return MessageModel::initials(name);
    }
    // The person's name from their Wild OS account, to start "Your name"
    // with.
    Q_INVOKABLE static QString systemFullName();
    Q_INVOKABLE static int colourOf(const QString &address)
    {
        return MessageModel::colourOf(address);
    }

    // Called by the message view when it keeps trackers out of a message;
    // each message counts once, however often it is opened.
    void countTrackers(int blocked, const QString &messageId);
    int photosCleaned() const;
    void countCleanedPhotos(int photos);

    // For the message view and the composer, on a worker thread.
    CamelFolder *folderSync(const QString &accountId, const QString &fullName, GError **error);
    CamelFolder *roleFolderSync(const QString &accountId, const QString &role, GError **error);
    CamelService *transport(const QString &accountId) const;
    const Account *accountData(const QString &id) const
    {
        return m_store.find(id);
    }
    const MessageRow *row(const QString &key) const
    {
        return m_messageModel->row(key);
    }
    static bool splitKey(const QString &key, QString *accountId, QString *folder, QString *uid);
    // A failure as a plain sentence; the server's own words go to the log.
    static QString plainError(const GError *error, const QString &otherwise);
    QString folderLabel(const QString &accountId, const QString &fullName) const;
    // Files a message in the Outbox, to go at once or at sendAt (Schedule
    // send, and the wait Undo send gives). Returns its file's name.
    QString queueOutbox(const QString &accountId, const QByteArray &message, const QDateTime &sendAt = {});
    // The copies of one message, which are taken back together or not at all.
    QStringList queueOutboxCopies(const QString &accountId, const QList<QByteArray> &copies, const QDateTime &sendAt);
    void sendOutbox();
    // Takes a message that hasn't gone yet back out of the Outbox; false
    // once it is on its way.
    // With every copy of the same message. False, and nothing taken, once any
    // of them is on its way.
    Q_INVOKABLE bool cancelOutbox(const QString &accountId, const QString &fileName);
    // When a file in the Outbox is due, from its name; invalid for "now".
    static QString outboxName(const QDateTime &sendAt);
    void writeOutbox(const QString &accountId, const QString &name, const QByteArray &message);
    void outboxRewritten();
    static QDateTime outboxSendAt(const QString &fileName);
    // Who to suggest while an address is typed: People first (a contact
    // group as one entry with its members), then anyone written to or heard
    // from. [{name, address, kind: "person"|"group", detail, members}].
    Q_INVOKABLE QVariantList suggestRecipients(const QString &text, int limit = 8);
    // Remembers who a message went to, for suggestions.
    void rememberRecipients(const QStringList &addresses);
    // Every address an account sends as: its own first, then its extra From
    // addresses, each "Name <address>".
    Q_INVOKABLE QStringList fromAddresses(const QString &accountId) const;
    // The account's signature as rich text, for the Signature button.
    Q_INVOKABLE QString signatureHtml(const QString &accountId, bool reply) const
    {
        return signatureFor(accountId, reply);
    }

    // Runs work on a worker thread, then done on this one.
    void renameFolderTo(const QString &accountId, const QString &fullName, const QString &target, const QString &failText);
    void run(std::function<void()> work, std::function<void()> done = {});
    // For reading what is already on this PC: its own workers, so the mail
    // list never waits behind server work (connecting, checking folders,
    // downloading mail to keep).
    void runLocal(std::function<void()> work, std::function<void()> done = {});

Q_SIGNALS:
    void accountsChanged();
    void folderChanged();
    void selectedChanged();
    void onlineChanged();
    void loadingChanged();
    void trackersChanged();
    void problemsChanged();
    void rulesChanged();
    void transferChanged();
    void signaturesChanged();
    void transferFinished(bool ok, const QString &message);
    void autoReplyLoaded(const QString &accountId, const QVariantMap &settings);
    void autoReplySaved(const QString &accountId, bool ok, const QString &message, bool needsSignIn);
    void searchChanged();
    void searchBusyChanged();
    void outboxChanged();
    void syncStatusChanged();
    void syncingChanged();
    void rowsPendingChanged();
    void lastUpdatedChanged();
    // details: test, the number testAccount gave; smtpMechanism, to save with
    // the settings when ok; and for a POP3 server, imapHost, imapPort and
    // imapSecurity of the IMAP server that goes with it, if there is one.
    void accountTested(bool ok, const QString &message, const QVariantMap &details);
    void accountSaved(const QString &id);
    void notice(const QString &text);
    // A notice with Undo.
    void undoable(const QString &text);
    void undoChanged();
    void newMail(const QString &key, const QString &from, const QString &subject, const QString &preview);
    // Several messages at once (after the PC wakes, say): one notification
    // that opens the newest, as Outlook groups them.
    void newMailGroup(const QString &key, int count, const QString &senders);
    void foundWith(const QString &address, const QVariantList &messages);
    void flaggedFound(const QVariantList &messages);
    void junkListsChanged();
    void mutedChanged();
    void savedSearchesChanged();
    // A saved search opened or left: what the search box should say.
    void searchWordsChanged(const QString &words);
    void sourceReady(const QString &key, const QString &text);

private Q_SLOTS:
    void onPrepareForSleep(bool sleeping);

private:
    struct Live {
        CamelStore *store = nullptr;
        CamelService *smtp = nullptr;
        QString problem;
        // ok, password or unreachable
        QString problemKind;
        bool connected = false;
        // Counts changes of server, so an answer from the one before is
        // not taken for the new one's.
        int servers = 0;
        // Stops the tries to connect that are under way.
        std::shared_ptr<GCancellable> connecting;
        QList<CamelFolderInfo *> infos;
        QList<FolderEntry> folders;
        QSet<QString> knownInboxUids;
        bool inboxPrimed = false;
        // The first folder list after connecting fetches the open folders.
        bool fetchedAfterConnect = false;
    };

    explicit MailEngine(QObject *parent = nullptr);

    void startAccount(const Account &account);
    void stopAccount(const QString &id);
    void connectAccount(const QString &id);
    void runTest(int test, const Account &account, const QString &password);
    QHash<int, GCancellable *> m_tests;
    int m_nextTest = 1;
    void configure(CamelService *store, CamelService *smtp, const Account &account) const;
    void listFolders(const QString &id);
    void rebuildFolderModel();
    void reloadMessages();
    void scheduleReload();
    void watchFolder(CamelFolder *folder);
    void watchStore(CamelStore *store);
    QList<QPair<QString, QString>> currentFolders() const;
    // Sent for each account on view while conversations are on, so replies
    // show in them; Sent itself isn't listed.
    QList<QPair<QString, QString>> companionFolders() const;
    bool onView(const QString &accountId, const QString &full) const;
    // Gives each row its conversation, from the last time they were worked
    // out, and works them out again on another thread when the messages on
    // view have changed. False while the list should wait for that.
    bool threadRows(QList<MessageRow> &rows);
    QHash<QString, quint64> m_threadOf;
    quint64 m_threadSignature = 0;
    bool m_threadBusy = false;
    // Its own worker, so conversations never queue behind the servers.
    QThreadPool m_threadPool;
    void transfer(const QStringList &keys, const QString &targetRole, const QString &targetFullName, bool junkFlag, bool forGood = false);
    struct Moved {
        QString accountId;
        QString from;
        QString to;
        // Empty when the server moved it without Camel seeing the new uid.
        QString uid;
        quint64 messageId = 0;
    };
    // The last ten moves, newest last. Each can be undone the moment it is
    // made: its rows come back on screen at once, and if the server is still
    // moving them they go back as soon as it has.
    struct UndoBatch {
        int id = 0;
        QList<MessageRow> rows;
        QList<Moved> moved;
        bool done = false;
        bool undone = false;
        // The conversation muted with it, unmuted again by Undo.
        QString muted;
    };
    QList<UndoBatch> m_undoStack;
    QList<UndoBatch> m_undoing;
    int m_nextUndoId = 1;
    // Rows put back by Undo, shown until the server has them again.
    QHash<QString, MessageRow> m_pendingBack;
    void moveBack(const UndoBatch &batch);
    // Muted conversations (muted.cpp).
    MutedConversations m_muted;
    // Set while muting archives what the Inbox has.
    QString m_muteToUndo;
    // New messages of muted conversations being looked at.
    QSet<QString> m_mutedBusy;
    QSet<QString> ownAddresses() const;
    void mutedMoved();
    // Puts "Conversation muted" with Undo on screen when nothing moved.
    void offerUndo();
    // The person sent a message answering these.
    void personReplied(const QList<quint64> &references, const QDateTime &when);
    // The messages in the Inbox that a muted conversation keeps quiet; new
    // ones are read and archived, unless the person has replied meanwhile.
    QSet<QString> holdMuted(const QString &accountId, const QList<MessageRow> &inboxRows);
    QStringList m_selection;
    QString m_anchor;
    void setFlags(const QString &key, guint32 mask, guint32 set);
    void setOnline(bool online);
    void updateOnline();
    void applyWorkOffline();
    void setProblem(const QString &id, const QString &kind, const QString &text);
    void setSyncStatus(const QString &status);
    // Accounts still downloading mail to keep; the status stays until the
    // last one is done.
    int m_downloading = 0;
    // A refresh that failed: shown as a problem only if the next try, half
    // a minute later, fails too, so a moment's blip never flashes a banner.
    void refreshFailed(const QString &id, const QString &kind, const QString &text);
    void refreshWorked(const QString &id);
    QHash<QString, int> m_refreshFailures;
    QDateTime m_lastUpdated;
    // After sleep, or back at the window after a while: reconnect and look
    // for new mail at once rather than at the next poll.
    void wake();
    void refreshIfStale(int seconds);
    void checkNewMail(const QString &accountId, const QList<MessageRow> &inboxRows);
    // Looks inside new mail for the rules that ask, then processArrived.
    void takeArrived(const QString &accountId, const QList<MessageRow> &arrived);
    // What new mail goes through once it is known: rules, auto replies and
    // the notification.
    void processArrived(const QString &accountId, const QList<MessageRow> &arrived);
    // Message text matches for the arrival being processed, uid and text.
    QSet<QString> m_bodyHits;
    // Applies the rules to these Inbox messages; returns the ones a rule
    // took care of, which get no notification.
    QSet<QString> applyRules(const QList<MessageRow> &rows, const QString &onlyRule = {});
    void loadRules();
    void sendAutoReplies(const QString &accountId, const QList<MessageRow> &arrived, const QSet<QString> &handled);
    QVariantList m_rules;
    QStringList m_blocked;
    QStringList m_safe;
    void loadJunkLists();
    void saveJunkLists();
    bool listed(const QStringList &list, const QString &address) const;
    // Blocked senders out of the Inbox and safe ones back from Junk email,
    // for the rows just read from a folder with that role.
    void applyJunkLists(const QString &role, const QList<MessageRow> &rows);
    // Sweep's "always" rules, which look at everything from the sender in
    // the Inbox rather than at one new message.
    void applySweeps(const QString &accountId, const QList<MessageRow> &inboxRows);
    QVariantList m_signatures;
    void loadSignatures();
    void writeSignatures() const;
    std::shared_ptr<Transfer> m_transfer;
    QTimer m_transferTick;
    // Starts a transfer unless one is under way.
    std::shared_ptr<Transfer> startTransfer(const QString &kind, const QString &title, const QString &account);
    void finishTransfer(bool ok, const QString &message);
    void importRoots(const QString &accountId, const QList<QPair<QString, QStringList>> &roots, const QString &label);
    void restoreSettings(const QString &dir, QStringList *notes);
    QHash<QString, QList<MessageRow>> m_lastInbox;
    // Set while rules move mail: no toast, no undo, selection left alone.
    bool m_quiet = false;
    // Messages moved or deleted on screen whose server move is still under
    // way: reloads leave them out, so they never flash back into the list.
    QSet<QString> m_pendingGone;
    // The last rows read from each folder ("account\x1ffolder"), shown at
    // once when the folder is viewed again while it is read afresh, so one
    // slow account never holds up the others in a combined view.
    QHash<QString, QList<MessageRow>> m_folderRows;
    // freshFolder and freshKeys were just read from Camel, so they win over
    // what the list shows; any other row keeps its on-screen changes.
    void showFolderRows(const QString &freshFolder = {}, const QSet<QString> &freshKeys = {});
    // Reads every message of one folder, replacing what was kept of it.
    void readFolder(const QString &accountId, const QString &full, int generation);
    // What Camel said changed in a folder since it was last read, gathered
    // for a moment and then applied a message at a time instead of reading
    // the whole folder again.
    struct FolderChanges {
        QString accountId;
        QString full;
        QSet<QString> changed;
        QSet<QString> removed;
        bool all = false;
    };
    QHash<QString, FolderChanges> m_folderChanges;
    // Folders with a read under way; their changes wait for it.
    QHash<QString, int> m_folderBusy;
    QSet<QString> m_relist;
    // Viewed folders being read for the first time.
    QSet<QString> m_pendingFolders;
    void noteFolderChange(const QString &accountId, const QString &full, const QStringList &added, const QStringList &removed,
                          const QStringList &changed);
    void applyFolderChanges();
    void readFolderChanges(const FolderChanges &changes);
    // Unread and total from the rows kept of a folder, for the folder pane.
    void countFolder(const QString &accountId, const QString &full);
    void recountFolder(const QString &accountId, const QString &full);
    void setFolderCounts(const QString &accountId, const QString &full, int unread, int total);
    QTimer m_countsTimer;
    bool isOutgoingFolder(const QString &accountId, const QString &full) const;
    QString roleOfFolder(const QString &accountId, const QString &full) const;
    void armSnooze();
    // Search results that changed or went in their folder, put right in
    // place without searching again.
    void patchSearch(const QList<MessageRow> &fresh, const QSet<QString> &gone);
    QString roleFullName(const QString &accountId, const QString &role) const;

    static void onFolderChanged(CamelFolder *folder, CamelFolderChangeInfo *info, gpointer self);
    static void onStoreChanged(CamelStore *store, gpointer arg, gpointer self);

    AccountStore m_store;
    FolderModel *m_folderModel;
    MessageModel *m_messageModel;
    QHash<QString, Live> m_live;
    QHash<QString, bool> m_expanded;
    // Folders closed in the folder pane, account and full name.
    QSet<QString> m_closedFolders;

    mutable QMutex m_folderLock;
    QHash<QString, CamelFolder *> m_folderCache;
    QSet<CamelFolder *> m_watched;

    QString m_folderAccount;
    QString m_folderFullName;
    QString m_folderRole = QStringLiteral("inbox");
    // The folder from last time is open, and its account hasn't listed its
    // folders yet to say what it is or whether it is still there.
    bool m_restoringFolder = false;
    QString m_selected;
    QString m_searchText;
    QVariantMap m_searchOptions;
    QList<MessageRow> m_searchRows;
    QSet<QString> m_searchKeys;
    // Account and Message-ID to the result's key: Gmail shows a message once
    // per label it carries, and search lists it once.
    QHash<QString, QString> m_searchIds;
    std::shared_ptr<std::atomic_bool> m_searchCancel;
    int m_searchPasses = 0;
    bool m_searchFresh = false;
    QList<QPair<QString, QString>> searchFolderList(const QVariantMap &options) const;
    QByteArray searchRefiners(const QVariantMap &options) const;
    void startSearch(const QString &query);
    // The passes over what this PC has. `again` looks once more for a saved
    // search on show and changes the list only when everything is found.
    void runSearch(bool again);
    // Saved searches (savedsearches.cpp).
    SavedSearches m_saved;
    QString m_savedSearch;
    // Results are on screen, or on their way there.
    bool m_searchShown = false;
    // Where search looked before a saved search was opened.
    QVariantMap m_optionsBefore;
    // The message being read stays listed when it no longer fits.
    bool m_searchKept = false;
    bool m_searchingAgain = false;
    QSet<QString> m_serverKeys;
    QTimer m_searchAgain;
    void searchedAgain(int generation, QList<MessageRow> rows);
    void leaveSavedSearch();
    void savedSearchesMayChange(const QString &accountId, const QString &full);
    // Unread messages of each saved search in each folder, so a change in
    // one folder counts only that folder again.
    QHash<QString, QHash<QString, QSet<quint64>>> m_savedUnread;
    QSet<QString> m_savedStale;
    QDate m_savedDay;
    bool m_countSaved = false;
    bool m_countingSaved = false;
    QTimer m_savedTimer;
    // Its own worker, low in priority: counting never holds up the list.
    QThreadPool m_savedPool;
    void countSaved();
    void savedMoved();
    // Folders with new messages whose words are still on their way.
    QSet<QString> m_savedLate;
    QTimer m_lateTimer;
    // Unread messages that fit these options and, given any, these words in
    // their subject or names.
    QByteArray unreadExpression(const QString &words, const QVariantMap &options) const;
    void addSearchRows(int generation, const QList<MessageRow> &rows);
    void searchPassDone(int generation);
    void searchServer(int generation);
    // The search Enter was pressed for, which asks the server when this PC
    // finds too little.
    int m_serverWanted = 0;
    QString m_syncStatus;
    int m_generation = 0;
    int m_loading = 0;
    bool m_online = true;
    // The network as the PC sees it; m_online is that and not Work offline.
    bool m_networkUp = true;
    QTimer m_reloadTimer;
    QThreadPool m_localPool;
    QTimer m_pollTimer;
    QHash<QString, QDateTime> m_lastCheck;
    void pollDue();
    void refreshAccount(const QString &id);
    QTimer m_snoozeTimer;
    // The next scheduled message in the Outbox.
    QTimer m_outboxTimer;
    void scheduleOutbox();
    bool m_sendingOutbox = false;
    // How often each Outbox file has failed to send this session; after a
    // few it is passed over so the messages behind it still go.
    QHash<QString, int> m_outboxFailures;
    bool m_outboxAgain = false;
    // Names and addresses seen in the folders read so far, built when a
    // suggestion is first asked for after they change.
    QList<QPair<QString, QString>> m_correspondents;
    bool m_correspondentsDirty = true;
};
