#pragma once

#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>

// The keys for signed and encrypted mail as Settings and the reading pane
// show them (crypt.h). Reads nothing until refresh(), and asks before it
// keeps a key that came from somewhere else.
class KeyRing : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    // Whose own keys to show: an account's address and its extra ones.
    Q_PROPERTY(QStringList addresses MEMBER m_addresses NOTIFY addressesChanged)
    // [{fingerprint (in fours), id, name, address, addresses, created,
    // ended, inUse, checked}], checked being those of its addresses it is
    // trusted for: the person's own and other people's.
    Q_PROPERTY(QVariantList own READ own NOTIFY changed)
    Q_PROPERTY(QVariantList others READ others NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // The keys in a file or message waiting for a yes, in the same form.
    Q_PROPERTY(QVariantList offered READ offered NOTIFY offeredChanged)

public:
    using QObject::QObject;

    QVariantList own() const
    {
        return m_own;
    }
    QVariantList others() const
    {
        return m_others;
    }
    bool ready() const
    {
        return m_ready;
    }
    bool busy() const
    {
        return m_busy;
    }
    QVariantList offered() const
    {
        return m_offered;
    }

    Q_INVOKABLE void refresh();
    // A new OpenPGP key; the system asks for its passphrase.
    Q_INVOKABLE void create(const QString &name, const QString &address);
    // Looks at a key and answers with offeredChanged. A file the person
    // picked may hold their own private key; a message may not.
    Q_INVOKABLE void offerFile(const QUrl &file);
    Q_INVOKABLE void offer(const QByteArray &key);
    Q_INVOKABLE void acceptOffer();
    Q_INVOKABLE void refuseOffer();
    Q_INVOKABLE void exportKey(const QString &id, const QUrl &file);
    // Whether an account's new messages start signed or encrypted.
    Q_INVOKABLE bool startsWith(const QString &accountId, const QString &what) const;
    Q_INVOKABLE void setStartsWith(const QString &accountId, const QString &what, bool on);
    // The fingerprint was compared with its owner's, for this address.
    Q_INVOKABLE void setChecked(const QString &id, const QString &address, bool on);

Q_SIGNALS:
    void addressesChanged();
    void changed();
    void busyChanged();
    void offeredChanged();
    // A key was kept, so what couldn't be checked before may be now.
    void kept();
    void said(const QString &text);

private:
    void work(std::function<QString()> job, std::function<void(const QString &)> then);
    QStringList ownAddresses() const;
    void inspected(const QByteArray &data, bool mayBeOwn);

    QStringList m_addresses;
    QVariantList m_own;
    QVariantList m_others;
    QVariantList m_offered;
    QByteArray m_offeredData;
    bool m_mayBeOwn = false;
    bool m_ready = false;
    bool m_busy = false;
};
