#pragma once

#include <QDate>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>

#include <libebook/libebook.h>

#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(peopleLog)

class QQmlEngine;
class QJSEngine;

// People (MailPeople.dc), on evolution-data-server's address book service:
// every address book in its source registry, the one on this PC and each
// account's (Google, iCloud and other CardDAV servers, added in Calendar's
// accounts, which bring contacts with them). The service does the syncing;
// this keeps the contacts in memory for the lists and hands the service
// what was changed.
//
// vCard has no field for a favourite, so a favourite carries the category
// "Favourites" (favouriteCategory), which CardDAV servers keep with the
// card. A group is a contact list, a card of its own that names its members,
// as Evolution makes them; categories on contacts show as groups too.
class PeopleEngine : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    // True while a refresh asked of the accounts is still running, held for
    // at least a moment so a quick one still shows the icon turning.
    Q_PROPERTY(bool syncing READ syncing NOTIFY syncingChanged)
    // An address book here belongs to an account (CardDAV, Google...), so
    // Sync has something to check; this PC's own book has nothing.
    Q_PROPERTY(bool canSync READ canSync NOTIFY contactsChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY readyChanged)
    // [{uid, name, account, readOnly, count, lists}]: one per address book;
    // lists is whether it can keep a contact list.
    Q_PROPERTY(QVariantList books READ books NOTIFY contactsChanged)
    // Contact lists and every category but the favourites one, A to Z:
    // [{kind, value, name, count, readOnly}]. kind and value are what list()
    // takes, "list" and the list's key or "group" and the category.
    Q_PROPERTY(QVariantList groups READ groups NOTIFY contactsChanged)
    Q_PROPERTY(int total READ total NOTIFY contactsChanged)
    Q_PROPERTY(int favourites READ favourites NOTIFY contactsChanged)
    // Goes up whenever any contact changes; lists bind to it.
    Q_PROPERTY(int revision READ revision NOTIFY contactsChanged)
    // Where new contacts go: the first account's book, else this PC's.
    Q_PROPERTY(QString defaultBook READ defaultBook NOTIFY contactsChanged)

public:
    static PeopleEngine *instance();
    static PeopleEngine *create(QQmlEngine *, QJSEngine *);
    ~PeopleEngine() override;

    static QString favouriteCategory();

    bool ready() const
    {
        return m_registry != nullptr;
    }
    QString problem() const
    {
        return m_problem;
    }
    QVariantList books() const;
    QVariantList groups() const;
    int total() const
    {
        return int(m_contacts.size());
    }
    int favourites() const;
    int revision() const
    {
        return m_revision;
    }
    QString defaultBook() const;

    // The middle list: kind is all, favourites, group, list or book, value
    // the category, the list's key or the book's uid; text narrows it to
    // names, addresses and numbers containing it. A to Z, each row with its
    // letter: [{key, name, initials, colour, detail, favourite, letter,
    // hasEmail, hasPhone}]. Somebody in a list who isn't in People has no key.
    Q_INVOKABLE QVariantList list(const QString &kind, const QString &value, const QString &text) const;
    // One contact in full: name, given, family, emails [{type, value}],
    // phones [{type, value}], birthday ("yyyy-MM-dd", "--MM-dd" without a
    // year, or empty), notes, groups,
    // lists [name], favourite, bookUid, bookName, readOnly, company.
    Q_INVOKABLE QVariantMap contact(const QString &key) const;
    // Creates or changes a contact; data as contact() gives it, key empty
    // for a new one. Answered with saved(key).
    Q_INVOKABLE void saveContact(const QVariantMap &data);
    Q_INVOKABLE void removeContacts(const QStringList &keys);
    // Link contacts: others whose name matches this one's or who share an
    // address, [{key, name, initials, colour, detail}].
    Q_INVOKABLE QVariantList duplicatesOf(const QString &key) const;
    // Everything from others goes into keep, then others are deleted.
    Q_INVOKABLE void linkContacts(const QString &keep, const QStringList &others);
    // A picked photo as the round badge it will become, to show before
    // saving.
    Q_INVOKABLE QString photoPreview(const QString &url) const;
    Q_INVOKABLE void setFavourite(const QString &key, bool favourite);
    Q_INVOKABLE void addToGroup(const QString &key, const QString &group);
    Q_INVOKABLE void removeFromGroup(const QString &key, const QString &group);
    // Renames a category on everyone who has it, or takes it off them all.
    Q_INVOKABLE void renameGroup(const QString &group, const QString &name);
    Q_INVOKABLE void removeGroup(const QString &group);

    // Everyone with an address in a list or category, "Name <address>".
    Q_INVOKABLE QStringList recipients(const QString &kind, const QString &value) const;
    // The address book a new list would go in when bookUid is asked for:
    // that one, or this PC's where it can't keep lists.
    Q_INVOKABLE QString listBook(const QString &bookUid) const;
    // Creates or changes a contact list: {key, name, members, bookUid}, key
    // empty for a new one, members as recipients() gives them. Answered with
    // listSaved(key).
    Q_INVOKABLE void saveList(const QVariantMap &data);
    Q_INVOKABLE void removeList(const QString &key);
    Q_INVOKABLE void setInList(const QString &key, const QString &member, bool in);
    Q_INVOKABLE bool inList(const QString &key, const QString &address) const;

    // vCard 3.0 files: one card per contact, several to a file.
    Q_INVOKABLE QString vcard(const QString &key) const;
    Q_INVOKABLE bool exportTo(const QStringList &keys, const QUrl &file);
    // A card written where Mail can attach it, for Share contact.
    Q_INVOKABLE QUrl shareFile(const QString &key) const;
    // Adds every card in the file to the book; answered with notice.
    Q_INVOKABLE void importFrom(const QUrl &file, const QString &bookUid);
    // For Mail's backup and restore, which run on a worker thread: every
    // contact in every address book to one vCard file, and every card in a
    // file into a book. Each blocks, asks the service itself rather than
    // this engine's lists (which may not have loaded yet), and gives how
    // many contacts it moved, or -1 with error set.
    static int writeVcf(const QString &path, QString *error);
    static int readVcf(const QString &path, const QString &bookUid, QString *error);

    // The address books' accounts, to offer a Google account's contacts.
    Q_INVOKABLE QStringList accountAddresses() const;
    Q_INVOKABLE void refresh();
    bool syncing() const { return m_syncing > 0 || m_syncHold.isActive(); }
    bool canSync() const;
    // Counts a refresh in and out; the callback ends it.
    void startRefresh(EClient *client);
    static void onRefreshed(GObject *, GAsyncResult *result, gpointer);
    int m_syncing = 0;
    QTimer m_syncHold;

Q_SIGNALS:
    void readyChanged();
    void contactsChanged();
    void syncingChanged();
    void notice(const QString &text);
    void saved(const QString &key);
    void listSaved(const QString &key);

private:
    explicit PeopleEngine(QObject *parent = nullptr);

    struct Person {
        QString key;
        QString bookUid;
        QString uid;
        QString name;
        QString sortName;
        QStringList emails;
        QStringList phones;
        QStringList groups;
        bool favourite = false;
    };
    // Somebody in a contact list: their address as the list has it, or only
    // the contact they are (Apple's groups name nothing else).
    struct Member {
        QString name;
        QString address;
        QString uid;
        QString source;
    };
    struct ContactList {
        QString key;
        QString bookUid;
        QString uid;
        QString name;
        QList<Member> members;
    };
    struct Book {
        QString uid;
        QString name;
        QString account;
        bool readOnly = false;
        bool google = false;
        // Kept somewhere other than this PC (any backend but "local").
        bool remote = false;
        bool lists = false;
    };

    static void onRegistryReady(GObject *, GAsyncResult *result, gpointer self);
    static void onSourceChanged(ESourceRegistry *, ESource *, gpointer self);
    static void onClientConnected(GObject *, GAsyncResult *result, gpointer data);
    static void onViewReady(GObject *, GAsyncResult *result, gpointer data);
    static void onViewObjects(EBookClientView *, gpointer, gpointer self);

    // The contact's photo as a file Mail can show, or empty.
    static QString photoFile(EContact *contact);
    void rebuildBooks();
    void connectClient(ESource *source);
    void dropClient(const QString &uid);
    void startView(const QString &uid);
    void scheduleReload(const QString &uid);
    void reloadPending();
    void reload(const QString &uid);
    void flatten();
    void run(std::function<void()> work, std::function<void()> done);
    // Fetches the contact, changes it with edit on a worker thread and
    // hands it back to the service.
    void change(const QString &key, std::function<void(EContact *)> edit);
    EBookClient *client(const QString &uid) const;
    const Person *find(const QString &key) const;
    const ContactList *findList(const QString &key) const;
    static bool isList(EContact *contact);
    static QList<Member> membersOf(EContact *contact);
    // Takes members off the card and puts others on it, leaving everything
    // else about it, groups inside it included, as it was.
    static void editMembers(EContact *contact, const QString &bookUid, const QList<Member> &drop, const QList<Member> &add);
    // The contact a member is, if they are in People, and their address now.
    const Person *personOf(const ContactList &list, const Member &member) const;
    QString addressOf(const ContactList &list, const Member &member) const;
    const Person *personAt(const QString &address, const QString &bookUid) const;
    void changeCategories(const QString &group, std::function<void(QStringList &)> edit);

    ESourceRegistry *m_registry = nullptr;
    GCancellable *m_cancel = nullptr;
    QString m_problem;
    QHash<QString, EBookClient *> m_clients;
    QHash<QString, EBookClientView *> m_views;
    QList<Book> m_books;
    QHash<QString, QList<Person>> m_perBook;
    QHash<QString, QList<ContactList>> m_listsPerBook;
    QList<ContactList> m_lists;
    QList<Person> m_contacts;
    QHash<QString, int> m_byKey;
    QMultiHash<QString, int> m_byAddress;
    QSet<QString> m_pending;
    QTimer m_reloadTimer;
    // Google contacts are pulled on this schedule while People is open.
    QTimer m_googleTimer;
    void syncGoogle(EBookClient *client, const QString &uid);
    int m_revision = 0;
};
