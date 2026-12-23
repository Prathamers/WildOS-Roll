#include "keyring.h"

#include "composer.h"
#include "crypt.h"
#include "formats.h"

#include <QCoreApplication>
#include <QFile>
#include <QPointer>
#include <QSaveFile>
#include <QThreadPool>

#include <memory>

namespace
{
QVariantMap shown(const Crypt::Key &key, const QString &inUse = {})
{
    QStringList checked;
    for (const QString &address : key.addresses) {
        if (key.vouchedFor(address)) {
            checked.append(address);
        }
    }
    return {{QStringLiteral("id"), key.fingerprint},
            {QStringLiteral("fingerprint"), Crypt::spaced(key.fingerprint)},
            {QStringLiteral("name"), key.name},
            {QStringLiteral("address"), key.address},
            {QStringLiteral("addresses"), key.addresses},
            {QStringLiteral("created"), Formats::shortDate(key.created.date())},
            {QStringLiteral("ended"), key.ended},
            {QStringLiteral("secret"), key.secret},
            {QStringLiteral("inUse"), key.fingerprint == inUse},
            {QStringLiteral("checked"), checked}};
}

QString failure(const QString &why)
{
    if (why.isEmpty()) {
        return {};
    }
    if (why == QLatin1String("stopped")) {
        return KeyRing::tr("Stopped, as no passphrase was given.");
    }
    if (why == QLatin1String("passphrase")) {
        return KeyRing::tr("That isn't the passphrase for this key.");
    }
    if (why == QLatin1String("noPrompt") || why == QLatin1String("unavailable")) {
        return KeyRing::tr("GnuPG, which looks after keys, isn't working on this PC.");
    }
    if (why == QLatin1String("nothing")) {
        return KeyRing::tr("There's no OpenPGP key in that file.");
    }
    if (why == QLatin1String("damaged")) {
        return KeyRing::tr("That key is damaged, so it wasn't added.");
    }
    if (why == QLatin1String("secret")) {
        return KeyRing::tr("That is somebody's private key. Mail won't add one that came in a message.");
    }
    return KeyRing::tr("That didn't work. Nothing was changed.");
}
}

void KeyRing::work(std::function<QString()> job, std::function<void(const QString &)> then)
{
    if (m_busy) {
        return;
    }
    m_busy = true;
    Q_EMIT busyChanged();
    QPointer<KeyRing> self(this);
    Crypt::pool()->start([self, job = std::move(job), then = std::move(then)]() {
        const QString why = job();
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, why, then]() {
            if (self) {
                self->m_busy = false;
                Q_EMIT self->busyChanged();
                then(why);
            }
        }, Qt::QueuedConnection);
    });
}

QStringList KeyRing::ownAddresses() const
{
    QStringList mine;
    for (const QString &a : m_addresses) {
        const QString bare = a.contains(QLatin1Char('<')) ? a.section(QLatin1Char('<'), 1).section(QLatin1Char('>'), 0, 0) : a;
        mine.append(bare.trimmed().toLower());
    }
    return mine;
}

void KeyRing::refresh()
{
    const QStringList mine = ownAddresses();
    QPointer<KeyRing> self(this);
    QThreadPool::globalInstance()->start([self, mine]() {
        QVariantList own, others;
        const QList<Crypt::Key> keys = Crypt::keys();
        QStringList used;
        for (const QString &address : mine) {
            used.append(Crypt::best(keys, address, true).fingerprint);
        }
        for (const Crypt::Key &key : keys) {
            const bool ours = std::any_of(mine.cbegin(), mine.cend(), [&key](const QString &a) {
                return key.addresses.contains(a);
            });
            if (key.secret && ours) {
                own.append(shown(key, used.contains(key.fingerprint) ? key.fingerprint : QString()));
            } else if (!key.secret && !key.address.isEmpty()) {
                others.append(shown(key));
            }
        }
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, own, others]() {
            if (self) {
                self->m_own = own;
                self->m_others = others;
                self->m_ready = true;
                Q_EMIT self->changed();
            }
        }, Qt::QueuedConnection);
    });
}

void KeyRing::create(const QString &name, const QString &address)
{
    work([name, address]() { return Crypt::create(name, address); }, [this](const QString &why) {
        if (!why.isEmpty()) {
            Q_EMIT said(failure(why));
        }
        refresh();
    });
}

void KeyRing::inspected(const QByteArray &data, bool mayBeOwn)
{
    auto found = std::make_shared<QList<Crypt::Key>>();
    work([data, mayBeOwn, found]() {
        bool damaged = false;
        *found = Crypt::inspect(data, &damaged);
        if (found->isEmpty()) {
            return QStringLiteral("nothing");
        }
        if (damaged) {
            return QStringLiteral("damaged");
        }
        const bool secret = std::any_of(found->cbegin(), found->cend(), [](const Crypt::Key &k) { return k.secret; });
        return secret && !mayBeOwn ? QStringLiteral("secret") : QString();
    }, [this, data, mayBeOwn, found](const QString &why) {
        if (!why.isEmpty()) {
            Q_EMIT said(failure(why));
            return;
        }
        m_offered.clear();
        for (const Crypt::Key &key : std::as_const(*found)) {
            m_offered.append(shown(key));
        }
        m_offeredData = data;
        m_mayBeOwn = mayBeOwn;
        Q_EMIT offeredChanged();
    });
}

void KeyRing::offerFile(const QUrl &url)
{
    QFile file(url.toLocalFile());
    if (!file.open(QIODevice::ReadOnly) || file.size() > 5 * 1024 * 1024) {
        Q_EMIT said(failure(QStringLiteral("nothing")));
        return;
    }
    inspected(file.readAll(), true);
}

void KeyRing::offer(const QByteArray &key)
{
    inspected(key, false);
}

void KeyRing::acceptOffer()
{
    const QByteArray data = m_offeredData;
    const bool secret = m_mayBeOwn;
    QList<QPair<QString, QString>> mine;
    for (const QVariant &v : std::as_const(m_offered)) {
        const QVariantMap key = v.toMap();
        if (!key.value(QStringLiteral("secret")).toBool()) {
            continue;
        }
        // The person's own, from their own file: nothing to compare. Only
        // for this account's addresses, whatever others the key lists.
        const QStringList own = ownAddresses();
        for (const QString &address : key.value(QStringLiteral("addresses")).toStringList()) {
            if (own.contains(address)) {
                mine.append({key.value(QStringLiteral("id")).toString(), address});
            }
        }
    }
    refuseOffer();
    work([data, secret]() { return Crypt::import(data, secret); }, [this, mine](const QString &why) {
        if (!why.isEmpty()) {
            Q_EMIT said(failure(why));
            return;
        }
        for (const auto &[id, address] : mine) {
            Crypt::setChecked(id, address, true);
        }
        refresh();
        Q_EMIT kept();
    });
}

void KeyRing::refuseOffer()
{
    m_offered.clear();
    m_offeredData.clear();
    Q_EMIT offeredChanged();
}

void KeyRing::exportKey(const QString &id, const QUrl &url)
{
    const QString path = url.toLocalFile();
    work([id, path]() {
        const QByteArray bytes = Crypt::exported(id);
        QSaveFile file(path);
        const bool ok = !bytes.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
        return ok ? QString() : QStringLiteral("failed");
    }, [this](const QString &why) {
        Q_EMIT said(why.isEmpty() ? tr("Saved. Anyone can have this file: it only lets them write to you and check your signature.") : failure(why));
    });
}

bool KeyRing::startsWith(const QString &accountId, const QString &what) const
{
    return Composer::startsWith(accountId, what);
}

void KeyRing::setStartsWith(const QString &accountId, const QString &what, bool on)
{
    Composer::setStartsWith(accountId, what, on);
}

void KeyRing::setChecked(const QString &id, const QString &address, bool on)
{
    Crypt::setChecked(id, address, on);
    refresh();
}
