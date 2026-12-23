#include "crypt.h"

#include <QCoreApplication>
#include <QFile>
#include <QRegularExpression>
#include <QSettings>
#include <QStringDecoder>
#include <QThreadPool>
#include <QUuid>

#include <algorithm>
#include <csignal>
#include <cstring>

#include <gpgme.h>

namespace Crypt
{
namespace
{
// More than any mail server takes, so a message that unpacks into gigabytes
// is given up on.
constexpr qsizetype outputLimit = 256 * 1024 * 1024;

QString str(const char *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

bool ready()
{
    static const bool ok = [] {
        // A gpg that ends early must not take Mail with it.
        struct sigaction now {};
        if (sigaction(SIGPIPE, nullptr, &now) == 0 && now.sa_handler == SIG_DFL) {
            signal(SIGPIPE, SIG_IGN);
        }
        gpgme_check_version(nullptr);
        gpgme_set_locale(nullptr, LC_CTYPE, setlocale(LC_CTYPE, nullptr));
        gpgme_set_locale(nullptr, LC_MESSAGES, setlocale(LC_MESSAGES, nullptr));
        return gpgme_engine_check_version(GPGME_PROTOCOL_OpenPGP) == GPG_ERR_NO_ERROR;
    }();
    return ok;
}

struct Running {
    QMutex lock;
    QSet<Stop *> stops;
    QDateTime refused;
};
Running &running()
{
    static Running r;
    return r;
}

// GPGME writes here, kept in memory and never in a file.
class Sink
{
public:
    Sink()
    {
        m_callbacks.write = [](void *self, const void *data, size_t size) -> ssize_t {
            QByteArray &out = static_cast<Sink *>(self)->bytes;
            if (out.size() + qsizetype(size) > outputLimit) {
                errno = EFBIG;
                return -1;
            }
            out.append(static_cast<const char *>(data), qsizetype(size));
            return ssize_t(size);
        };
        gpgme_data_new_from_cbs(&data, &m_callbacks, this);
    }
    ~Sink()
    {
        gpgme_data_release(data);
    }
    Q_DISABLE_COPY_MOVE(Sink)
    gpgme_data_t data = nullptr;
    QByteArray bytes;

private:
    gpgme_data_cbs m_callbacks{};
};

class Source
{
public:
    explicit Source(const QByteArray &bytes)
        : m_bytes(bytes)
    {
        gpgme_data_new_from_mem(&data, m_bytes.constData(), size_t(m_bytes.size()), 0);
    }
    ~Source()
    {
        gpgme_data_release(data);
    }
    Q_DISABLE_COPY_MOVE(Source)
    gpgme_data_t data = nullptr;

private:
    QByteArray m_bytes;
};
}

class Context
{
public:
    explicit Context(Stop *stop = nullptr)
        : m_stop(stop)
    {
        gpgme_new(&ctx);
        gpgme_set_protocol(ctx, GPGME_PROTOCOL_OpenPGP);
        gpgme_set_armor(ctx, 1);
        // Never asks a key server or a sender's website for a key: that
        // would tell them who reads what.
        gpgme_set_offline(ctx, 1);
        gpgme_set_ctx_flag(ctx, "auto-key-retrieve", "0");
        gpgme_set_ctx_flag(ctx, "auto-key-locate", "local");
        gpgme_set_ctx_flag(ctx, "full-status", "1");
        gpgme_set_status_cb(ctx, &Context::status, this);
        if (m_stop) {
            {
                QMutexLocker lock(&m_stop->m_lock);
                m_stop->m_context = ctx;
            }
            QMutexLocker all(&running().lock);
            running().stops.insert(m_stop);
        }
    }
    ~Context()
    {
        if (m_stop) {
            {
                QMutexLocker all(&running().lock);
                running().stops.remove(m_stop);
            }
            QMutexLocker lock(&m_stop->m_lock);
            m_stop->m_context = nullptr;
            m_stop->m_prompt = 0;
        }
        gpgme_release(ctx);
    }
    Q_DISABLE_COPY_MOVE(Context)

    gpgme_ctx_t ctx = nullptr;
    bool decrypted = false;
    bool refused = false;
    // gpg had the key and started, so what failed was the message.
    bool began = false;
    // Why the key couldn't be used, when that is what went wrong.
    gpgme_error_t keyError = 0;

private:
    static gpgme_error_t status(void *self, const char *keyword, const char *args)
    {
        auto *c = static_cast<Context *>(self);
        const QByteArray word(keyword);
        const QList<QByteArray> values = QByteArray(args).simplified().split(' ');
        if (word == "DECRYPTION_OKAY") {
            c->decrypted = true;
        } else if (word == "DECRYPTION_KEY") {
            c->began = true;
        } else if (word == "PINENTRY_LAUNCHED") {
            // A message to a hidden reader has gpg try every key in turn.
            // Turning one prompt down is an answer for them all.
            if (c->refused) {
                return gpgme_error(GPG_ERR_CANCELED);
            }
            if (c->m_stop) {
                {
                    QMutexLocker lock(&c->m_stop->m_lock);
                    c->m_stop->m_prompt = values.value(0).split(':').value(0).toInt();
                }
                // Stopped while the prompt was on its way up.
                if (c->m_stop->stopped()) {
                    c->m_stop->stop();
                }
            }
        } else if (word == "ERROR" && values.value(0).startsWith("pkdecrypt")) {
            const gpg_err_code_t code = gpgme_err_code(values.value(1).toUInt());
            c->keyError = gpgme_error(code);
            c->refused = c->refused || code == GPG_ERR_CANCELED || code == GPG_ERR_FULLY_CANCELED;
        }
        return 0;
    }

    Stop *m_stop;
};

void Stop::stop()
{
    QMutexLocker lock(&m_lock);
    m_stopped = true;
    if (m_context) {
        gpgme_cancel_async(static_cast<gpgme_ctx_t>(m_context));
    }
    // gpg only notices once its prompt is answered, and a prompt for a
    // message no longer open would confuse anyone.
    if (m_prompt > 1) {
        QFile name(QStringLiteral("/proc/%1/comm").arg(m_prompt));
        if (name.open(QIODevice::ReadOnly) && name.readAll().startsWith("pinentry")) {
            ::kill(m_prompt, SIGTERM);
        }
        m_prompt = 0;
    }
}

bool Stop::stopped() const
{
    QMutexLocker lock(&m_lock);
    return m_stopped;
}

QThreadPool *pool()
{
    static QThreadPool *pool = [] {
        // Often first asked for off the GUI thread, so it has no parent.
        auto *p = new QThreadPool;
        p->moveToThread(QCoreApplication::instance()->thread());
        p->setMaxThreadCount(1);
        p->setObjectName(QStringLiteral("encryption"));
        // Closing Mail doesn't wait for a passphrase.
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, p, [p] {
            p->clear();
            QMutexLocker lock(&running().lock);
            for (Stop *s : std::as_const(running().stops)) {
                s->stop();
            }
        });
        return p;
    }();
    return pool;
}

bool Key::vouchedFor(const QString &email) const
{
    const QString a = email.trimmed().toLower();
    return addresses.contains(a) && (valid.contains(a) || checked(fingerprint, a));
}

namespace
{
Key keyFrom(gpgme_key_t k)
{
    Key key;
    key.fingerprint = str(k->fpr ? k->fpr : k->subkeys ? k->subkeys->fpr : nullptr);
    key.secret = k->secret;
    key.canSign = k->can_sign;
    key.canEncrypt = k->can_encrypt;
    key.ended = k->revoked ? QStringLiteral("revoked") : k->expired ? QStringLiteral("expired") : k->disabled || k->invalid ? QStringLiteral("disabled") : QString();
    if (k->subkeys) {
        key.created = QDateTime::fromSecsSinceEpoch(k->subkeys->timestamp);
        if (k->subkeys->expires > 0) {
            key.expires = QDateTime::fromSecsSinceEpoch(qint64(quint32(k->subkeys->expires)));
        }
    }
    for (gpgme_user_id_t uid = k->uids; uid; uid = uid->next) {
        const QString address = str(uid->address ? uid->address : uid->email).trimmed().toLower();
        if (uid->revoked || uid->invalid || !address.contains(QLatin1Char('@'))) {
            continue;
        }
        if (key.address.isEmpty()) {
            key.address = address;
            // One line, whatever the key's maker put in it.
            key.name = str(uid->name).simplified().left(100);
        }
        if (!key.addresses.contains(address)) {
            key.addresses.append(address);
        }
        if (uid->validity == GPGME_VALIDITY_FULL || uid->validity == GPGME_VALIDITY_ULTIMATE) {
            key.valid.insert(address);
        }
    }
    return key;
}

QString failureOf(gpgme_error_t err)
{
    switch (gpgme_err_code(err)) {
    case GPG_ERR_CANCELED:
    case GPG_ERR_FULLY_CANCELED:
        return QStringLiteral("stopped");
    case GPG_ERR_BAD_PASSPHRASE:
    case GPG_ERR_NO_PASSPHRASE:
        return QStringLiteral("passphrase");
    case GPG_ERR_NO_PIN_ENTRY:
    case GPG_ERR_PIN_ENTRY:
        return QStringLiteral("noPrompt");
    default:
        return {};
    }
}

int rank(const QString &state)
{
    static const QStringList order = {QString(), QStringLiteral("unreadable"), QStringLiteral("unknownKey"), QStringLiteral("revoked"),
                                      QStringLiteral("expired"), QStringLiteral("otherAddress"), QStringLiteral("unchecked"), QStringLiteral("verified"),
                                      QStringLiteral("changed")};
    return int(order.indexOf(state));
}

// The best of a message's signatures, unless one of them is broken.
void judge(gpgme_verify_result_t result, const QString &from, Reading &out)
{
    for (gpgme_signature_t sig = result ? result->signatures : nullptr; sig; sig = sig->next) {
        QString state;
        Key key;
        const gpg_err_code_t code = gpgme_err_code(sig->status);
        if (code != GPG_ERR_BAD_SIGNATURE && code != GPG_ERR_NO_PUBKEY && sig->fpr) {
            Context lookup;
            gpgme_key_t k = nullptr;
            if (!gpgme_get_key(lookup.ctx, sig->fpr, &k, 0) && k) {
                key = keyFrom(k);
                gpgme_key_unref(k);
            }
        }
        const QString sender = from.trimmed().toLower();
        switch (code) {
        case GPG_ERR_NO_ERROR:
            state = key.fingerprint.isEmpty() ? QStringLiteral("unknownKey")
                : !key.addresses.contains(sender) ? QStringLiteral("otherAddress")
                : key.vouchedFor(sender) ? QStringLiteral("verified") : QStringLiteral("unchecked");
            break;
        case GPG_ERR_SIG_EXPIRED:
        case GPG_ERR_KEY_EXPIRED:
            state = QStringLiteral("expired");
            break;
        case GPG_ERR_CERT_REVOKED:
            state = QStringLiteral("revoked");
            break;
        case GPG_ERR_NO_PUBKEY:
            state = QStringLiteral("unknownKey");
            break;
        case GPG_ERR_BAD_SIGNATURE:
            state = QStringLiteral("changed");
            break;
        default:
            state = QStringLiteral("unreadable");
        }
        if (rank(state) <= rank(out.signature)) {
            continue;
        }
        out.signature = state;
        out.signer = key.name;
        out.signerAddress = key.addresses.contains(sender) ? sender : key.address;
        out.fingerprint = key.fingerprint;
    }
}

QByteArray decoded(CamelDataWrapper *wrapper)
{
    GByteArray *bytes = g_byte_array_new();
    CamelStream *stream = camel_stream_mem_new_with_byte_array(bytes);
    camel_data_wrapper_decode_to_stream_sync(wrapper, stream, nullptr, nullptr);
    const QByteArray out(reinterpret_cast<const char *>(bytes->data), int(bytes->len));
    g_object_unref(stream);
    return out;
}

QByteArray written(CamelDataWrapper *wrapper)
{
    GByteArray *bytes = g_byte_array_new();
    CamelStream *stream = camel_stream_mem_new_with_byte_array(bytes);
    camel_data_wrapper_write_to_stream_sync(wrapper, stream, nullptr, nullptr);
    const QByteArray out(reinterpret_cast<const char *>(bytes->data), int(bytes->len));
    g_object_unref(stream);
    return out;
}

std::shared_ptr<CamelMimePart> partFrom(const QByteArray &bytes)
{
    CamelMimePart *part = camel_mime_part_new();
    CamelStream *stream = camel_stream_mem_new_with_buffer(bytes.constData(), gsize(bytes.size()));
    const bool ok = camel_data_wrapper_construct_from_stream_sync(CAMEL_DATA_WRAPPER(part), stream, nullptr, nullptr);
    g_object_unref(stream);
    if (!ok || !camel_medium_get_content(CAMEL_MEDIUM(part))) {
        g_object_unref(part);
        return {};
    }
    return std::shared_ptr<CamelMimePart>(part, [](CamelMimePart *p) {
        g_object_unref(p);
    });
}

QString textFrom(const QByteArray &bytes, const char *charset)
{
    QStringDecoder decoder(charset && *charset ? charset : "UTF-8");
    if (!decoder.isValid()) {
        decoder = QStringDecoder(QStringDecoder::Utf8);
    }
    const QString text = decoder(bytes);
    return decoder.hasError() && (!charset || !*charset) ? QString::fromLatin1(bytes) : text;
}

struct Found {
    enum Kind { Nothing, Encrypted, Signed, InlineEncrypted, InlineSigned, Smime } kind = Nothing;
    CamelMimePart *part = nullptr;
    bool partial = false;
    // Inline PGP: the armour, and what its text is written in.
    QByteArray armour;
    QByteArray charset;
};

QString param(CamelContentType *type, const char *name)
{
    return str(camel_content_type_param(type, name)).toLower();
}

Found findInline(CamelMimePart *part)
{
    Found found;
    const char *disposition = camel_mime_part_get_disposition(part);
    CamelDataWrapper *content = camel_medium_get_content(CAMEL_MEDIUM(part));
    if (!content || (disposition && g_ascii_strcasecmp(disposition, "attachment") == 0)) {
        return found;
    }
    const QByteArray text = decoded(content);
    if (!text.contains("-----BEGIN PGP ")) {
        return found;
    }
    static const QRegularExpression whole(
        QStringLiteral(R"(^-----BEGIN PGP MESSAGE-----[ \t]*\r?$.*?^-----END PGP MESSAGE-----[ \t]*\r?$|^-----BEGIN PGP SIGNED MESSAGE-----[ \t]*\r?$.*?^-----END PGP SIGNATURE-----[ \t]*\r?$)"),
        QRegularExpression::MultilineOption | QRegularExpression::DotMatchesEverythingOption);
    // Latin-1 keeps every byte as it is, for the signature's sake.
    const auto m = whole.match(QString::fromLatin1(text));
    if (!m.hasMatch()) {
        return found;
    }
    found.part = part;
    found.armour = m.captured().toLatin1() + '\n';
    found.kind = found.armour.startsWith("-----BEGIN PGP MESSAGE") ? Found::InlineEncrypted : Found::InlineSigned;
    found.partial = !text.left(m.capturedStart()).trimmed().isEmpty() || !text.mid(m.capturedEnd()).trimmed().isEmpty();
    found.charset = camel_content_type_param(camel_mime_part_get_content_type(part), "charset");
    return found;
}

// The protected part of a message. Only where mail programs and mailing
// lists put one: a part tucked away inside a layout is never decrypted, as
// it is how a message gets its words sent to someone else.
Found find(CamelMimePart *part, int depth = 0)
{
    Found found;
    CamelContentType *type = camel_mime_part_get_content_type(part);
    CamelDataWrapper *content = camel_medium_get_content(CAMEL_MEDIUM(part));
    if (!type || !content) {
        return found;
    }
    if (camel_content_type_is(type, "application", "pkcs7-mime") || camel_content_type_is(type, "application", "x-pkcs7-mime")) {
        if (param(type, "smime-type") != QLatin1String("certs-only")) {
            found.kind = Found::Smime;
            found.part = part;
        }
        return found;
    }
    if (camel_content_type_is(type, "text", "plain")) {
        return findInline(part);
    }
    if (!CAMEL_IS_MULTIPART(content)) {
        return found;
    }
    CamelMultipart *multi = CAMEL_MULTIPART(content);
    const int count = int(camel_multipart_get_number(multi));
    if (camel_content_type_is(type, "multipart", "encrypted")) {
        if (count >= 2) {
            found.kind = Found::Encrypted;
            found.part = camel_multipart_get_part(multi, 1);
            found.partial = count > 2;
        }
        return found;
    }
    if (camel_content_type_is(type, "multipart", "signed")) {
        if (CAMEL_IS_MULTIPART_SIGNED(content) && param(type, "protocol") == QLatin1String("application/pgp-signature")) {
            found.kind = Found::Signed;
            found.part = part;
        }
        return found;
    }
    if (camel_content_type_is(type, "multipart", "alternative")) {
        for (int i = 0; i < count; ++i) {
            CamelMimePart *child = camel_multipart_get_part(multi, guint(i));
            if (camel_content_type_is(camel_mime_part_get_content_type(child), "text", "plain")) {
                return findInline(child);
            }
        }
        return found;
    }
    if (!camel_content_type_is(type, "multipart", "mixed") || depth > 3) {
        return found;
    }
    // Exchange servers turn multipart/encrypted into multipart/mixed, with
    // an empty text before the two parts.
    for (int i = 0; i + 1 < count; ++i) {
        CamelMimePart *child = camel_multipart_get_part(multi, guint(i));
        if (!camel_content_type_is(camel_mime_part_get_content_type(child), "application", "pgp-encrypted")) {
            continue;
        }
        found.kind = Found::Encrypted;
        found.part = camel_multipart_get_part(multi, guint(i + 1));
        for (int other = 0; other < count; ++other) {
            if (other != i && other != i + 1) {
                CamelDataWrapper *rest = camel_medium_get_content(CAMEL_MEDIUM(camel_multipart_get_part(multi, guint(other))));
                found.partial = found.partial || (rest && !decoded(rest).trimmed().isEmpty());
            }
        }
        return found;
    }
    for (int i = 0; i < count; ++i) {
        const Found inside = find(camel_multipart_get_part(multi, guint(i)), depth + 1);
        const bool secret = inside.kind == Found::Encrypted || inside.kind == Found::InlineEncrypted || inside.kind == Found::Smime;
        if (inside.kind != Found::Nothing && (found.kind == Found::Nothing || secret)) {
            found = inside;
            found.partial = found.partial || count > 1;
            if (secret) {
                break;
            }
        }
    }
    return found;
}

QStringList addressesIn(CamelInternetAddress *list)
{
    QStringList out;
    const int count = list ? camel_address_length(CAMEL_ADDRESS(list)) : 0;
    for (int i = 0; i < count; ++i) {
        const gchar *address = nullptr;
        if (camel_internet_address_get(list, i, nullptr, &address)) {
            out.append(str(address).trimmed().toLower());
        }
    }
    return out;
}

QStringList addressesIn(CamelMimePart *part, const char *header)
{
    CamelInternetAddress *list = camel_internet_address_new();
    if (const gchar *raw = camel_medium_get_header(CAMEL_MEDIUM(part), header)) {
        camel_address_decode(CAMEL_ADDRESS(list), raw);
    }
    const QStringList out = addressesIn(list);
    g_object_unref(list);
    return out;
}

// A signed message can be sent on whole to someone else, or again later, and
// its signature still holds. The headers inside tell, for programs that
// write them. Names, order, To against Cc and time zones don't matter.
void compareHeaders(CamelMimeMessage *message, CamelMimePart *part, Reading &out)
{
    CamelContentType *type = camel_mime_part_get_content_type(part);
    if (param(type, "protected-headers").isEmpty() && param(type, "hp").isEmpty()) {
        return;
    }
    const QStringList from = addressesIn(part, "From");
    if (!from.isEmpty() && from != addressesIn(camel_mime_message_get_from(message))) {
        out.signedFrom = from.join(QStringLiteral(", "));
    }
    const QStringList inside = addressesIn(part, "To") + addressesIn(part, "Cc");
    const QStringList outside = addressesIn(camel_mime_message_get_recipients(message, CAMEL_RECIPIENT_TYPE_TO))
        + addressesIn(camel_mime_message_get_recipients(message, CAMEL_RECIPIENT_TYPE_CC));
    // Mailing lists leave out people who get the message twice. A list that
    // puts someone in isn't told from a message sent on by anyone else, as
    // the headers that say it is a list aren't signed.
    const bool list = camel_medium_get_header(CAMEL_MEDIUM(message), "List-Id") || camel_medium_get_header(CAMEL_MEDIUM(message), "List-Post");
    const auto allIn = [](const QStringList &some, const QStringList &all) {
        return std::all_of(some.cbegin(), some.cend(), [&all](const QString &a) {
            return all.contains(a);
        });
    };
    if (!inside.isEmpty() && (!allIn(outside, inside) || (!list && !allIn(inside, outside)))) {
        out.signedTo = inside.join(QStringLiteral(", "));
    }
    if (const gchar *raw = camel_medium_get_header(CAMEL_MEDIUM(part), "Date")) {
        const time_t then = camel_header_decode_date(raw, nullptr);
        const time_t shown = camel_mime_message_get_date(message, nullptr);
        if (then > 0 && std::abs(qint64(then) - qint64(shown)) > 600) {
            out.signedDate = QDateTime::fromSecsSinceEpoch(then);
        }
    }
    if (out.signature == QLatin1String("verified") && (!out.signedFrom.isEmpty() || !out.signedTo.isEmpty() || out.signedDate.isValid())) {
        out.signature = QStringLiteral("otherHeaders");
    }
}

void readHeaders(CamelMimePart *part, Reading &out)
{
    CamelContentType *type = camel_mime_part_get_content_type(part);
    if (const gchar *draft = camel_medium_get_header(CAMEL_MEDIUM(part), "X-Wildos-Draft")) {
        out.draft = str(draft).trimmed();
    }
    // "v1" is what Thunderbird, K-9 and others write; hp is RFC 9788.
    if (param(type, "protected-headers").isEmpty() && param(type, "hp").isEmpty()) {
        return;
    }
    if (const gchar *subject = camel_medium_get_header(CAMEL_MEDIUM(part), "Subject")) {
        gchar *plain = camel_header_decode_string(subject, "UTF-8");
        out.subject = str(plain).simplified();
        g_free(plain);
    }
}

// A multipart/signed part: what its signature covers goes in content.
void openSigned(CamelMimePart *part, const QString &from, Stop *stop, Reading &out)
{
    CamelMultipart *multi = CAMEL_MULTIPART(camel_medium_get_content(CAMEL_MEDIUM(part)));
    QByteArray covered;
    if (CamelStream *stream = camel_multipart_signed_get_content_stream(CAMEL_MULTIPART_SIGNED(multi), nullptr)) {
        GByteArray *bytes = g_byte_array_new();
        CamelStream *into = camel_stream_mem_new_with_byte_array(bytes);
        camel_stream_write_to_stream(stream, into, nullptr, nullptr);
        covered = QByteArray(reinterpret_cast<const char *>(bytes->data), int(bytes->len));
        g_object_unref(into);
        g_object_unref(stream);
    }
    CamelMimePart *signature = camel_multipart_get_part(multi, CAMEL_MULTIPART_SIGNED_SIGNATURE);
    out.content = partFrom(covered);
    Reading judged;
    if (signature && out.content && camel_medium_get_content(CAMEL_MEDIUM(signature))) {
        Context context(stop);
        Source sig(decoded(camel_medium_get_content(CAMEL_MEDIUM(signature))));
        Source text(covered);
        gpgme_op_verify(context.ctx, sig.data, text.data, nullptr);
        judge(gpgme_op_verify_result(context.ctx), from, judged);
    }
    out.signature = judged.signature.isEmpty() ? QStringLiteral("unreadable") : judged.signature;
    out.signer = judged.signer;
    out.signerAddress = judged.signerAddress;
    out.fingerprint = judged.fingerprint;
    if (out.content) {
        readHeaders(out.content.get(), out);
    }
}

// Decrypts into out, or says why not and leaves nothing.
QByteArray open(const QByteArray &cipher, const QString &from, Stop *stop, Reading &out)
{
    Context context(stop);
    Source in(cipher);
    Sink plain;
    const gpgme_error_t err = gpgme_op_decrypt_verify(context.ctx, in.data, plain.data);
    gpgme_decrypt_result_t result = gpgme_op_decrypt_result(context.ctx);
    // Anything but a clean decryption, checked to be what was encrypted
    // (the MDC or its successors), counts as a message someone tampered
    // with: showing even the start of one can give its words away.
    if (err || !context.decrypted || !result || result->legacy_cipher_nomdc) {
        out.failure = (stop && stop->stopped()) || context.refused ? QStringLiteral("stopped") : context.began ? QString() : failureOf(context.keyError ? context.keyError : err);
        if (out.failure.isEmpty()) {
            const gpg_err_code_t code = gpgme_err_code(err);
            out.failure = context.began ? QStringLiteral("changed") : code == GPG_ERR_NO_SECKEY ? QStringLiteral("noKey") : code == GPG_ERR_NO_DATA ? QStringLiteral("damaged") : QStringLiteral("changed");
        }
        if (out.failure == QLatin1String("stopped") && !(stop && stop->stopped())) {
            QMutexLocker lock(&running().lock);
            running().refused = QDateTime::currentDateTimeUtc();
        }
        return {};
    }
    judge(gpgme_op_verify_result(context.ctx), from, out);
    return plain.bytes;
}
}

bool concerns(CamelMimeMessage *message)
{
    return find(CAMEL_MIME_PART(message)).kind != Found::Nothing;
}

bool encrypted(CamelMimeMessage *message)
{
    const Found::Kind kind = find(CAMEL_MIME_PART(message)).kind;
    return kind == Found::Encrypted || kind == Found::InlineEncrypted || kind == Found::Smime;
}

Reading read(CamelMimeMessage *message, const QString &from, const std::shared_ptr<Stop> &stop, const QDateTime &asked)
{
    Reading out;
    const Found found = find(CAMEL_MIME_PART(message));
    out.partial = found.partial;
    out.encrypted = found.kind == Found::Encrypted || found.kind == Found::InlineEncrypted || found.kind == Found::Smime;
    if (found.kind == Found::Smime) {
        out.failure = QStringLiteral("smime");
        return out;
    }
    if (found.kind == Found::Nothing) {
        return out;
    }
    if (!ready()) {
        out.failure = out.encrypted ? QStringLiteral("unavailable") : QString();
        out.signature = out.encrypted ? QString() : QStringLiteral("unreadable");
        return out;
    }
    if (out.encrypted) {
        QMutexLocker lock(&running().lock);
        if (stop->stopped() || (running().refused.isValid() && asked.toUTC() <= running().refused)) {
            out.failure = QStringLiteral("stopped");
            return out;
        }
    }
    switch (found.kind) {
    case Found::Encrypted: {
        const QByteArray plain = open(decoded(camel_medium_get_content(CAMEL_MEDIUM(found.part))), from, stop.get(), out);
        if (!out.failure.isEmpty()) {
            return out;
        }
        out.content = partFrom(plain);
        if (!out.content) {
            out.failure = QStringLiteral("damaged");
            return out;
        }
        readHeaders(out.content.get(), out);
        if (!out.signature.isEmpty()) {
            compareHeaders(message, out.content.get(), out);
        }
        // Signed first and then encrypted: the signature is inside.
        const std::shared_ptr<CamelMimePart> whole = out.content;
        const Found inside = find(whole.get());
        if (inside.kind == Found::Signed && !inside.partial && out.signature.isEmpty()) {
            openSigned(inside.part, from, stop.get(), out);
            if (out.content) {
                compareHeaders(message, out.content.get(), out);
            }
        }
        return out;
    }
    case Found::Signed: {
        openSigned(found.part, from, stop.get(), out);
        if (out.content) {
            compareHeaders(message, out.content.get(), out);
        }
        return out;
    }
    case Found::InlineEncrypted: {
        const QByteArray plain = open(found.armour, from, stop.get(), out);
        if (out.failure.isEmpty()) {
            out.text = textFrom(plain, nullptr);
        }
        return out;
    }
    default: {
        Context context(stop.get());
        Source in(found.armour);
        Sink text;
        gpgme_op_verify(context.ctx, in.data, nullptr, text.data);
        judge(gpgme_op_verify_result(context.ctx), from, out);
        if (out.signature.isEmpty()) {
            out.signature = QStringLiteral("unreadable");
        }
        // Whatever gpg says was signed, and nothing else in the message. A
        // broken one still shows its words, as what they are.
        out.text = textFrom(text.bytes, found.charset.constData());
        return out;
    }
    }
}

namespace
{
QByteArray multipart(const char *subtype, const QByteArray &params, const QByteArray &first, const QByteArray &second, QByteArray *type)
{
    const QByteArray boundary = "=-" + QUuid::createUuid().toString(QUuid::Id128).toLatin1();
    *type = QByteArray("multipart/") + subtype + "; " + params + "; boundary=\"" + boundary + '"';
    return "--" + boundary + '\n' + first + "\n--" + boundary + '\n' + second + "\n--" + boundary + "--\n";
}

QByteArray signedBody(const QByteArray &part, const Key &own, bool unattended, QByteArray *type, QString *error)
{
    Stop stop;
    Context context(&stop);
    if (unattended) {
        gpgme_set_pinentry_mode(context.ctx, GPGME_PINENTRY_MODE_ERROR);
    }
    gpgme_key_t key = nullptr;
    if (gpgme_get_key(context.ctx, own.fingerprint.toLatin1().constData(), &key, 1) || !key) {
        *error = QStringLiteral("noOwnKey");
        return {};
    }
    const bool named = !gpgme_signers_add(context.ctx, key);
    gpgme_key_unref(key);
    if (!named) {
        *error = QStringLiteral("noOwnKey");
        return {};
    }
    QByteArray sent = part;
    sent.replace('\n', "\r\n");
    Source in(sent);
    Sink out;
    const gpgme_error_t err = gpgme_op_sign(context.ctx, in.data, out.data, GPGME_SIG_MODE_DETACH);
    gpgme_sign_result_t result = gpgme_op_sign_result(context.ctx);
    if (err || !result || !result->signatures) {
        const QString why = failureOf(err);
        *error = why.isEmpty() ? QStringLiteral("failed") : unattended ? QStringLiteral("locked") : why;
        return {};
    }
    const QByteArray hash = QByteArray(gpgme_hash_algo_name(result->signatures->hash_algo)).toLower();
    return multipart("signed", "micalg=pgp-" + hash + "; protocol=\"application/pgp-signature\"", part,
                     "Content-Type: application/pgp-signature; name=\"signature.asc\"\nContent-Description: OpenPGP digital signature\n\n" + out.bytes.trimmed() + '\n', type);
}

QByteArray encryptedBody(const QByteArray &part, const QList<Key> &readers, const Key *signer, bool unattended, QByteArray *type, QString *error)
{
    Stop stop;
    Context context(&stop);
    if (unattended) {
        gpgme_set_pinentry_mode(context.ctx, GPGME_PINENTRY_MODE_ERROR);
    }
    QList<gpgme_key_t> list;
    for (const Key &k : readers) {
        gpgme_key_t key = nullptr;
        if (!gpgme_get_key(context.ctx, k.fingerprint.toLatin1().constData(), &key, 0) && key) {
            list.append(key);
        }
    }
    bool named = !signer;
    if (signer) {
        gpgme_key_t key = nullptr;
        if (!gpgme_get_key(context.ctx, signer->fingerprint.toLatin1().constData(), &key, 1) && key) {
            named = !gpgme_signers_add(context.ctx, key);
            gpgme_key_unref(key);
        }
    }
    if (!named) {
        // With no signer named, gpg would sign with a key of its choosing.
        for (gpgme_key_t k : std::as_const(list)) {
            gpgme_key_unref(k);
        }
        *error = QStringLiteral("noOwnKey");
        return {};
    }
    const bool everyone = list.size() == readers.size();
    list.append(nullptr);
    QByteArray sent = part;
    sent.replace('\n', "\r\n");
    Source in(sent);
    Sink out;
    // Which keys are whose was settled when they were picked, and said to
    // the writer; gpg's own trust list only knows some of them.
    const auto flags = gpgme_encrypt_flags_t(GPGME_ENCRYPT_ALWAYS_TRUST | GPGME_ENCRYPT_NO_ENCRYPT_TO);
    const gpgme_error_t err = !everyone ? gpgme_error(GPG_ERR_NO_PUBKEY)
        : signer ? gpgme_op_encrypt_sign(context.ctx, list.data(), flags, in.data, out.data) : gpgme_op_encrypt(context.ctx, list.data(), flags, in.data, out.data);
    gpgme_encrypt_result_t result = gpgme_op_encrypt_result(context.ctx);
    const bool left = everyone && result && result->invalid_recipients;
    for (gpgme_key_t k : std::as_const(list)) {
        if (k) {
            gpgme_key_unref(k);
        }
    }
    if (err || left || out.bytes.isEmpty()) {
        const QString why = failureOf(err);
        *error = why.isEmpty() ? QStringLiteral("failed") : unattended ? QStringLiteral("locked") : why;
        return {};
    }
    return multipart("encrypted", "protocol=\"application/pgp-encrypted\"", "Content-Type: application/pgp-encrypted\n\nVersion: 1\n",
                     "Content-Type: application/octet-stream; name=\"encrypted.asc\"\nContent-Disposition: inline; filename=\"encrypted.asc\"\n\n" + out.bytes.trimmed() + '\n', type);
}

void setBody(CamelMimeMessage *message, const QByteArray &type, const QByteArray &body)
{
    CamelDataWrapper *wrapper = camel_data_wrapper_new();
    camel_data_wrapper_construct_from_data_sync(wrapper, body.constData(), body.size(), nullptr, nullptr);
    camel_data_wrapper_set_mime_type(wrapper, type.constData());
    camel_medium_set_content(CAMEL_MEDIUM(message), wrapper);
    g_object_unref(wrapper);
}
}

Sealed seal(CamelMimeMessage *message, const Order &order)
{
    Sealed out;
    if (!ready()) {
        out.error = QStringLiteral("unavailable");
        return out;
    }
    QStringList everyone{order.from};
    if (order.encrypt && !order.draft) {
        everyone += order.people + order.hidden;
    }
    const QList<Key> all = keys(everyone);
    const Key own = best(all, order.from, true);
    if (own.fingerprint.isEmpty()) {
        out.error = QStringLiteral("noOwnKey");
        return out;
    }
    QHash<QString, Key> theirs;
    if (order.encrypt && !order.draft) {
        for (const QString &address : order.people + order.hidden) {
            const Key key = best(all, address, false);
            if (key.fingerprint.isEmpty()) {
                out.missing.append(address);
            } else if (!key.vouchedFor(address) && !order.accepted.contains(address)) {
                out.unchecked.append(address);
            }
            theirs.insert(address, key);
        }
        if (!out.missing.isEmpty()) {
            out.missing.removeDuplicates();
            out.error = QStringLiteral("missing");
            return out;
        }
        if (!out.unchecked.isEmpty()) {
            out.unchecked.removeDuplicates();
            out.error = QStringLiteral("unchecked");
            return out;
        }
    }

    // The message as one part, with its headers inside too: the subject is
    // kept from everyone else, and the rest can't be changed unnoticed.
    CamelMimePart *inner = camel_mime_part_new();
    camel_medium_set_content(CAMEL_MEDIUM(inner), camel_medium_get_content(CAMEL_MEDIUM(message)));
    gchar *type = camel_content_type_format(camel_mime_part_get_content_type(inner));
    camel_mime_part_set_content_type(inner, (QByteArray(type) + "; protected-headers=\"v1\"").constData());
    g_free(type);
    for (const char *name : {"Subject", "From", "To", "Cc", "Date"}) {
        if (const gchar *value = camel_medium_get_header(CAMEL_MEDIUM(message), name)) {
            camel_medium_set_header(CAMEL_MEDIUM(inner), name, value);
        }
    }
    if (order.draft) {
        camel_medium_set_header(CAMEL_MEDIUM(inner), "X-Wildos-Draft", order.draftState.constData());
    }
    QByteArray part = written(CAMEL_DATA_WRAPPER(inner));
    g_object_unref(inner);
    part.replace("\r\n", "\n");
    // Some servers put a > before a line that starts so, which would break
    // the signature. Only text has such lines, and all text is
    // quoted-printable.
    part.replace("\nFrom ", "\n=46rom ");

    QByteArray outerType;
    if (!order.encrypt) {
        const QByteArray body = signedBody(part, own, order.unattended, &outerType, &out.error);
        if (out.error.isEmpty()) {
            setBody(message, outerType, body);
            out.message = written(CAMEL_DATA_WRAPPER(message));
        }
        return out;
    }
    // With separate copies to make, it is signed once and then encrypted for
    // each, so there is one prompt however many there are.
    const bool signFirst = order.sign && !order.draft && !order.hidden.isEmpty();
    if (signFirst) {
        const QByteArray body = signedBody(part, own, order.unattended, &outerType, &out.error);
        if (!out.error.isEmpty()) {
            return out;
        }
        part = "Content-Type: " + outerType + "\n\n" + body;
    }
    const Key *signer = order.sign && !order.draft && !signFirst ? &own : nullptr;
    camel_mime_message_set_subject(message, "...");
    const auto sealFor = [&](const QStringList &people) {
        QList<Key> readers{own};
        for (const QString &address : people) {
            const Key key = theirs.value(address);
            if (std::none_of(readers.cbegin(), readers.cend(), [&key](const Key &k) { return k.fingerprint == key.fingerprint; })) {
                readers.append(key);
            }
        }
        const QByteArray body = encryptedBody(part, readers, signer, order.unattended, &outerType, &out.error);
        if (!out.error.isEmpty()) {
            return QByteArray();
        }
        setBody(message, outerType, body);
        return written(CAMEL_DATA_WRAPPER(message));
    };
    out.message = sealFor(order.draft ? QStringList() : order.people);
    camel_mime_message_set_recipients(message, CAMEL_RECIPIENT_TYPE_BCC, nullptr);
    for (const QString &address : order.hidden) {
        if (!out.error.isEmpty()) {
            break;
        }
        out.copies.append({address, sealFor({address})});
    }
    return out;
}

QList<Key> keys(const QStringList &addresses, bool *ok)
{
    QList<Key> list;
    if (ok) {
        *ok = ready();
    }
    if (!ready()) {
        return list;
    }
    QList<QByteArray> patterns;
    for (const QString &a : addresses) {
        if (a.contains(QLatin1Char('@'))) {
            patterns.append('<' + a.trimmed().toUtf8() + '>');
        }
    }
    if (!addresses.isEmpty() && patterns.isEmpty()) {
        return list;
    }
    QList<const char *> raw;
    for (const QByteArray &p : std::as_const(patterns)) {
        raw.append(p.constData());
    }
    raw.append(nullptr);
    Context context;
    gpgme_set_keylist_mode(context.ctx, GPGME_KEYLIST_MODE_LOCAL | GPGME_KEYLIST_MODE_WITH_SECRET);
    if (gpgme_op_keylist_ext_start(context.ctx, patterns.isEmpty() ? nullptr : raw.data(), 0, 0)) {
        return list;
    }
    gpgme_key_t k = nullptr;
    while (!gpgme_op_keylist_next(context.ctx, &k)) {
        const Key key = keyFrom(k);
        gpgme_key_unref(k);
        if (!key.fingerprint.isEmpty() && std::none_of(list.cbegin(), list.cend(), [&key](const Key &o) { return o.fingerprint == key.fingerprint; })) {
            list.append(key);
        }
    }
    gpgme_op_keylist_end(context.ctx);
    return list;
}

Key best(const QList<Key> &keys, const QString &address, bool own)
{
    const QString a = address.trimmed().toLower();
    Key found;
    for (const Key &k : keys) {
        if (!k.addresses.contains(a) || !k.ended.isEmpty() || !k.canEncrypt || (own && !(k.secret && k.canSign))) {
            continue;
        }
        const bool better = found.fingerprint.isEmpty() || (k.vouchedFor(a) != found.vouchedFor(a) ? k.vouchedFor(a) : k.created > found.created);
        if (better) {
            found = k;
        }
    }
    return found;
}

QList<Key> inspect(const QByteArray &data, bool *damaged)
{
    QList<Key> list;
    if (!ready() || data.isEmpty()) {
        return list;
    }
    Context context;
    gpgme_set_keylist_mode(context.ctx, GPGME_KEYLIST_MODE_LOCAL | GPGME_KEYLIST_MODE_SIGS);
    Source in(data);
    if (gpgme_op_keylist_from_data_start(context.ctx, in.data, 0)) {
        return list;
    }
    gpgme_key_t k = nullptr;
    while (!gpgme_op_keylist_next(context.ctx, &k)) {
        list.append(keyFrom(k));
        // Every name has to be one the key's owner put there. gpg keeps any
        // that somebody else added, as long as one is right.
        bool names = k->uids;
        for (gpgme_user_id_t id = k->uids; id; id = id->next) {
            bool named = id->revoked;
            for (gpgme_key_sig_t sig = id->signatures; sig; sig = sig->next) {
                const gpg_err_code_t code = gpgme_err_code(sig->status);
                named = named || (k->subkeys && qstrcmp(sig->keyid, k->subkeys->keyid) == 0
                                  && (code == GPG_ERR_NO_ERROR || code == GPG_ERR_SIG_EXPIRED || code == GPG_ERR_KEY_EXPIRED));
            }
            names = names && named;
        }
        if (damaged && !names) {
            *damaged = true;
        }
        gpgme_key_unref(k);
    }
    gpgme_op_keylist_end(context.ctx);
    return list;
}

QString import(const QByteArray &data, bool secret)
{
    if (!ready()) {
        return QStringLiteral("unavailable");
    }
    bool damaged = false;
    const QList<Key> inside = inspect(data, &damaged);
    if (inside.isEmpty()) {
        return QStringLiteral("nothing");
    }
    if (damaged) {
        return QStringLiteral("damaged");
    }
    const bool own = std::any_of(inside.cbegin(), inside.cend(), [](const Key &k) {
        return k.secret;
    });
    // A private key that came with a message is no key to trust: whoever
    // sent it has it too.
    if (own && !secret) {
        return QStringLiteral("secret");
    }
    Stop stop;
    Context context(&stop);
    Source in(data);
    const gpgme_error_t err = gpgme_op_import(context.ctx, in.data);
    gpgme_import_result_t result = gpgme_op_import_result(context.ctx);
    const QString why = failureOf(err);
    if (!why.isEmpty()) {
        return why;
    }
    if (err || !result || (own ? result->secret_imported + result->secret_unchanged : result->imported + result->unchanged) == 0) {
        return QStringLiteral("failed");
    }
    return {};
}

QString create(const QString &name, const QString &address)
{
    if (!ready()) {
        return QStringLiteral("unavailable");
    }
    Stop stop;
    Context context(&stop);
    QString who = name;
    who.remove(QRegularExpression(QStringLiteral("[<>()\\x00-\\x1f]")));
    const QByteArray uid = (who.simplified().isEmpty() ? address : QStringLiteral("%1 <%2>").arg(who.simplified(), address)).toUtf8();
    // "default" is GnuPG's own choice of a signing key and one for
    // encryption: ed25519 and cv25519 since 2.3.
    const gpgme_error_t err = gpgme_op_createkey(context.ctx, uid.constData(), "default", 0, 0, nullptr, GPGME_CREATE_FORCE | GPGME_CREATE_NOEXPIRE);
    if (!err) {
        return {};
    }
    const QString why = failureOf(err);
    return why.isEmpty() ? QStringLiteral("failed") : why;
}

QByteArray exported(const QString &fingerprint)
{
    // Asked for no key in particular, gpg gives other people's.
    if (fingerprint.isEmpty() || !ready()) {
        return {};
    }
    Context context;
    Sink out;
    // Without the signatures other people put on it: they say who knows whom.
    if (gpgme_op_export(context.ctx, fingerprint.toLatin1().constData(), GPGME_EXPORT_MODE_MINIMAL, out.data)) {
        return {};
    }
    return out.bytes;
}

bool checked(const QString &fingerprint, const QString &address)
{
    return !fingerprint.isEmpty() && QSettings().value(QStringLiteral("encryption/checked/") + fingerprint).toStringList().contains(address.trimmed().toLower());
}

void setChecked(const QString &fingerprint, const QString &address, bool on)
{
    QSettings settings;
    const QString key = QStringLiteral("encryption/checked/") + fingerprint;
    QStringList list = settings.value(key).toStringList();
    const QString a = address.trimmed().toLower();
    list.removeAll(a);
    if (on) {
        list.append(a);
    }
    if (list.isEmpty()) {
        settings.remove(key);
    } else {
        settings.setValue(key, list);
    }
}

QByteArray autocryptKey(const QString &header, const QString &address)
{
    QString who, data;
    for (const QString &field : header.split(QLatin1Char(';'))) {
        const qsizetype at = field.indexOf(QLatin1Char('='));
        const QString name = field.left(at).trimmed().toLower();
        if (at < 0) {
            continue;
        }
        if (name == QLatin1String("addr")) {
            who = field.mid(at + 1).trimmed();
        } else if (name == QLatin1String("keydata")) {
            data = field.mid(at + 1);
        }
    }
    data.remove(QRegularExpression(QStringLiteral("\\s")));
    return who.compare(address.trimmed(), Qt::CaseInsensitive) == 0 && data.size() < 100000 ? QByteArray::fromBase64(data.toLatin1()) : QByteArray();
}

QString spaced(const QString &fingerprint)
{
    QString out;
    for (qsizetype i = 0; i < fingerprint.size(); i += 4) {
        out += (i ? QStringLiteral(" ") : QString()) + fingerprint.mid(i, 4);
    }
    return out;
}
}
