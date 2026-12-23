#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <memory>
#include <optional>

#include <camel/camel.h>

class QThreadPool;

// Signed and encrypted mail (OpenPGP), on GnuPG through its own library,
// GPGME. Camel has a wrapper round gpg too, but it copies signed text into
// files in /tmp, asks for passphrases itself and doesn't say which key signed
// or which of its addresses are vouched for. Keys are the person's own GnuPG
// ones, and passphrases are asked for by the system's pinentry, so Mail never
// sees them.
//
// Everything here blocks: call it from a worker thread. Nothing runs, and no
// keyring is made, until a message needs it.
namespace Crypt
{
struct Key {
    QString fingerprint;
    QString name;
    QString address;
    // Every address on the key that hasn't been withdrawn, in lower case.
    QStringList addresses;
    // Those GnuPG itself takes to be their owner's: the person's own keys,
    // and keys they have certified.
    QSet<QString> valid;
    QDateTime created;
    QDateTime expires;
    bool secret = false;
    bool canSign = false;
    bool canEncrypt = false;
    // "revoked", "expired" or "disabled"; empty for a key in use.
    QString ended;
    bool vouchedFor(const QString &email) const;
};

// Ends whatever GnuPG is doing for one message, its passphrase prompt
// included, once nobody is waiting for the answer.
class Stop
{
public:
    void stop();
    bool stopped() const;

private:
    friend class Context;
    mutable QMutex m_lock;
    void *m_context = nullptr;
    int m_prompt = 0;
    bool m_stopped = false;
};

// What was found in a message and what may be shown of it.
struct Reading {
    bool encrypted = false;
    // Why there is nothing to show: "noKey", "stopped" (the passphrase
    // wasn't given), "passphrase" (it was wrong), "noPrompt", "changed",
    // "damaged", "smime", "unavailable" or "closed" (nobody opened it).
    QString failure;
    // "" for unsigned, else "verified", "unchecked", "otherAddress",
    // "otherHeaders" (verified, but signedFrom, signedTo or signedDate says
    // it isn't the message as it was sent), "unknownKey", "changed",
    // "expired", "revoked" or "unreadable".
    QString signature;
    QString signer;
    QString signerAddress;
    QString fingerprint;
    // The message had parts outside what was protected. They aren't in
    // content.
    bool partial = false;
    // The part to show instead of the message: only what was decrypted, or
    // only what the signature covers, made from the very bytes checked.
    std::shared_ptr<CamelMimePart> content;
    // The same for PGP written into a plain message, which is only text.
    std::optional<QString> text;
    // The subject from inside (protected headers).
    std::optional<QString> subject;
    // Who a signed message was from and to, and when, by the headers its
    // signature covers. Only those that differ from the ones it came with.
    QString signedFrom;
    QString signedTo;
    QDateTime signedDate;
    // How a draft was to be sent (see Order::draft).
    QString draft;
};

// One at a time, so a message never has two passphrase prompts up.
QThreadPool *pool();

// True for a message read() has something to do for. Runs nothing.
bool concerns(CamelMimeMessage *message);
// True for a message whose words are encrypted. Runs nothing.
bool encrypted(CamelMimeMessage *message);
// from is the address the message says it is from. asked is when it was
// opened: a prompt turned down after that answers for this one too.
Reading read(CamelMimeMessage *message, const QString &from, const std::shared_ptr<Stop> &stop, const QDateTime &asked);

struct Order {
    bool sign = false;
    bool encrypt = false;
    QString from;
    // To and Cc, then Bcc, addresses only.
    QStringList people;
    QStringList hidden;
    // A draft is for the writer alone, never signed, and says inside how it
    // was to be sent.
    bool draft = false;
    QByteArray draftState;
    // Bare addresses the writer has agreed to encrypt for though their keys
    // haven't been checked.
    QStringList accepted;
    // Nobody is there for a prompt: signing works only while GnuPG still
    // remembers the passphrase, and is "locked" otherwise.
    bool unattended = false;
};
struct Sealed {
    // Empty, or "noOwnKey", "missing", "unchecked", "stopped", "passphrase",
    // "noPrompt", "locked", "unavailable" or "failed".
    QString error;
    QStringList missing;
    // Whose key hasn't been checked and wasn't accepted: nothing is made
    // until the writer has said yes to them.
    QStringList unchecked;
    // The message for To and Cc, and one for each person in Bcc, so nobody
    // can tell from it that there were others.
    QByteArray message;
    QList<QPair<QString, QByteArray>> copies;
};
Sealed seal(CamelMimeMessage *message, const Order &order);

// The keys on this PC, those of these addresses or all of them.
QList<Key> keys(const QStringList &addresses = {}, bool *ok = nullptr);
// The one to use for an address, from keys(); empty fingerprint for none.
Key best(const QList<Key> &keys, const QString &address, bool own);
// The keys in a file or a message, without keeping them. damaged is set when
// one of them has no name its own signature holds for, which gpg takes in
// all the same.
QList<Key> inspect(const QByteArray &data, bool *damaged = nullptr);
// Keeps them. secret says whether the person's own may be among them.
QString import(const QByteArray &data, bool secret);
QString create(const QString &name, const QString &address);
QByteArray exported(const QString &fingerprint);

// Keys whose fingerprint the person has compared, for one address each: a
// key that gains another address later isn't trusted for that one.
bool checked(const QString &fingerprint, const QString &address);
void setChecked(const QString &fingerprint, const QString &address, bool on);

// The key in an Autocrypt header, if it is for this address.
QByteArray autocryptKey(const QString &header, const QString &address);
QString spaced(const QString &fingerprint);
}
