#include "peopleengine.h"
#include "regionlocale.h"
#include "workoffline.h"

#include <QBuffer>
#include <QCollator>
#include <QCryptographicHash>
#include <QDir>
#include <QImage>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>

#include <sqlite3.h>

#include "senderimages.h"

#include <algorithm>
#include <memory>

Q_LOGGING_CATEGORY(peopleLog, "wildos.people", QtInfoMsg)

namespace
{
const QChar sep(0x1f);

QString str(const gchar *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

QString takeStr(gchar *s)
{
    const QString out = str(s);
    g_free(s);
    return out;
}

QString keyOf(const QString &book, const QString &uid)
{
    return book + sep + uid;
}

bool splitKey(const QString &key, QString *book, QString *uid)
{
    const int at = key.indexOf(sep);
    if (at < 0) {
        return false;
    }
    *book = key.left(at);
    *uid = key.mid(at + 1);
    return true;
}

QString everyone()
{
    EBookQuery *query = e_book_query_any_field_contains("");
    const QString sexp = takeStr(e_book_query_to_string(query));
    e_book_query_unref(query);
    return sexp;
}

QStringList stringList(GList *list)
{
    QStringList out;
    for (GList *l = list; l; l = l->next) {
        const QString s = str(static_cast<const gchar *>(l->data)).trimmed();
        if (!s.isEmpty()) {
            out << s;
        }
    }
    g_list_free_full(list, g_free);
    return out;
}

// The contact's photo as Mail's sender badge, written once per address to
// the photo cache under a name that changes with the photo, so a new photo
// is a new file and the list never shows a stale copy. Only photos on this
// PC are used: a photo given as a web address is left alone.
void savePhotos(EContact *contact, const QStringList &emails, QHash<QString, QString> *out)
{
    if (emails.isEmpty()) {
        return;
    }
    auto *photo = static_cast<EContactPhoto *>(e_contact_get(contact, E_CONTACT_PHOTO));
    if (!photo) {
        return;
    }
    QByteArray data;
    if (photo->type == E_CONTACT_PHOTO_TYPE_INLINED && photo->data.inlined.data) {
        data = QByteArray(reinterpret_cast<const char *>(photo->data.inlined.data), qsizetype(photo->data.inlined.length));
    } else if (photo->type == E_CONTACT_PHOTO_TYPE_URI && photo->data.uri) {
        const QUrl url(QString::fromUtf8(photo->data.uri));
        QFile file(url.toLocalFile());
        if (url.isLocalFile() && file.size() < 8 * 1024 * 1024 && file.open(QIODevice::ReadOnly)) {
            data = file.readAll();
        }
    }
    e_contact_photo_free(photo);
    if (data.isEmpty()) {
        return;
    }
    const QString version = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex().left(10));
    const QString dir = SenderImages::photoDir();
    QImage badge;
    for (const QString &email : emails) {
        const QString address = email.trimmed().toLower();
        if (!address.contains(QLatin1Char('@'))) {
            continue;
        }
        const QString name = QString::fromLatin1(QCryptographicHash::hash(address.toUtf8(), QCryptographicHash::Sha1).toHex().left(20));
        const QString path = dir + QLatin1Char('/') + name + QLatin1Char('-') + version + QStringLiteral(".png");
        if (!QFileInfo::exists(path)) {
            if (badge.isNull()) {
                const QImage image = QImage::fromData(data);
                if (image.isNull()) {
                    return;
                }
                badge = SenderImages::photoBadge(image);
                QDir().mkpath(dir);
            }
            if (!badge.save(path, "PNG")) {
                continue;
            }
        }
        out->insert(address, path);
    }
}

// Each EMAIL or TEL line with the first of its TYPE parameters.
QList<QPair<QString, QString>> typedValues(EContact *contact, EContactField field)
{
    QList<QPair<QString, QString>> out;
    GList *attrs = e_contact_get_attributes(contact, field);
    for (GList *l = attrs; l; l = l->next) {
        auto *attr = static_cast<EVCardAttribute *>(l->data);
        const QString value = takeStr(e_vcard_attribute_get_value(attr)).trimmed();
        if (value.isEmpty()) {
            continue;
        }
        QString type;
        for (GList *t = e_vcard_attribute_get_param(attr, EVC_TYPE); t; t = t->next) {
            const QString v = str(static_cast<const gchar *>(t->data)).toUpper();
            // INTERNET, VOICE and PREF say nothing a person would read.
            if (v != QLatin1String("INTERNET") && v != QLatin1String("VOICE") && v != QLatin1String("PREF")) {
                type = v;
                break;
            }
        }
        out << qMakePair(type, value);
    }
    g_list_free_full(attrs, reinterpret_cast<GDestroyNotify>(e_vcard_attribute_free));
    return out;
}

void setTypedValues(EContact *contact, EContactField field, const char *attrName, const QVariantList &values)
{
    GList *attrs = nullptr;
    for (const QVariant &v : values) {
        const QVariantMap m = v.toMap();
        const QString value = m.value(QStringLiteral("value")).toString().trimmed();
        if (value.isEmpty()) {
            continue;
        }
        EVCardAttribute *attr = e_vcard_attribute_new(nullptr, attrName);
        const QString type = m.value(QStringLiteral("type")).toString();
        if (!type.isEmpty()) {
            e_vcard_attribute_add_param_with_value(attr, e_vcard_attribute_param_new(EVC_TYPE), type.toUtf8().constData());
        }
        e_vcard_attribute_add_value(attr, value.toUtf8().constData());
        attrs = g_list_append(attrs, attr);
    }
    e_contact_set_attributes(contact, field, attrs);
    g_list_free_full(attrs, reinterpret_cast<GDestroyNotify>(e_vcard_attribute_free));
}

QString displayName(EContact *contact)
{
    for (EContactField f : {E_CONTACT_FULL_NAME, E_CONTACT_FILE_AS, E_CONTACT_NICKNAME, E_CONTACT_ORG}) {
        const QString s = str(static_cast<const gchar *>(e_contact_get_const(contact, f))).trimmed();
        if (!s.isEmpty()) {
            return s;
        }
    }
    return {};
}

QStringList categoriesOf(EContact *contact)
{
    return stringList(static_cast<GList *>(e_contact_get(contact, E_CONTACT_CATEGORY_LIST)));
}

void setCategories(EContact *contact, const QStringList &categories)
{
    GList *list = nullptr;
    for (const QString &c : categories) {
        list = g_list_append(list, g_strdup(c.toUtf8().constData()));
    }
    e_contact_set(contact, E_CONTACT_CATEGORY_LIST, list);
    g_list_free_full(list, g_free);
}

QString initialsOf(const QString &name)
{
    const QStringList words = name.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    QString out;
    for (const QString &w : words) {
        if (w.at(0).isLetterOrNumber()) {
            out += w.at(0).toUpper();
        }
        if (out.size() == 2) {
            break;
        }
    }
    return out;
}

// The same eight colours as a sender's initials in Mail (SenderBadge).
int colourOf(const QString &text)
{
    uint h = 0;
    for (const QChar c : text.toLower()) {
        h = h * 31 + c.unicode();
    }
    return int(h % 8);
}

QString letterOf(const QString &name)
{
    const QString n = name.trimmed();
    if (n.isEmpty() || !n.at(0).isLetter()) {
        return QStringLiteral("#");
    }
    // Accents sort under their letter: Élan under E.
    return n.left(1).normalized(QString::NormalizationForm_D).left(1).toUpper();
}

// BDAY as "yyyy-MM-dd", or "--MM-dd" for a birthday kept without its
// year (vCard 4's form, which Google and iCloud both write), or empty.
QString birthdayOf(EContact *contact)
{
    EVCardAttribute *attr = e_vcard_get_attribute(E_VCARD(contact), EVC_BDAY);
    if (!attr) {
        return {};
    }
    QString v = takeStr(e_vcard_attribute_get_value(attr)).trimmed();
    v = v.section(QLatin1Char('T'), 0, 0);
    static const QRegularExpression full(QStringLiteral("^(\\d{4})-?(\\d{2})-?(\\d{2})$"));
    static const QRegularExpression partial(QStringLiteral("^--(\\d{2})-?(\\d{2})$"));
    if (const auto m = full.match(v); m.hasMatch()) {
        // Apple's stand-in year for a birthday without one.
        if (m.captured(1) == QLatin1String("1604") || m.captured(1) == QLatin1String("0000")) {
            return QStringLiteral("--%1-%2").arg(m.captured(2), m.captured(3));
        }
        return QStringLiteral("%1-%2-%3").arg(m.captured(1), m.captured(2), m.captured(3));
    }
    if (const auto m = partial.match(v); m.hasMatch()) {
        return QStringLiteral("--%1-%2").arg(m.captured(1), m.captured(2));
    }
    return {};
}

void setBirthday(EContact *contact, const QString &value)
{
    e_vcard_remove_attributes(E_VCARD(contact), nullptr, EVC_BDAY);
    if (value.isEmpty()) {
        return;
    }
    EVCardAttribute *attr = e_vcard_attribute_new(nullptr, EVC_BDAY);
    e_vcard_attribute_add_value(attr, value.toUtf8().constData());
    e_vcard_append_attribute(E_VCARD(contact), attr);
}

QList<QByteArray> splitCards(const QByteArray &data)
{
    QList<QByteArray> cards;
    static const QRegularExpression card(QStringLiteral("BEGIN:VCARD.*?END:VCARD"),
                                         QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    auto it = card.globalMatch(QString::fromUtf8(data));
    while (it.hasNext()) {
        cards << it.next().captured(0).toUtf8();
    }
    return cards;
}
}

QString PeopleEngine::favouriteCategory()
{
    return QStringLiteral("Favourites");
}

PeopleEngine *PeopleEngine::instance()
{
    static PeopleEngine *engine = new PeopleEngine();
    return engine;
}

PeopleEngine *PeopleEngine::create(QQmlEngine *, QJSEngine *)
{
    PeopleEngine *engine = instance();
    QJSEngine::setObjectOwnership(engine, QJSEngine::CppOwnership);
    return engine;
}

PeopleEngine::PeopleEngine(QObject *parent)
    : QObject(parent)
{
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(150);
    connect(&m_reloadTimer, &QTimer::timeout, this, &PeopleEngine::reloadPending);
    m_cancel = g_cancellable_new();
    e_source_registry_new(m_cancel, &PeopleEngine::onRegistryReady, this);
    m_googleTimer.setInterval(15 * 60 * 1000);
    m_googleTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&m_googleTimer, &QTimer::timeout, this, &PeopleEngine::refresh);
    m_googleTimer.start();
    m_syncHold.setSingleShot(true);
    m_syncHold.setInterval(700);
    connect(&m_syncHold, &QTimer::timeout, this, &PeopleEngine::syncingChanged);
    // Back online: catch up now rather than at the next timed sync.
    connect(WorkOffline::instance(), &WorkOffline::activeChanged, this, [this]() {
        if (!WorkOffline::instance()->active()) {
            refresh();
        }
    });
}

PeopleEngine::~PeopleEngine()
{
    g_cancellable_cancel(m_cancel);
    for (EBookClientView *view : std::as_const(m_views)) {
        e_book_client_view_stop(view, nullptr);
        g_object_unref(view);
    }
    for (EBookClient *client : std::as_const(m_clients)) {
        if (client) {
            g_object_unref(client);
        }
    }
    g_clear_object(&m_registry);
    g_clear_object(&m_cancel);
}

void PeopleEngine::onRegistryReady(GObject *, GAsyncResult *result, gpointer data)
{
    auto *self = static_cast<PeopleEngine *>(data);
    GError *error = nullptr;
    ESourceRegistry *registry = e_source_registry_new_finish(result, &error);
    if (!registry) {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
            qCWarning(peopleLog) << "the address book service didn't start:" << (error ? error->message : "");
            self->m_problem = tr("The contacts service didn't start.");
            Q_EMIT self->readyChanged();
        }
        g_clear_error(&error);
        return;
    }
    self->m_registry = registry;
    for (const char *signal : {"source-added", "source-removed", "source-changed", "source-enabled", "source-disabled"}) {
        g_signal_connect(registry, signal, G_CALLBACK(&PeopleEngine::onSourceChanged), self);
    }
    self->rebuildBooks();
    Q_EMIT self->readyChanged();
}

void PeopleEngine::onSourceChanged(ESourceRegistry *, ESource *, gpointer data)
{
    auto *self = static_cast<PeopleEngine *>(data);
    QMetaObject::invokeMethod(self, &PeopleEngine::rebuildBooks, Qt::QueuedConnection);
}

void PeopleEngine::rebuildBooks()
{
    if (!m_registry) {
        return;
    }
    QList<Book> books;
    QSet<QString> present;
    QHash<QString, int> perAccount;
    GList *sources = e_source_registry_list_enabled(m_registry, E_SOURCE_EXTENSION_ADDRESS_BOOK);
    for (GList *l = sources; l; l = l->next) {
        auto *source = E_SOURCE(l->data);
        Book b;
        b.uid = str(e_source_get_uid(source));
        b.name = str(e_source_get_display_name(source));
        const QString parentUid = str(e_source_get_parent(source));
        if (!parentUid.isEmpty() && !parentUid.endsWith(QLatin1String("-stub"))) {
            if (ESource *parent = e_source_registry_ref_source(m_registry, parentUid.toUtf8().constData())) {
                b.account = str(e_source_get_display_name(parent));
                g_object_unref(parent);
            }
        }
        if (b.uid == QLatin1String("system-address-book")) {
            b.name = tr("On this PC");
        }
        if (e_source_has_extension(source, E_SOURCE_EXTENSION_AUTHENTICATION)) {
            auto *auth = static_cast<ESourceAuthentication *>(e_source_get_extension(source, E_SOURCE_EXTENSION_AUTHENTICATION));
            b.google = str(e_source_authentication_get_host(auth)).endsWith(QLatin1String("googleapis.com"));
        }
        if (e_source_has_extension(source, E_SOURCE_EXTENSION_ADDRESS_BOOK)) {
            auto *backend = E_SOURCE_BACKEND(e_source_get_extension(source, E_SOURCE_EXTENSION_ADDRESS_BOOK));
            b.remote = g_strcmp0(e_source_backend_get_backend_name(backend), "local") != 0;
        }
        EBookClient *c = m_clients.value(b.uid);
        b.readOnly = c && e_client_is_readonly(E_CLIENT(c));
        // Google keeps a list as a contact with many addresses.
        b.lists = c && !b.readOnly && !b.google && e_client_check_capability(E_CLIENT(c), "contact-lists");
        if (!b.account.isEmpty()) {
            ++perAccount[b.account];
        }
        books << b;
        present.insert(b.uid);
        if (!m_clients.contains(b.uid)) {
            connectClient(source);
        }
    }
    g_list_free_full(sources, g_object_unref);

    // One list per account, named after it; an account with several
    // address books names each after the account too.
    for (Book &b : books) {
        if (!b.account.isEmpty()) {
            b.name = perAccount.value(b.account) > 1 ? tr("%1, %2").arg(b.account, b.name) : b.account;
        }
    }
    QCollator byName(RegionLocale::collation());
    byName.setCaseSensitivity(Qt::CaseInsensitive);
    std::stable_sort(books.begin(), books.end(), [&byName](const Book &a, const Book &b) {
        // This PC's book last, the accounts A to Z before it.
        const bool la = a.account.isEmpty();
        const bool lb = b.account.isEmpty();
        if (la != lb) {
            return lb;
        }
        return byName.compare(a.name, b.name) < 0;
    });

    bool dropped = false;
    for (const QString &uid : m_clients.keys()) {
        if (!present.contains(uid)) {
            dropClient(uid);
            dropped = true;
        }
    }
    m_books = books;
    if (dropped) {
        flatten();
    } else {
        ++m_revision;
        Q_EMIT contactsChanged();
    }
}

void PeopleEngine::connectClient(ESource *source)
{
    const QString uid = str(e_source_get_uid(source));
    m_clients.insert(uid, nullptr);
    e_book_client_connect(source, 30, m_cancel, &PeopleEngine::onClientConnected, new QString(uid));
}

void PeopleEngine::onClientConnected(GObject *, GAsyncResult *result, gpointer data)
{
    const QString uid = *static_cast<QString *>(data);
    delete static_cast<QString *>(data);
    GError *error = nullptr;
    EClient *client = e_book_client_connect_finish(result, &error);
    PeopleEngine *self = instance();
    if (!client) {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
            qCWarning(peopleLog) << "couldn't open address book" << uid << (error ? error->message : "");
            self->m_clients.remove(uid);
        }
        g_clear_error(&error);
        return;
    }
    if (!self->m_clients.contains(uid)) {
        g_object_unref(client);
        return;
    }
    self->m_clients.insert(uid, E_BOOK_CLIENT(client));
    self->rebuildBooks();
    self->startView(uid);
    self->reload(uid);
    for (const Book &b : std::as_const(self->m_books)) {
        if (b.uid == uid && b.google) {
            self->syncGoogle(E_BOOK_CLIENT(client), uid);
        }
    }
}

// Google's CardDAV server never changes its getctag, the "has anything
// changed" mark evolution-data-server compares before listing a book, so
// after the first sync no new or edited Google contact ever came down
// (its sync-token does change, but the CardDAV backend uses the ctag).
// Forgetting the stored mark makes the next refresh list the book in full;
// unchanged contacts are skipped by their etags, so it stays cheap.
void PeopleEngine::syncGoogle(EBookClient *client, const QString &uid)
{
    if (WorkOffline::instance()->active()) {
        return;
    }
    const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
        + QStringLiteral("/evolution/addressbook/%1/cache.db").arg(uid);
    sqlite3 *db = nullptr;
    if (QFile::exists(path) && sqlite3_open_v2(path.toUtf8().constData(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK) {
        sqlite3_busy_timeout(db, 2000);
        if (sqlite3_exec(db, "DELETE FROM ECacheKeys WHERE key = 'user::ebmb::sync-tag'", nullptr, nullptr, nullptr) != SQLITE_OK) {
            qCWarning(peopleLog) << "couldn't reset the Google sync mark" << sqlite3_errmsg(db);
        }
    }
    sqlite3_close(db);
    startRefresh(E_CLIENT(client));
}

void PeopleEngine::startRefresh(EClient *client)
{
    if (WorkOffline::instance()->active()) {
        return;
    }
    if (m_syncing++ == 0) {
        m_syncHold.start();
        Q_EMIT syncingChanged();
    }
    e_client_refresh(client, m_cancel, &PeopleEngine::onRefreshed, nullptr);
}

void PeopleEngine::onRefreshed(GObject *object, GAsyncResult *result, gpointer)
{
    GError *error = nullptr;
    e_client_refresh_finish(E_CLIENT(object), result, &error);
    const bool cancelled = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    g_clear_error(&error);
    if (cancelled) {
        return;
    }
    PeopleEngine *self = instance();
    if (--self->m_syncing == 0) {
        Q_EMIT self->syncingChanged();
    }
}


void PeopleEngine::dropClient(const QString &uid)
{
    if (EBookClientView *view = m_views.take(uid)) {
        g_signal_handlers_disconnect_by_data(view, this);
        e_book_client_view_stop(view, nullptr);
        g_object_unref(view);
    }
    if (EBookClient *client = m_clients.take(uid)) {
        g_object_unref(client);
    }
    m_perBook.remove(uid);
    m_listsPerBook.remove(uid);
    SenderImages::instance()->setContactPhotos(uid, {});
}

// Only a sign that the book changed; its contacts are fetched again.
void PeopleEngine::startView(const QString &uid)
{
    EBookClient *client = m_clients.value(uid);
    if (!client) {
        return;
    }
    e_book_client_get_view(client, everyone().toUtf8().constData(), m_cancel, &PeopleEngine::onViewReady, new QString(uid));
}

void PeopleEngine::onViewReady(GObject *object, GAsyncResult *result, gpointer data)
{
    const QString uid = *static_cast<QString *>(data);
    delete static_cast<QString *>(data);
    EBookClientView *view = nullptr;
    GError *error = nullptr;
    if (!e_book_client_get_view_finish(E_BOOK_CLIENT(object), result, &view, &error)) {
        g_clear_error(&error);
        return;
    }
    PeopleEngine *self = instance();
    if (!self->m_clients.value(uid)) {
        g_object_unref(view);
        return;
    }
    if (EBookClientView *old = self->m_views.take(uid)) {
        g_signal_handlers_disconnect_by_data(old, self);
        e_book_client_view_stop(old, nullptr);
        g_object_unref(old);
    }
    // The first batch is what reload already has; only changes matter.
    e_book_client_view_set_flags(view, E_BOOK_CLIENT_VIEW_FLAGS_NONE, nullptr);
    for (const char *signal : {"objects-added", "objects-modified", "objects-removed"}) {
        g_signal_connect(view, signal, G_CALLBACK(&PeopleEngine::onViewObjects), self);
    }
    e_book_client_view_start(view, nullptr);
    self->m_views.insert(uid, view);
}

void PeopleEngine::onViewObjects(EBookClientView *view, gpointer, gpointer data)
{
    auto *self = static_cast<PeopleEngine *>(data);
    for (auto it = self->m_views.cbegin(); it != self->m_views.cend(); ++it) {
        if (it.value() == view) {
            self->scheduleReload(it.key());
            return;
        }
    }
}

void PeopleEngine::scheduleReload(const QString &uid)
{
    m_pending.insert(uid);
    m_reloadTimer.start();
}

void PeopleEngine::reloadPending()
{
    const QSet<QString> pending = m_pending;
    m_pending.clear();
    for (const QString &uid : pending) {
        reload(uid);
    }
}

void PeopleEngine::run(std::function<void()> work, std::function<void()> done)
{
    QPointer<PeopleEngine> self(this);
    QThreadPool::globalInstance()->start([self, work, done]() {
        work();
        if (done && self) {
            QMetaObject::invokeMethod(self, done, Qt::QueuedConnection);
        }
    });
}

void PeopleEngine::reload(const QString &uid)
{
    EBookClient *client = m_clients.value(uid);
    if (!client) {
        return;
    }
    g_object_ref(client);
    auto result = std::make_shared<QList<Person>>();
    auto lists = std::make_shared<QList<ContactList>>();
    auto photos = std::make_shared<QHash<QString, QString>>();
    const QString sexp = everyone();
    run([client, uid, sexp, result, lists, photos]() {
        GSList *contacts = nullptr;
        GError *error = nullptr;
        if (!e_book_client_get_contacts_sync(client, sexp.toUtf8().constData(), &contacts, nullptr, &error)) {
            qCWarning(peopleLog) << "couldn't read address book" << uid << (error ? error->message : "");
            g_clear_error(&error);
        }
        const QString favourite = favouriteCategory();
        for (GSList *l = contacts; l; l = l->next) {
            auto *contact = E_CONTACT(l->data);
            if (isList(contact)) {
                ContactList group;
                group.bookUid = uid;
                group.uid = str(static_cast<const gchar *>(e_contact_get_const(contact, E_CONTACT_UID)));
                group.key = keyOf(uid, group.uid);
                group.name = displayName(contact);
                group.members = membersOf(contact);
                lists->append(group);
                continue;
            }
            Person p;
            p.bookUid = uid;
            p.uid = str(static_cast<const gchar *>(e_contact_get_const(contact, E_CONTACT_UID)));
            p.key = keyOf(uid, p.uid);
            for (const auto &e : typedValues(contact, E_CONTACT_EMAIL)) {
                p.emails << e.second;
            }
            for (const auto &t : typedValues(contact, E_CONTACT_TEL)) {
                p.phones << t.second;
            }
            savePhotos(contact, p.emails, photos.get());
            p.name = displayName(contact);
            if (p.name.isEmpty()) {
                p.name = !p.emails.isEmpty() ? p.emails.first() : !p.phones.isEmpty() ? p.phones.first() : tr("(No name)");
            }
            const QStringList categories = categoriesOf(contact);
            p.favourite = categories.contains(favourite, Qt::CaseInsensitive);
            for (const QString &c : categories) {
                if (c.compare(favourite, Qt::CaseInsensitive) != 0) {
                    p.groups << c;
                }
            }
            result->append(p);
        }
        g_slist_free_full(contacts, g_object_unref);
        g_object_unref(client);
    }, [this, uid, result, lists, photos]() {
        if (!m_clients.value(uid)) {
            return;
        }
        m_perBook.insert(uid, *result);
        m_listsPerBook.insert(uid, *lists);
        SenderImages::instance()->setContactPhotos(uid, *photos);
        flatten();
    });
}

void PeopleEngine::flatten()
{
    m_contacts.clear();
    m_byKey.clear();
    m_byAddress.clear();
    for (const QList<Person> &list : std::as_const(m_perBook)) {
        m_contacts << list;
    }
    QCollator collator(RegionLocale::collation());
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setIgnorePunctuation(true);
    std::sort(m_contacts.begin(), m_contacts.end(), [&collator](const Person &a, const Person &b) {
        return collator.compare(a.name, b.name) < 0;
    });
    for (int i = 0; i < m_contacts.size(); ++i) {
        m_byKey.insert(m_contacts[i].key, i);
        for (const QString &email : std::as_const(m_contacts[i].emails)) {
            m_byAddress.insert(email.toLower(), i);
        }
    }
    m_lists.clear();
    for (const QList<ContactList> &lists : std::as_const(m_listsPerBook)) {
        m_lists << lists;
    }
    ++m_revision;
    Q_EMIT contactsChanged();
}

EBookClient *PeopleEngine::client(const QString &uid) const
{
    return m_clients.value(uid);
}

const PeopleEngine::Person *PeopleEngine::find(const QString &key) const
{
    const int i = m_byKey.value(key, -1);
    return i >= 0 ? &m_contacts[i] : nullptr;
}

QVariantList PeopleEngine::books() const
{
    QHash<QString, int> counts;
    for (const Person &p : m_contacts) {
        ++counts[p.bookUid];
    }
    QVariantList out;
    for (const Book &b : m_books) {
        out << QVariantMap{
            {QStringLiteral("uid"), b.uid},
            {QStringLiteral("name"), b.name},
            {QStringLiteral("account"), b.account},
            {QStringLiteral("readOnly"), b.readOnly},
            {QStringLiteral("count"), counts.value(b.uid)},
            {QStringLiteral("lists"), b.lists},
        };
    }
    return out;
}

QVariantList PeopleEngine::groups() const
{
    QMap<QString, int> counts;
    QHash<QString, QString> spelling;
    for (const Person &p : m_contacts) {
        for (const QString &g : p.groups) {
            const QString k = g.toLower();
            ++counts[k];
            spelling.insert(k, g);
        }
    }
    for (const QString &g : QSettings().value(QStringLiteral("people/emptyGroups")).toStringList()) {
        const QString k = g.toLower();
        if (!counts.contains(k)) {
            counts.insert(k, 0);
            spelling.insert(k, g);
        }
    }
    QVariantList out;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        const QString name = spelling.value(it.key());
        out << QVariantMap{
            {QStringLiteral("kind"), QStringLiteral("group")},
            {QStringLiteral("value"), name},
            {QStringLiteral("name"), name},
            {QStringLiteral("count"), it.value()},
            {QStringLiteral("readOnly"), false},
        };
    }
    for (const ContactList &l : m_lists) {
        const EBookClient *c = client(l.bookUid);
        out << QVariantMap{
            {QStringLiteral("kind"), QStringLiteral("list")},
            {QStringLiteral("value"), l.key},
            {QStringLiteral("name"), l.name},
            {QStringLiteral("count"), int(list(QStringLiteral("list"), l.key, {}).size())},
            {QStringLiteral("readOnly"), !c || e_client_is_readonly(E_CLIENT(c)) != FALSE},
        };
    }
    QCollator byName(RegionLocale::collation());
    byName.setCaseSensitivity(Qt::CaseInsensitive);
    std::stable_sort(out.begin(), out.end(), [&byName](const QVariant &a, const QVariant &b) {
        return byName.compare(a.toMap().value(QStringLiteral("name")).toString(), b.toMap().value(QStringLiteral("name")).toString()) < 0;
    });
    return out;
}

int PeopleEngine::favourites() const
{
    return int(std::count_if(m_contacts.cbegin(), m_contacts.cend(), [](const Person &p) {
        return p.favourite;
    }));
}

QString PeopleEngine::defaultBook() const
{
    for (const Book &b : m_books) {
        if (!b.account.isEmpty() && !b.readOnly && m_clients.value(b.uid)) {
            return b.uid;
        }
    }
    return QStringLiteral("system-address-book");
}

QVariantList PeopleEngine::list(const QString &kind, const QString &value, const QString &text) const
{
    const QString needle = text.trimmed();
    QVariantList out;
    QList<Person> members;
    if (kind == QLatin1String("list")) {
        if (const ContactList *group = findList(value)) {
            QSet<QString> seen;
            for (const Member &m : group->members) {
                const QString address = addressOf(*group, m);
                if (address.isEmpty() || seen.contains(address.toLower())) {
                    continue;
                }
                seen.insert(address.toLower());
                const Person *known = personOf(*group, m);
                Person p = known ? *known : Person();
                if (!known) {
                    p.name = m.name.isEmpty() ? address : m.name;
                }
                p.emails.removeAll(address);
                p.emails.prepend(address);
                members << p;
            }
            QCollator collator(RegionLocale::collation());
            collator.setCaseSensitivity(Qt::CaseInsensitive);
            std::stable_sort(members.begin(), members.end(), [&collator](const Person &a, const Person &b) {
                return collator.compare(a.name, b.name) < 0;
            });
        }
    }
    for (const Person &p : kind == QLatin1String("list") ? std::as_const(members) : m_contacts) {
        if (kind == QLatin1String("favourites") && !p.favourite) {
            continue;
        }
        if (kind == QLatin1String("group") && !p.groups.contains(value, Qt::CaseInsensitive)) {
            continue;
        }
        if (kind == QLatin1String("book") && p.bookUid != value) {
            continue;
        }
        if (!needle.isEmpty()) {
            bool hit = p.name.contains(needle, Qt::CaseInsensitive);
            for (const QString &e : p.emails) {
                hit = hit || e.contains(needle, Qt::CaseInsensitive);
            }
            const QString digits = QString(needle).remove(QRegularExpression(QStringLiteral("[^0-9+]")));
            for (const QString &t : p.phones) {
                hit = hit || (!digits.isEmpty() && QString(t).remove(QRegularExpression(QStringLiteral("[^0-9+]"))).contains(digits));
            }
            if (!hit) {
                continue;
            }
        }
        out << QVariantMap{
            {QStringLiteral("key"), p.key},
            {QStringLiteral("name"), p.name},
            {QStringLiteral("initials"), initialsOf(p.name)},
            {QStringLiteral("colour"), colourOf(p.emails.value(0, p.name))},
            {QStringLiteral("detail"), !p.emails.isEmpty() ? p.emails.first() : p.phones.value(0)},
            {QStringLiteral("favourite"), p.favourite},
            {QStringLiteral("letter"), letterOf(p.name)},
            {QStringLiteral("hasEmail"), !p.emails.isEmpty()},
            {QStringLiteral("hasPhone"), !p.phones.isEmpty()},
        };
    }
    return out;
}

QVariantMap PeopleEngine::contact(const QString &key) const
{
    QString bookUid, uid;
    if (!splitKey(key, &bookUid, &uid)) {
        return {};
    }
    EBookClient *c = client(bookUid);
    if (!c) {
        return {};
    }
    EContact *contact = nullptr;
    GError *error = nullptr;
    if (!e_book_client_get_contact_sync(c, uid.toUtf8().constData(), &contact, nullptr, &error)) {
        qCWarning(peopleLog) << "couldn't read contact:" << (error ? error->message : "");
        g_clear_error(&error);
        return {};
    }
    QVariantList emails, phones;
    for (const auto &e : typedValues(contact, E_CONTACT_EMAIL)) {
        emails << QVariantMap{{QStringLiteral("type"), e.first}, {QStringLiteral("value"), e.second}};
    }
    for (const auto &t : typedValues(contact, E_CONTACT_TEL)) {
        phones << QVariantMap{{QStringLiteral("type"), t.first}, {QStringLiteral("value"), t.second}};
    }
    QString given, family;
    if (auto *n = static_cast<EContactName *>(e_contact_get(contact, E_CONTACT_NAME))) {
        given = str(n->given);
        family = str(n->family);
        e_contact_name_free(n);
    }
    const QStringList categories = categoriesOf(contact);
    QStringList groups;
    for (const QString &g : categories) {
        if (g.compare(favouriteCategory(), Qt::CaseInsensitive) != 0) {
            groups << g;
        }
    }
    QStringList lists;
    for (const ContactList &l : m_lists) {
        for (const auto &e : emails) {
            if (inList(l.key, e.toMap().value(QStringLiteral("value")).toString())) {
                lists << l.name;
                break;
            }
        }
    }
    QString bookName;
    for (const Book &b : m_books) {
        if (b.uid == bookUid) {
            bookName = b.name;
        }
    }
    QString name = displayName(contact);
    QVariantMap m{
        {QStringLiteral("key"), key},
        {QStringLiteral("name"), name},
        {QStringLiteral("given"), given},
        {QStringLiteral("family"), family},
        {QStringLiteral("company"), str(static_cast<const gchar *>(e_contact_get_const(contact, E_CONTACT_ORG)))},
        {QStringLiteral("initials"), initialsOf(name)},
        {QStringLiteral("emails"), emails},
        {QStringLiteral("phones"), phones},
        {QStringLiteral("birthday"), birthdayOf(contact)},
        {QStringLiteral("notes"), str(static_cast<const gchar *>(e_contact_get_const(contact, E_CONTACT_NOTE)))},
        {QStringLiteral("groups"), groups},
        {QStringLiteral("lists"), lists},
        {QStringLiteral("favourite"), categories.contains(favouriteCategory(), Qt::CaseInsensitive)},
        {QStringLiteral("bookUid"), bookUid},
        {QStringLiteral("bookName"), bookName},
        {QStringLiteral("readOnly"), e_client_is_readonly(E_CLIENT(c)) != FALSE},
    };
    const Person *p = find(key);
    m.insert(QStringLiteral("colour"), colourOf(p && !p->emails.isEmpty() ? p->emails.first() : name));
    m.insert(QStringLiteral("photo"), photoFile(contact));
    g_object_unref(contact);
    return m;
}

namespace
{
// A photo given as a file: made square from its middle and no larger than
// 256 pixels, so it stays small in the address book and on the server.
void setPhoto(EContact *contact, const QString &url)
{
    if (url.isEmpty()) {
        e_contact_set(contact, E_CONTACT_PHOTO, nullptr);
        return;
    }
    QImage image(QUrl(url).toLocalFile());
    if (image.isNull()) {
        return;
    }
    const int side = std::min(image.width(), image.height());
    image = image.copy((image.width() - side) / 2, (image.height() - side) / 2, side, side);
    if (side > 256) {
        image = image.scaled(256, 256, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    image.convertToFormat(QImage::Format_RGB32).save(&buffer, "JPEG", 88);
    EContactPhoto photo = {};
    photo.type = E_CONTACT_PHOTO_TYPE_INLINED;
    photo.data.inlined.mime_type = const_cast<gchar *>("image/jpeg");
    photo.data.inlined.data = reinterpret_cast<guchar *>(jpeg.data());
    photo.data.inlined.length = gsize(jpeg.size());
    e_contact_set(contact, E_CONTACT_PHOTO, &photo);
}

void fill(EContact *contact, const QVariantMap &data)
{
    const QString name = data.value(QStringLiteral("name")).toString().simplified();
    e_contact_set(contact, E_CONTACT_FULL_NAME, name.isEmpty() ? nullptr : name.toUtf8().constData());
    e_contact_set(contact, E_CONTACT_FILE_AS, name.isEmpty() ? nullptr : name.toUtf8().constData());
    EContactName *n = e_contact_name_from_string(name.toUtf8().constData());
    e_contact_set(contact, E_CONTACT_NAME, n);
    e_contact_name_free(n);
    const QString company = data.value(QStringLiteral("company")).toString().trimmed();
    e_contact_set(contact, E_CONTACT_ORG, company.isEmpty() ? nullptr : company.toUtf8().constData());
    setTypedValues(contact, E_CONTACT_EMAIL, EVC_EMAIL, data.value(QStringLiteral("emails")).toList());
    setTypedValues(contact, E_CONTACT_TEL, EVC_TEL, data.value(QStringLiteral("phones")).toList());
    const QString notes = data.value(QStringLiteral("notes")).toString().trimmed();
    e_contact_set(contact, E_CONTACT_NOTE, notes.isEmpty() ? nullptr : notes.toUtf8().constData());
    if (data.contains(QStringLiteral("birthday"))) {
        setBirthday(contact, data.value(QStringLiteral("birthday")).toString());
    }
    // "photo" absent leaves it as it is; empty takes it off.
    if (data.contains(QStringLiteral("photo"))) {
        setPhoto(contact, data.value(QStringLiteral("photo")).toString());
    }
    if (data.contains(QStringLiteral("groups"))) {
        QStringList categories = data.value(QStringLiteral("groups")).toStringList();
        if (data.value(QStringLiteral("favourite")).toBool()) {
            categories << PeopleEngine::favouriteCategory();
        }
        setCategories(contact, categories);
    }
}
}

void PeopleEngine::saveContact(const QVariantMap &data)
{
    const QString key = data.value(QStringLiteral("key")).toString();
    if (!key.isEmpty()) {
        change(key, [data](EContact *contact) {
            fill(contact, data);
        });
        return;
    }
    QString bookUid = data.value(QStringLiteral("bookUid")).toString();
    if (bookUid.isEmpty()) {
        bookUid = defaultBook();
    }
    EBookClient *c = client(bookUid);
    if (!c) {
        Q_EMIT notice(tr("That address book isn't open yet. Try again in a moment."));
        return;
    }
    g_object_ref(c);
    auto added = std::make_shared<QString>();
    auto error = std::make_shared<QString>();
    run([c, data, added, error]() {
        EContact *contact = e_contact_new();
        fill(contact, data);
        gchar *uid = nullptr;
        GError *err = nullptr;
        if (e_book_client_add_contact_sync(c, contact, E_BOOK_OPERATION_FLAG_NONE, &uid, nullptr, &err)) {
            *added = takeStr(uid);
        } else {
            *error = str(err ? err->message : "");
        }
        g_clear_error(&err);
        g_object_unref(contact);
        g_object_unref(c);
    }, [this, bookUid, added, error]() {
        if (!error->isEmpty()) {
            Q_EMIT notice(tr("The contact wasn't saved. %1").arg(*error));
            return;
        }
        scheduleReload(bookUid);
        Q_EMIT saved(keyOf(bookUid, *added));
    });
}

void PeopleEngine::change(const QString &key, std::function<void(EContact *)> edit)
{
    QString bookUid, uid;
    if (!splitKey(key, &bookUid, &uid)) {
        return;
    }
    EBookClient *c = client(bookUid);
    if (!c) {
        return;
    }
    g_object_ref(c);
    auto error = std::make_shared<QString>();
    run([c, uid, edit, error]() {
        EContact *contact = nullptr;
        GError *err = nullptr;
        if (e_book_client_get_contact_sync(c, uid.toUtf8().constData(), &contact, nullptr, &err)) {
            edit(contact);
            if (!e_book_client_modify_contact_sync(c, contact, E_BOOK_OPERATION_FLAG_NONE, nullptr, &err)) {
                *error = str(err ? err->message : "");
            }
            g_object_unref(contact);
        } else {
            *error = str(err ? err->message : "");
        }
        g_clear_error(&err);
        g_object_unref(c);
    }, [this, key, bookUid, error]() {
        if (!error->isEmpty()) {
            Q_EMIT notice(tr("The contact wasn't saved. %1").arg(*error));
            return;
        }
        scheduleReload(bookUid);
        Q_EMIT saved(key);
    });
}

void PeopleEngine::removeContacts(const QStringList &keys)
{
    QHash<QString, QStringList> perBook;
    for (const QString &key : keys) {
        QString bookUid, uid;
        if (splitKey(key, &bookUid, &uid) && client(bookUid)) {
            perBook[bookUid] << uid;
        }
    }
    for (auto it = perBook.cbegin(); it != perBook.cend(); ++it) {
        const QString bookUid = it.key();
        const QStringList uids = it.value();
        // Gone from the list at once; the service catches up.
        if (m_perBook.contains(bookUid)) {
            auto &list = m_perBook[bookUid];
            list.erase(std::remove_if(list.begin(), list.end(), [&uids](const Person &p) {
                return uids.contains(p.uid);
            }), list.end());
        }
        EBookClient *c = client(bookUid);
        g_object_ref(c);
        auto error = std::make_shared<QString>();
        run([c, uids, error]() {
            for (const QString &uid : uids) {
                GError *err = nullptr;
                if (!e_book_client_remove_contact_by_uid_sync(c, uid.toUtf8().constData(), E_BOOK_OPERATION_FLAG_NONE, nullptr, &err)) {
                    *error = str(err ? err->message : "");
                }
                g_clear_error(&err);
            }
            g_object_unref(c);
        }, [this, bookUid, error]() {
            if (!error->isEmpty()) {
                Q_EMIT notice(tr("Not every contact was deleted. %1").arg(*error));
            }
            scheduleReload(bookUid);
        });
    }
    flatten();
}

void PeopleEngine::setFavourite(const QString &key, bool favourite)
{
    if (m_byKey.contains(key)) {
        m_contacts[m_byKey.value(key)].favourite = favourite;
        ++m_revision;
        Q_EMIT contactsChanged();
    }
    change(key, [favourite](EContact *contact) {
        QStringList categories = categoriesOf(contact);
        categories.removeIf([](const QString &c) {
            return c.compare(favouriteCategory(), Qt::CaseInsensitive) == 0;
        });
        if (favourite) {
            categories << favouriteCategory();
        }
        setCategories(contact, categories);
    });
}

void PeopleEngine::addToGroup(const QString &key, const QString &group)
{
    const QString g = group.trimmed();
    if (g.isEmpty() || g.compare(favouriteCategory(), Qt::CaseInsensitive) == 0) {
        return;
    }
    change(key, [g](EContact *contact) {
        QStringList categories = categoriesOf(contact);
        if (!categories.contains(g, Qt::CaseInsensitive)) {
            categories << g;
            setCategories(contact, categories);
        }
    });
    QStringList empty = QSettings().value(QStringLiteral("people/emptyGroups")).toStringList();
    if (empty.removeAll(g) > 0) {
        QSettings().setValue(QStringLiteral("people/emptyGroups"), empty);
    }
}

void PeopleEngine::removeFromGroup(const QString &key, const QString &group)
{
    change(key, [group](EContact *contact) {
        QStringList categories = categoriesOf(contact);
        categories.removeIf([&group](const QString &c) {
            return c.compare(group, Qt::CaseInsensitive) == 0;
        });
        setCategories(contact, categories);
    });
}

void PeopleEngine::changeCategories(const QString &group, std::function<void(QStringList &)> edit)
{
    QStringList empty = QSettings().value(QStringLiteral("people/emptyGroups")).toStringList();
    if (empty.contains(group, Qt::CaseInsensitive)) {
        edit(empty);
        QSettings().setValue(QStringLiteral("people/emptyGroups"), empty);
        ++m_revision;
        Q_EMIT contactsChanged();
    }
    QHash<QString, QStringList> perBook;
    for (const Person &p : std::as_const(m_contacts)) {
        if (p.groups.contains(group, Qt::CaseInsensitive) && client(p.bookUid)) {
            perBook[p.bookUid] << p.uid;
        }
    }
    for (auto it = perBook.cbegin(); it != perBook.cend(); ++it) {
        const QString bookUid = it.key();
        const QStringList uids = it.value();
        EBookClient *c = client(bookUid);
        g_object_ref(c);
        auto error = std::make_shared<QString>();
        run([c, uids, edit, error]() {
            for (const QString &uid : uids) {
                EContact *contact = nullptr;
                GError *err = nullptr;
                if (e_book_client_get_contact_sync(c, uid.toUtf8().constData(), &contact, nullptr, &err)) {
                    QStringList categories = categoriesOf(contact);
                    edit(categories);
                    setCategories(contact, categories);
                    e_book_client_modify_contact_sync(c, contact, E_BOOK_OPERATION_FLAG_NONE, nullptr, &err);
                    g_object_unref(contact);
                }
                if (err) {
                    *error = str(err->message);
                    g_clear_error(&err);
                }
            }
            g_object_unref(c);
        }, [this, bookUid, error]() {
            if (!error->isEmpty()) {
                Q_EMIT notice(tr("The group wasn't saved. %1").arg(*error));
            }
            scheduleReload(bookUid);
        });
    }
}

void PeopleEngine::renameGroup(const QString &group, const QString &name)
{
    const QString to = name.trimmed();
    if (to.isEmpty() || to == group || to.compare(favouriteCategory(), Qt::CaseInsensitive) == 0) {
        return;
    }
    changeCategories(group, [group, to](QStringList &categories) {
        categories.removeIf([&](const QString &c) {
            return c.compare(group, Qt::CaseInsensitive) == 0 || c.compare(to, Qt::CaseInsensitive) == 0;
        });
        categories << to;
    });
}

void PeopleEngine::removeGroup(const QString &group)
{
    changeCategories(group, [group](QStringList &categories) {
        categories.removeIf([&group](const QString &c) {
            return c.compare(group, Qt::CaseInsensitive) == 0;
        });
    });
}

namespace
{
// Apple's address book servers keep groups this way, others as vCard 4 does.
const char *const appleKind = "X-ADDRESSBOOKSERVER-KIND";
const char *const appleMember = "X-ADDRESSBOOKSERVER-MEMBER";
const char *const kind = "KIND";
const char *const member = "MEMBER";

bool saysGroup(EContact *contact, const char *name)
{
    EVCardAttribute *attr = e_vcard_get_attribute(E_VCARD(contact), name);
    return attr && takeStr(e_vcard_attribute_get_value(attr)).trimmed().compare(QLatin1String("group"), Qt::CaseInsensitive) == 0;
}

QString paramOf(EVCardAttribute *attr, const char *name)
{
    GList *values = e_vcard_attribute_get_param(attr, name);
    return values ? str(static_cast<const gchar *>(values->data)).trimmed() : QString();
}

// "Ann <ann@example.com>" in its two parts.
void splitAddress(const QString &text, QString *name, QString *address)
{
    static const QRegularExpression named(QStringLiteral("^\\s*\"?([^\"<]*?)\"?\\s*<([^>]+)>\\s*$"));
    const auto m = named.match(text);
    *name = m.hasMatch() ? m.captured(1).trimmed() : QString();
    *address = m.hasMatch() ? m.captured(2).trimmed() : text.trimmed();
}

QString withoutUrn(const QString &uid)
{
    return uid.startsWith(QLatin1String("urn:uuid:"), Qt::CaseInsensitive) ? uid.mid(9) : uid;
}
}

bool PeopleEngine::isList(EContact *contact)
{
    return e_contact_get(contact, E_CONTACT_IS_LIST) || saysGroup(contact, appleKind) || saysGroup(contact, kind);
}

QList<PeopleEngine::Member> PeopleEngine::membersOf(EContact *contact)
{
    QList<Member> out;
    for (GList *l = e_vcard_get_attributes(E_VCARD(contact)); l; l = l->next) {
        auto *attr = static_cast<EVCardAttribute *>(l->data);
        const QString name = str(e_vcard_attribute_get_name(attr)).toUpper();
        Member m;
        if (name == QLatin1String(EVC_EMAIL)) {
            splitAddress(takeStr(e_vcard_attribute_get_value(attr)), &m.name, &m.address);
            if (const QString address = paramOf(attr, EVC_X_DEST_EMAIL); !address.isEmpty()) {
                m.address = address;
            }
            if (const QString named = paramOf(attr, EVC_X_DEST_NAME); !named.isEmpty()) {
                m.name = named;
            }
            m.uid = paramOf(attr, EVC_X_DEST_CONTACT_UID);
            m.source = paramOf(attr, EVC_X_DEST_SOURCE_UID);
            // A list inside this one has no address of its own.
            if (!m.address.contains(QLatin1Char('@'))) {
                continue;
            }
        } else if (name == QLatin1String(appleMember) || name == QLatin1String(member)) {
            const QString value = takeStr(e_vcard_attribute_get_value(attr)).trimmed();
            if (value.startsWith(QLatin1String("mailto:"), Qt::CaseInsensitive)) {
                m.address = QUrl::fromPercentEncoding(value.mid(7).toUtf8());
            } else {
                m.uid = withoutUrn(value);
            }
        } else {
            continue;
        }
        out << m;
    }
    return out;
}

void PeopleEngine::editMembers(EContact *contact, const QString &bookUid, const QList<Member> &drop, const QList<Member> &add)
{
    EVCard *card = E_VCARD(contact);
    // One at a time from the start again: taking one off changes the list.
    const auto dropOne = [card, &drop]() {
        for (GList *l = e_vcard_get_attributes(card); l; l = l->next) {
            auto *attr = static_cast<EVCardAttribute *>(l->data);
            const QString name = str(e_vcard_attribute_get_name(attr)).toUpper();
            const bool email = name == QLatin1String(EVC_EMAIL);
            if (!email && name != QLatin1String(appleMember) && name != QLatin1String(member)) {
                continue;
            }
            const QString value = takeStr(e_vcard_attribute_get_value(attr)).trimmed();
            QString who, address;
            splitAddress(value, &who, &address);
            if (const QString given = paramOf(attr, EVC_X_DEST_EMAIL); !given.isEmpty()) {
                address = given;
            }
            for (const Member &m : drop) {
                const bool same = email ? !m.address.isEmpty() && address.compare(m.address, Qt::CaseInsensitive) == 0
                    : m.address.isEmpty() ? withoutUrn(value) == m.uid
                                          : value.startsWith(QLatin1String("mailto:"), Qt::CaseInsensitive)
                            && QUrl::fromPercentEncoding(value.mid(7).toUtf8()).compare(m.address, Qt::CaseInsensitive) == 0;
                if (same) {
                    e_vcard_remove_attribute(card, attr);
                    return true;
                }
            }
        }
        return false;
    };
    while (dropOne()) { }

    const char *names = saysGroup(contact, appleKind) ? appleMember : saysGroup(contact, kind) ? member : nullptr;
    for (const Member &m : add) {
        if (names && m.source == bookUid) {
            EVCardAttribute *attr = e_vcard_attribute_new(nullptr, names);
            e_vcard_append_attribute_with_value(card, attr, QStringLiteral("urn:uuid:%1").arg(m.uid).toUtf8().constData());
            continue;
        }
        EVCardAttribute *attr = e_vcard_attribute_new(nullptr, EVC_EMAIL);
        const auto say = [attr](const char *param, const QString &value) {
            if (!value.isEmpty()) {
                e_vcard_attribute_add_param_with_value(attr, e_vcard_attribute_param_new(param), value.toUtf8().constData());
            }
        };
        say(EVC_X_DEST_CONTACT_UID, m.uid);
        say(EVC_X_DEST_SOURCE_UID, m.source);
        say(EVC_X_DEST_NAME, m.name);
        say(EVC_X_DEST_EMAIL, m.address);
        say(EVC_X_DEST_HTML_MAIL, QStringLiteral("TRUE"));
        e_vcard_append_attribute_with_value(card, attr, (m.name.isEmpty() ? m.address : QStringLiteral("%1 <%2>").arg(m.name, m.address)).toUtf8().constData());
    }
}

const PeopleEngine::ContactList *PeopleEngine::findList(const QString &key) const
{
    for (const ContactList &l : m_lists) {
        if (l.key == key) {
            return &l;
        }
    }
    return nullptr;
}

const PeopleEngine::Person *PeopleEngine::personAt(const QString &address, const QString &bookUid) const
{
    const QList<int> found = m_byAddress.values(address.toLower());
    for (const int i : found) {
        if (m_contacts[i].bookUid == bookUid) {
            return &m_contacts[i];
        }
    }
    return found.isEmpty() ? nullptr : &m_contacts[found.last()];
}

const PeopleEngine::Person *PeopleEngine::personOf(const ContactList &list, const Member &m) const
{
    const Person *p = nullptr;
    if (!m.uid.isEmpty()) {
        const QString book = m.source.isEmpty() ? list.bookUid : m.source;
        p = find(keyOf(book, m.uid));
        if (!p) {
            p = find(keyOf(book, QStringLiteral("urn:uuid:") + m.uid));
        }
    }
    return p || m.address.isEmpty() ? p : personAt(m.address, list.bookUid);
}

// The address in the list, unless the contact it came from has changed theirs.
QString PeopleEngine::addressOf(const ContactList &list, const Member &m) const
{
    const Person *p = personOf(list, m);
    return !p || p->emails.isEmpty() || p->emails.contains(m.address, Qt::CaseInsensitive) ? m.address : p->emails.first();
}

QStringList PeopleEngine::recipients(const QString &kind, const QString &value) const
{
    QStringList out;
    for (const QVariant &row : list(kind, value, {})) {
        const QVariantMap person = row.toMap();
        if (!person.value(QStringLiteral("hasEmail")).toBool()) {
            continue;
        }
        const QString address = person.value(QStringLiteral("detail")).toString();
        // A comma in a name would split it in two at the next read.
        static const QRegularExpression marks(QStringLiteral("[,;\"<>]"));
        const QString name = person.value(QStringLiteral("name")).toString().replace(marks, QStringLiteral(" ")).simplified();
        out << (name.isEmpty() || name == address ? address : QStringLiteral("%1 <%2>").arg(name, address));
    }
    return out;
}

bool PeopleEngine::inList(const QString &key, const QString &address) const
{
    const ContactList *l = findList(key);
    return l && std::any_of(l->members.cbegin(), l->members.cend(), [&](const Member &m) {
        return addressOf(*l, m).compare(address, Qt::CaseInsensitive) == 0;
    });
}

QString PeopleEngine::listBook(const QString &bookUid) const
{
    for (const Book &b : m_books) {
        if (b.uid == bookUid && b.lists) {
            return b.uid;
        }
    }
    return QStringLiteral("system-address-book");
}

void PeopleEngine::saveList(const QVariantMap &data)
{
    const QString key = data.value(QStringLiteral("key")).toString();
    const ContactList *now = findList(key);
    const QString name = data.value(QStringLiteral("name")).toString().simplified();
    if (name.isEmpty() || (!key.isEmpty() && !now)) {
        return;
    }
    const QString local = QStringLiteral("system-address-book");
    const QString asked = data.value(QStringLiteral("bookUid")).toString();
    const QString wantedBook = now ? now->bookUid : asked.isEmpty() ? defaultBook() : asked;
    const QString target = now ? now->bookUid : listBook(wantedBook);

    QList<Member> drop, add;
    QStringList wanted;
    for (const QString &text : data.value(QStringLiteral("members")).toStringList()) {
        Member m;
        splitAddress(text, &m.name, &m.address);
        if (!m.address.contains(QLatin1Char('@')) || wanted.contains(m.address, Qt::CaseInsensitive)) {
            continue;
        }
        wanted << m.address;
        if (now && inList(key, m.address)) {
            continue;
        }
        if (const Person *p = personAt(m.address, target)) {
            m.name = p->name;
            m.uid = p->uid;
            m.source = p->bookUid;
        }
        add << m;
    }
    if (now) {
        for (const Member &m : now->members) {
            const QString address = addressOf(*now, m);
            if (!address.isEmpty() && !wanted.contains(address, Qt::CaseInsensitive)) {
                drop << m;
            }
        }
    }

    EBookClient *c = client(target);
    if (!c) {
        Q_EMIT notice(tr("That address book isn't open yet. Try again in a moment."));
        return;
    }
    // Where a list goes that its account turns down after all.
    EBookClient *spare = target != local && !now ? client(local) : nullptr;
    g_object_ref(c);
    if (spare) {
        g_object_ref(spare);
    }
    const QString uid = now ? now->uid : QString();
    auto savedUid = std::make_shared<QString>(uid);
    auto savedIn = std::make_shared<QString>(target);
    auto error = std::make_shared<QString>();
    run([c, spare, uid, name, drop, add, target, local, savedUid, savedIn, error]() {
        const auto fill = [&](EContact *contact, const QString &bookUid) {
            e_contact_set(contact, E_CONTACT_FULL_NAME, name.toUtf8().constData());
            e_contact_set(contact, E_CONTACT_FILE_AS, name.toUtf8().constData());
            editMembers(contact, bookUid, drop, add);
        };
        const auto create = [&](EBookClient *book, const QString &bookUid, GError **err) {
            EContact *contact = e_contact_new();
            e_contact_set(contact, E_CONTACT_IS_LIST, GINT_TO_POINTER(TRUE));
            fill(contact, bookUid);
            gchar *added = nullptr;
            const bool ok = e_book_client_add_contact_sync(book, contact, E_BOOK_OPERATION_FLAG_NONE, &added, nullptr, err);
            g_object_unref(contact);
            if (!ok) {
                return false;
            }
            *savedUid = takeStr(added);
            *savedIn = bookUid;
            // Some servers take the card and drop what makes it a list.
            EContact *kept = nullptr;
            if (book == spare || !spare || !e_book_client_get_contact_sync(book, savedUid->toUtf8().constData(), &kept, nullptr, nullptr)) {
                return true;
            }
            const bool whole = isList(kept) && membersOf(kept).size() == add.size();
            g_object_unref(kept);
            if (!whole) {
                e_book_client_remove_contact_by_uid_sync(book, savedUid->toUtf8().constData(), E_BOOK_OPERATION_FLAG_NONE, nullptr, nullptr);
            }
            return whole;
        };
        GError *err = nullptr;
        bool ok = false;
        if (uid.isEmpty()) {
            ok = create(c, target, &err);
            if (!ok && spare) {
                g_clear_error(&err);
                ok = create(spare, local, &err);
            }
        } else {
            EContact *contact = nullptr;
            if (e_book_client_get_contact_sync(c, uid.toUtf8().constData(), &contact, nullptr, &err)) {
                fill(contact, target);
                ok = e_book_client_modify_contact_sync(c, contact, E_BOOK_OPERATION_FLAG_NONE, nullptr, &err);
                g_object_unref(contact);
            }
        }
        if (!ok) {
            *error = str(err ? err->message : "");
            savedUid->clear();
        }
        g_clear_error(&err);
        g_object_unref(c);
        if (spare) {
            g_object_unref(spare);
        }
    }, [this, name, wantedBook, savedUid, savedIn, error]() {
        if (savedUid->isEmpty()) {
            Q_EMIT notice(tr("The group wasn't saved. %1").arg(*error));
            return;
        }
        scheduleReload(*savedIn);
        if (*savedIn != wantedBook) {
            QString account;
            for (const Book &b : std::as_const(m_books)) {
                if (b.uid == wantedBook) {
                    account = b.name;
                }
            }
            Q_EMIT notice(tr("%1 can't keep groups, so \"%2\" is saved on this PC.").arg(account, name));
        }
        Q_EMIT listSaved(keyOf(*savedIn, *savedUid));
    });
}

void PeopleEngine::removeList(const QString &key)
{
    if (const ContactList *l = findList(key)) {
        auto &lists = m_listsPerBook[l->bookUid];
        lists.removeIf([&key](const ContactList &other) {
            return other.key == key;
        });
        removeContacts({key});
    }
}

void PeopleEngine::setInList(const QString &key, const QString &member, bool in)
{
    const ContactList *l = findList(key);
    if (!l) {
        return;
    }
    QStringList members = recipients(QStringLiteral("list"), key);
    QString name, address;
    splitAddress(member, &name, &address);
    members.removeIf([&address](const QString &other) {
        QString who, theirs;
        splitAddress(other, &who, &theirs);
        return theirs.compare(address, Qt::CaseInsensitive) == 0;
    });
    if (in) {
        members << member;
    }
    saveList({{QStringLiteral("key"), key}, {QStringLiteral("name"), l->name}, {QStringLiteral("members"), members}});
}

QString PeopleEngine::vcard(const QString &key) const
{
    QString bookUid, uid;
    EBookClient *c = splitKey(key, &bookUid, &uid) ? client(bookUid) : nullptr;
    if (!c) {
        return {};
    }
    EContact *contact = nullptr;
    if (!e_book_client_get_contact_sync(c, uid.toUtf8().constData(), &contact, nullptr, nullptr)) {
        return {};
    }
    const QString out = takeStr(e_vcard_to_string(E_VCARD(contact), EVC_FORMAT_VCARD_30));
    g_object_unref(contact);
    return out;
}

bool PeopleEngine::exportTo(const QStringList &keys, const QUrl &url)
{
    QFile file(url.isLocalFile() ? url.toLocalFile() : url.toString());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        Q_EMIT notice(tr("The file couldn't be written."));
        return false;
    }
    int written = 0;
    for (const QString &key : keys) {
        const QString card = vcard(key);
        if (!card.isEmpty()) {
            file.write(card.toUtf8());
            file.write("\r\n");
            ++written;
        }
    }
    file.close();
    Q_EMIT notice(written == 1 ? tr("1 contact saved to %1").arg(file.fileName()) : tr("%1 contacts saved to %2").arg(written).arg(file.fileName()));
    return written > 0;
}

QUrl PeopleEngine::shareFile(const QString &key) const
{
    const QString card = vcard(key);
    const Person *p = find(key);
    if (card.isEmpty() || !p) {
        return {};
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/share");
    QDir().mkpath(dir);
    QString name = p->name;
    name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral(" "));
    QFile file(dir + QLatin1Char('/') + name.simplified() + QStringLiteral(".vcf"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return {};
    }
    file.write(card.toUtf8());
    return QUrl::fromLocalFile(file.fileName());
}

void PeopleEngine::importFrom(const QUrl &url, const QString &bookUid)
{
    const QString target = bookUid.isEmpty() ? defaultBook() : bookUid;
    EBookClient *c = client(target);
    QFile file(url.isLocalFile() ? url.toLocalFile() : url.toString());
    if (!c || !file.open(QIODevice::ReadOnly)) {
        Q_EMIT notice(tr("The file couldn't be read."));
        return;
    }
    const QList<QByteArray> cards = splitCards(file.readAll());
    if (cards.isEmpty()) {
        Q_EMIT notice(tr("There are no contacts in that file."));
        return;
    }
    g_object_ref(c);
    auto added = std::make_shared<int>(0);
    auto error = std::make_shared<QString>();
    run([c, cards, added, error]() {
        GSList *contacts = nullptr;
        for (const QByteArray &card : cards) {
            if (EContact *contact = e_contact_new_from_vcard(card.constData())) {
                // A new UID each, so importing the same file twice can't
                // overwrite cards already here.
                e_contact_set(contact, E_CONTACT_UID, nullptr);
                contacts = g_slist_append(contacts, contact);
            }
        }
        GError *err = nullptr;
        GSList *uids = nullptr;
        if (e_book_client_add_contacts_sync(c, contacts, E_BOOK_OPERATION_FLAG_NONE, &uids, nullptr, &err)) {
            *added = int(g_slist_length(uids));
        } else {
            *error = str(err ? err->message : "");
        }
        g_slist_free_full(uids, g_free);
        g_clear_error(&err);
        g_slist_free_full(contacts, g_object_unref);
        g_object_unref(c);
    }, [this, target, added, error]() {
        if (!error->isEmpty()) {
            Q_EMIT notice(tr("The contacts weren't imported. %1").arg(*error));
            return;
        }
        scheduleReload(target);
        Q_EMIT notice(*added == 1 ? tr("1 contact imported") : tr("%1 contacts imported").arg(*added));
    });
}

int PeopleEngine::writeVcf(const QString &path, QString *error)
{
    GError *err = nullptr;
    ESourceRegistry *registry = e_source_registry_new_sync(nullptr, &err);
    if (!registry) {
        *error = str(err ? err->message : "");
        g_clear_error(&err);
        return -1;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = tr("Mail couldn't write to %1.").arg(QFileInfo(path).absolutePath());
        g_object_unref(registry);
        return -1;
    }
    const QByteArray sexp = everyone().toUtf8();
    int written = 0;
    GList *sources = e_source_registry_list_enabled(registry, E_SOURCE_EXTENSION_ADDRESS_BOOK);
    for (GList *l = sources; l; l = l->next) {
        EClient *client = e_book_client_connect_sync(E_SOURCE(l->data), 30, nullptr, nullptr);
        if (!client) {
            continue;
        }
        GSList *contacts = nullptr;
        if (e_book_client_get_contacts_sync(E_BOOK_CLIENT(client), sexp.constData(), &contacts, nullptr, nullptr)) {
            for (GSList *c = contacts; c; c = c->next) {
                file.write(takeStr(e_vcard_to_string(E_VCARD(c->data), EVC_FORMAT_VCARD_30)).toUtf8());
                file.write("\r\n");
                ++written;
            }
            g_slist_free_full(contacts, g_object_unref);
        }
        g_object_unref(client);
    }
    g_list_free_full(sources, g_object_unref);
    g_object_unref(registry);
    return written;
}

int PeopleEngine::readVcf(const QString &path, const QString &bookUid, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = tr("The file couldn't be read.");
        return -1;
    }
    const QList<QByteArray> cards = splitCards(file.readAll());
    if (cards.isEmpty()) {
        return 0;
    }
    GError *err = nullptr;
    ESourceRegistry *registry = e_source_registry_new_sync(nullptr, &err);
    ESource *source = registry ? e_source_registry_ref_source(registry, bookUid.toUtf8().constData()) : nullptr;
    EClient *client = source ? e_book_client_connect_sync(source, 30, nullptr, &err) : nullptr;
    g_clear_object(&source);
    g_clear_object(&registry);
    if (!client) {
        *error = err ? str(err->message) : tr("The address book couldn't be opened.");
        g_clear_error(&err);
        return -1;
    }
    GSList *contacts = nullptr;
    for (const QByteArray &card : cards) {
        if (EContact *contact = e_contact_new_from_vcard(card.constData())) {
            // A new UID each, as importFrom gives them.
            e_contact_set(contact, E_CONTACT_UID, nullptr);
            contacts = g_slist_append(contacts, contact);
        }
    }
    int added = -1;
    GSList *uids = nullptr;
    if (e_book_client_add_contacts_sync(E_BOOK_CLIENT(client), contacts, E_BOOK_OPERATION_FLAG_NONE, &uids, nullptr, &err)) {
        added = int(g_slist_length(uids));
    } else {
        *error = str(err ? err->message : "");
    }
    g_slist_free_full(uids, g_free);
    g_clear_error(&err);
    g_slist_free_full(contacts, g_object_unref);
    g_object_unref(client);
    return added;
}

QStringList PeopleEngine::accountAddresses() const
{
    QStringList out;
    if (!m_registry) {
        return out;
    }
    GList *collections = e_source_registry_list_enabled(m_registry, E_SOURCE_EXTENSION_COLLECTION);
    for (GList *l = collections; l; l = l->next) {
        auto *ext = E_SOURCE_COLLECTION(e_source_get_extension(E_SOURCE(l->data), E_SOURCE_EXTENSION_COLLECTION));
        if (e_source_collection_get_contacts_enabled(ext)) {
            out << takeStr(e_source_collection_dup_identity(ext)).toLower();
        }
    }
    g_list_free_full(collections, g_object_unref);
    return out;
}

bool PeopleEngine::canSync() const
{
    return std::any_of(m_books.cbegin(), m_books.cend(), [](const Book &b) {
        return b.remote;
    });
}

void PeopleEngine::refresh()
{
    for (auto it = m_clients.cbegin(); it != m_clients.cend(); ++it) {
        EBookClient *c = it.value();
        if (!c) {
            continue;
        }
        const bool google = std::any_of(m_books.cbegin(), m_books.cend(), [&](const Book &b) {
            return b.uid == it.key() && b.google;
        });
        if (google) {
            syncGoogle(c, it.key());
        } else {
            startRefresh(E_CLIENT(c));
        }
    }
}

QString PeopleEngine::photoFile(EContact *contact)
{
    auto *photo = static_cast<EContactPhoto *>(e_contact_get(contact, E_CONTACT_PHOTO));
    if (!photo) {
        return {};
    }
    QString out;
    if (photo->type == E_CONTACT_PHOTO_TYPE_INLINED && photo->data.inlined.data) {
        const QByteArray data(reinterpret_cast<const char *>(photo->data.inlined.data), qsizetype(photo->data.inlined.length));
        // Named by what is in it, so a changed photo is a new file and
        // nothing shows a stale copy.
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/contact-photos");
        QDir().mkpath(dir);
        const QString path = dir + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex()) + QStringLiteral(".png");
        // Round, as every badge in Mail is.
        if (QFile::exists(path) || SenderImages::photoBadge(QImage::fromData(data)).save(path, "PNG")) {
            out = QUrl::fromLocalFile(path).toString();
        }
    } else if (photo->type == E_CONTACT_PHOTO_TYPE_URI && photo->data.uri) {
        const QUrl url(QString::fromUtf8(photo->data.uri));
        if (url.isLocalFile()) {
            out = url.toString();
        }
    }
    e_contact_photo_free(photo);
    return out;
}

QVariantList PeopleEngine::duplicatesOf(const QString &key) const
{
    const Person *me = find(key);
    if (!me) {
        return {};
    }
    const QString name = me->name.simplified().toLower();
    QVariantList out;
    for (const QList<Person> &book : m_perBook) {
        for (const Person &p : book) {
            if (p.key == key) {
                continue;
            }
            bool same = !name.isEmpty() && p.name.simplified().toLower() == name;
            for (const QString &e : p.emails) {
                same = same || me->emails.contains(e, Qt::CaseInsensitive);
            }
            if (!same) {
                continue;
            }
            out << QVariantMap{
                {QStringLiteral("key"), p.key},
                {QStringLiteral("name"), p.name},
                {QStringLiteral("initials"), initialsOf(p.name)},
                {QStringLiteral("colour"), colourOf(p.emails.value(0, p.name))},
                {QStringLiteral("detail"), !p.emails.isEmpty() ? p.emails.first() : p.phones.value(0)},
            };
        }
    }
    return out;
}

void PeopleEngine::linkContacts(const QString &keep, const QStringList &others)
{
    QString bookUid, uid;
    if (!splitKey(keep, &bookUid, &uid) || others.isEmpty()) {
        return;
    }
    EBookClient *target = client(bookUid);
    if (!target) {
        return;
    }
    struct Other {
        EBookClient *client;
        QString uid;
    };
    QList<Other> rest;
    QSet<QString> books{bookUid};
    for (const QString &k : others) {
        QString b, u;
        if (splitKey(k, &b, &u) && client(b) && k != keep) {
            books.insert(b);
            g_object_ref(client(b));
            rest << Other{client(b), u};
        }
    }
    g_object_ref(target);
    auto error = std::make_shared<QString>();
    run([target, uid, rest, error]() {
        EContact *contact = nullptr;
        GError *err = nullptr;
        if (!e_book_client_get_contact_sync(target, uid.toUtf8().constData(), &contact, nullptr, &err)) {
            *error = str(err ? err->message : "");
            g_clear_error(&err);
            g_object_unref(target);
            for (const Other &o : rest) {
                g_object_unref(o.client);
            }
            return;
        }
        // Everything from each one goes into the one kept: addresses and
        // numbers it hasn't got, its groups, and anything it leaves empty.
        QVariantList emails, phones;
        for (const auto &e : typedValues(contact, E_CONTACT_EMAIL)) {
            emails << QVariantMap{{QStringLiteral("type"), e.first}, {QStringLiteral("value"), e.second}};
        }
        for (const auto &t : typedValues(contact, E_CONTACT_TEL)) {
            phones << QVariantMap{{QStringLiteral("type"), t.first}, {QStringLiteral("value"), t.second}};
        }
        const auto has = [](const QVariantList &list, const QString &value) {
            for (const QVariant &v : list) {
                if (v.toMap().value(QStringLiteral("value")).toString().compare(value, Qt::CaseInsensitive) == 0) {
                    return true;
                }
            }
            return false;
        };
        QStringList categories = categoriesOf(contact);
        QStringList notes;
        const QString ownNotes = str(static_cast<const gchar *>(e_contact_get_const(contact, E_CONTACT_NOTE)));
        if (!ownNotes.trimmed().isEmpty()) {
            notes << ownNotes.trimmed();
        }
        QList<Other> merged;
        for (const Other &o : rest) {
            EContact *other = nullptr;
            if (!e_book_client_get_contact_sync(o.client, o.uid.toUtf8().constData(), &other, nullptr, nullptr)) {
                continue;
            }
            for (const auto &e : typedValues(other, E_CONTACT_EMAIL)) {
                if (!has(emails, e.second)) {
                    emails << QVariantMap{{QStringLiteral("type"), e.first}, {QStringLiteral("value"), e.second}};
                }
            }
            for (const auto &t : typedValues(other, E_CONTACT_TEL)) {
                if (!has(phones, t.second)) {
                    phones << QVariantMap{{QStringLiteral("type"), t.first}, {QStringLiteral("value"), t.second}};
                }
            }
            for (const QString &c : categoriesOf(other)) {
                if (!categories.contains(c, Qt::CaseInsensitive)) {
                    categories << c;
                }
            }
            for (EContactField field : {E_CONTACT_ORG, E_CONTACT_BIRTH_DATE, E_CONTACT_PHOTO}) {
                gpointer mine = e_contact_get(contact, field);
                if (!mine) {
                    if (gpointer theirs = e_contact_get(other, field)) {
                        e_contact_set(contact, field, theirs);
                        if (field == E_CONTACT_BIRTH_DATE) {
                            e_contact_date_free(static_cast<EContactDate *>(theirs));
                        } else if (field == E_CONTACT_PHOTO) {
                            e_contact_photo_free(static_cast<EContactPhoto *>(theirs));
                        } else {
                            g_free(theirs);
                        }
                    }
                } else if (field == E_CONTACT_BIRTH_DATE) {
                    e_contact_date_free(static_cast<EContactDate *>(mine));
                } else if (field == E_CONTACT_PHOTO) {
                    e_contact_photo_free(static_cast<EContactPhoto *>(mine));
                } else {
                    g_free(mine);
                }
            }
            const QString theirNotes = str(static_cast<const gchar *>(e_contact_get_const(other, E_CONTACT_NOTE)));
            if (!theirNotes.trimmed().isEmpty() && !notes.contains(theirNotes.trimmed())) {
                notes << theirNotes.trimmed();
            }
            g_object_unref(other);
            merged << o;
        }
        setTypedValues(contact, E_CONTACT_EMAIL, EVC_EMAIL, emails);
        setTypedValues(contact, E_CONTACT_TEL, EVC_TEL, phones);
        setCategories(contact, categories);
        const QString joined = notes.join(QStringLiteral("\n\n"));
        e_contact_set(contact, E_CONTACT_NOTE, joined.isEmpty() ? nullptr : joined.toUtf8().constData());
        if (e_book_client_modify_contact_sync(target, contact, E_BOOK_OPERATION_FLAG_NONE, nullptr, &err)) {
            for (const Other &o : merged) {
                e_book_client_remove_contact_by_uid_sync(o.client, o.uid.toUtf8().constData(), E_BOOK_OPERATION_FLAG_NONE, nullptr, nullptr);
            }
        } else {
            *error = str(err ? err->message : "");
        }
        g_clear_error(&err);
        g_object_unref(contact);
        g_object_unref(target);
        for (const Other &o : rest) {
            g_object_unref(o.client);
        }
    }, [this, keep, books, error]() {
        if (!error->isEmpty()) {
            Q_EMIT notice(tr("The contacts weren't linked. %1").arg(*error));
            return;
        }
        for (const QString &b : books) {
            scheduleReload(b);
        }
        Q_EMIT saved(keep);
        Q_EMIT notice(tr("Linked"));
    });
}

QString PeopleEngine::photoPreview(const QString &url) const
{
    QImage image(QUrl(url).toLocalFile());
    if (image.isNull()) {
        return {};
    }
    const int side = std::min(image.width(), image.height());
    image = image.copy((image.width() - side) / 2, (image.height() - side) / 2, side, side);
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/contact-photos");
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/preview-") + QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex().left(16)) + QStringLiteral(".png");
    return SenderImages::photoBadge(image).save(path, "PNG") ? QUrl::fromLocalFile(path).toString() : QString();
}
