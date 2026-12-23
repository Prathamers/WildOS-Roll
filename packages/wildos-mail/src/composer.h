#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>
#include <optional>

#include <camel/camel.h>

class QQmlEngine;
class QJSEngine;

// The messages with a reply set aside under them (Composer::park), for the
// list to mark "[Draft]" as Outlook does: keys holds each message's key.
class ParkedReplies : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QStringList keys READ keys NOTIFY changed)

public:
    static ParkedReplies *instance();
    static ParkedReplies *create(QQmlEngine *, QJSEngine *);
    QStringList keys() const;
    Q_INVOKABLE bool has(const QString &key) const
    {
        return keys().contains(key);
    }

Q_SIGNALS:
    void changed();

private:
    using QObject::QObject;
};

// A message being written. QML fills in the fields; send() builds the
// message, puts it in the Outbox and lets the engine send it, so a message
// written offline simply waits there. Drafts save themselves to this PC a
// moment after each change and reach the server's Drafts at most every 30
// seconds, and at once on close and on quit. Reading files and building the
// message happen on a worker thread, in order, so typing never waits.
class Composer : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString accountId MEMBER m_accountId NOTIFY changed)
    // "Name <address>" to send as: the account's own address or one of its
    // extra From addresses. Empty is the account's own.
    Q_PROPERTY(QString fromAddress MEMBER m_fromAddress NOTIFY changed)
    Q_PROPERTY(QString replyTo MEMBER m_replyTo NOTIFY changed)
    // "high", "low" or empty for normal.
    Q_PROPERTY(QString importance MEMBER m_importance NOTIFY changed)
    Q_PROPERTY(bool readReceipt MEMBER m_readReceipt NOTIFY changed)
    Q_PROPERTY(bool deliveryReceipt MEMBER m_deliveryReceipt NOTIFY changed)
    Q_PROPERTY(QString to MEMBER m_to NOTIFY changed)
    Q_PROPERTY(QString cc MEMBER m_cc NOTIFY changed)
    Q_PROPERTY(QString bcc MEMBER m_bcc NOTIFY changed)
    Q_PROPERTY(QString subject MEMBER m_subject NOTIFY changed)
    Q_PROPERTY(QString bodyHtml MEMBER m_bodyHtml NOTIFY changed)
    Q_PROPERTY(QString bodyText MEMBER m_bodyText NOTIFY changed)
    Q_PROPERTY(QString quoteHeader MEMBER m_quoteHeader NOTIFY changed)
    Q_PROPERTY(QString quote MEMBER m_quote NOTIFY changed)
    // The message answered with its own formatting (quoted.h), kept as it was
    // sent. Empty once it is part of the words, where it can be edited.
    Q_PROPERTY(QString originalHtml MEMBER m_originalHtml NOTIFY changed)
    Q_PROPERTY(QString inReplyTo MEMBER m_inReplyTo NOTIFY changed)
    Q_PROPERTY(QString references MEMBER m_references NOTIFY changed)
    // An answer to an invitation, as iCalendar (METHOD:REPLY), sent as a
    // version of the message calendar programs read.
    Q_PROPERTY(QString calendarReply MEMBER m_calendarReply NOTIFY changed)
    // An automatic reply: marked so (RFC 3834) other programs don't answer it.
    Q_PROPERTY(bool autoReply MEMBER m_autoReply NOTIFY changed)
    // Signed and encrypted mail (crypt.h). Either one makes sending a matter
    // of protect() first.
    Q_PROPERTY(bool sign READ sign WRITE setSign NOTIFY protectionChanged)
    Q_PROPERTY(bool encrypt READ encrypt WRITE setEncrypt NOTIFY protectionChanged)
    // It carries words that came encrypted, so its drafts are encrypted
    // whatever is chosen, and sending it in the open is worth a question.
    Q_PROPERTY(bool quotesEncrypted READ quotesEncrypted NOTIFY protectionChanged)
    // Between protect() and its answer.
    Q_PROPERTY(bool protecting READ protecting NOTIFY sendingChanged)
    // Who there is no key for, and whose key hasn't been checked, from the
    // last checkKeys().
    Q_PROPERTY(QStringList missingKeys READ missingKeys NOTIFY keysChanged)
    Q_PROPERTY(QStringList uncheckedKeys READ uncheckedKeys NOTIFY keysChanged)
    // The person has no key of their own for this address.
    Q_PROPERTY(bool needsKey READ needsKey NOTIFY keysChanged)
    Q_PROPERTY(QVariantList attachments READ attachments NOTIFY attachmentsChanged)
    Q_PROPERTY(QString savedAt READ savedAt NOTIFY savedAtChanged)
    Q_PROPERTY(bool sending READ sending NOTIFY sendingChanged)

public:
    explicit Composer(QObject *parent = nullptr);
    ~Composer() override;

    QVariantList attachments() const;
    QString savedAt() const
    {
        return m_savedAt;
    }
    bool sending() const
    {
        return m_sending;
    }

    bool sign() const
    {
        return m_sign;
    }
    void setSign(bool on);
    bool encrypt() const
    {
        return m_encrypt;
    }
    void setEncrypt(bool on);
    // Another account or address to send as. An account whose new messages
    // are signed or encrypted turns that on, and never off.
    Q_INVOKABLE void sendFrom(const QString &accountId, const QString &address);
    bool quotesEncrypted() const
    {
        return m_quotesEncrypted;
    }
    QStringList missingKeys() const
    {
        return m_missingKeys;
    }
    QStringList uncheckedKeys() const
    {
        return m_uncheckedKeys;
    }
    bool needsKey() const
    {
        return m_needsKey;
    }
    // Looks up the keys for the people in these fields, without waiting.
    Q_INVOKABLE void checkKeys(const QStringList &fields);
    // Whether send() needs protect() first. Automatic replies and answers to
    // invitations go as they are: nobody is there to give a passphrase for
    // the one, and calendars can't read the other.
    Q_INVOKABLE bool needsProtecting() const
    {
        return (m_sign || m_encrypt) && !m_autoReply && m_calendarReply.isEmpty();
    }
    // Signs and encrypts the message as it is now, answered with
    // protectFinished; send(), sendAt() and sendWithUndo() then send that.
    // Without a key for everyone it says who is missing, and nothing goes.
    // accepted are the addresses the writer has agreed to encrypt for though
    // their keys aren't checked. Others are asked about: uncheckedFound().
    Q_INVOKABLE void protect(const QStringList &accepted = {});
    // The message was closed or changed for another meanwhile: whatever is
    // still being signed goes nowhere.
    Q_INVOKABLE void stopProtecting();
    bool protecting() const
    {
        return m_protecting;
    }
    // Both steps, for sending without a window: at when, or now.
    void sendProtected(const QDateTime &when, std::function<void(bool)> done);
    // For sending on another program's say so: no passphrase prompt comes up
    // for it, and a message that needs one doesn't go.
    void setUnattended()
    {
        m_unattended = true;
    }
    // The person's public key as a file, for others to write to them.
    Q_INVOKABLE void attachKey();
    // Whether an account's new messages start signed or encrypted.
    static bool startsWith(const QString &accountId, const QString &what);
    static void setStartsWith(const QString &accountId, const QString &what, bool on);

    // Starts from a reply or forward (MessageView.replyData) or empty.
    Q_INVOKABLE void start(const QVariantMap &data);
    Q_INVOKABLE void addAttachment(const QUrl &file);
    Q_INVOKABLE void removeAttachment(int index);
    // The file as it will be sent, to look at or open before it goes.
    Q_INVOKABLE QUrl previewFile(int index) const;
    Q_INVOKABLE void openAttachment(int index) const;
    // Whether any file goes with the message, counting one still being read.
    Q_INVOKABLE bool carriesFiles() const;
    // Whether these words speak of an attached file.
    Q_INVOKABLE static bool mentionsFiles(const QString &words);
    // Checks the addresses first; answers through problem() when one won't
    // do.
    Q_INVOKABLE bool send();
    // Schedule send: the message waits in the Outbox until then.
    Q_INVOKABLE bool sendAt(const QDateTime &when);
    // Send with Undo: the message waits delaySeconds in the Outbox, and
    // undoSend() takes it back and puts everything back here as a draft.
    Q_INVOKABLE bool sendWithUndo(int delaySeconds);
    Q_INVOKABLE bool undoSend();
    // Undo send while another new message is open: the stopped one goes to
    // Drafts instead of replacing it.
    Q_INVOKABLE bool undoSendToDrafts();
    // Saved message templates, kept on this PC: [{id, name, html, subject}].
    Q_INVOKABLE QVariantList templates() const;
    Q_INVOKABLE void saveTemplate(const QString &name, const QString &subject, const QString &html);
    Q_INVOKABLE void removeTemplate(const QString &id);
    Q_INVOKABLE void discard();
    Q_INVOKABLE void touch();
    // Files the draft on the server now if anything changed since it was
    // last filed there: closing the message, Ctrl+S and quitting.
    Q_INVOKABLE void flushDraft();
    // Reading another message while replying, as in Outlook: the reply is
    // filed in Drafts and set aside under the message it answers, and
    // resume() carries on with it when that message is picked again.
    Q_INVOKABLE void park(const QString &key);
    Q_INVOKABLE bool resume(const QString &key);
    // Drafts a crash or power cut left on this PC before they reached the
    // server: filed in Drafts now.
    static void recoverDrafts();
    // Files every open draft on the server and waits for it, for quitting
    // and the session ending, when the event loop no longer runs.
    static void flushAll();
    // Carries on the message another composer was writing (Pop out): the
    // fields, attachments and its draft, which isn't saved twice.
    Q_INVOKABLE void takeOver(Composer *from);

Q_SIGNALS:
    void changed();
    // Just before a draft is built: the window copies what is in the editor
    // into the fields, so the draft is what was typed.
    void aboutToSave();
    void attachmentsChanged();
    void savedAtChanged();
    void sendingChanged();
    void sent();
    void templatesChanged();
    // A message sent with Undo is back as a draft.
    void restored();
    void protectionChanged();
    void keysChanged();
    // Instead of protectFinished(): whose keys aren't checked. protect()
    // with them goes on.
    void uncheckedFound(const QStringList &addresses);
    void protectFinished(bool ok);
    void problem(const QString &text);

private:
    friend class ParkedReplies;
    // A message on its way to the Outbox, which Undo send can stop.
    struct SendTicket;
    // Filled on the worker thread, which also builds the message after it,
    // so a message sent straight after adding a file still carries it. The
    // GUI thread reads one only once it is ready.
    struct Attachment {
        QString name;
        QString mimeType;
        QByteArray data;
        QString thumbnail;
        bool photoCleaned = false;
        // A photo whose details couldn't be taken out, said so on its tile.
        bool photoUncleaned = false;
        bool ready = false;
        bool failed = false;
    };
    using Attachments = QList<std::shared_ptr<Attachment>>;

    // Everything building the message needs, copied on the GUI thread.
    struct Parts {
        QString accountId, accountName, accountEmail, fromAddress, replyTo, importance, to, cc, bcc, subject, bodyHtml, bodyText,
            quoteHeader, quote, originalHtml, inReplyTo, references, calendarReply;
        bool fromAllowed = false;
        bool readReceipt = false;
        bool deliveryReceipt = false;
        bool autoReply = false;
        bool plainOnly = false;
        bool sign = false;
        bool encrypt = false;
        bool quotesEncrypted = false;
        // The account's own choices differ from Mail's usual ones, so a
        // draft notes what this message's are.
        bool noteChoices = false;
        Attachments attachments;
    };
    // The message signed or encrypted and ready for the Outbox: more than
    // one when somebody is in Bcc.
    struct Protected {
        QList<QByteArray> messages;
        int cleaned = 0;
    };

    // One message's draft as it goes from this PC to the server. It
    // outlives the composer, so a draft still being filed when the window
    // closes or another message starts lands where it should.
    struct Draft {
        QPointer<Composer> owner;
        QString localName;
        // Built but not yet on the server, and which account it is for.
        QByteArray pending;
        QString pendingAccount;
        // The copy on the server, replaced by the next one filed.
        QString uid;
        QString uidAccount;
        int building = 0;
        bool uploading = false;
        bool uploadAgain = false;
        bool uploadScheduled = false;
        bool forceUpload = false;
        bool flushWanted = false;
        bool failed = false;
        // Sent or thrown away: a copy still being filed is deleted when it
        // lands.
        bool finished = false;
        QElapsedTimer lastUpload;
    };

    // The message as bytes, ready to send or file as a draft.
    // Empty for a draft that has to be encrypted and couldn't be.
    static QByteArray build(const Parts &parts, bool draft, int *cleanedPhotos);
    static CamelMimeMessage *compose(const Parts &parts, bool draft, int *cleanedPhotos);
    static QString ownAddress(const Parts &parts);
    static QString failureText(const QString &failure, const QStringList &missing);
    Parts parts() const;
    bool check();
    bool queue(const QDateTime &when, std::shared_ptr<SendTicket> *ticket);
    void saveDraft();
    void newDraft();
    static void read(Attachment &a, const QString &path);
    void makeThumbnail(const std::shared_ptr<Attachment> &slot);
    static void track(const std::shared_ptr<Draft> &draft);
    static void upload(const std::shared_ptr<Draft> &draft, bool force);
    static void writeMeta(const std::shared_ptr<Draft> &draft);
    static void removeLocal(const std::shared_ptr<Draft> &draft);
    static QString localDir();

    QString m_accountId;
    QString m_fromAddress, m_replyTo, m_importance;
    bool m_readReceipt = false;
    bool m_deliveryReceipt = false;
    // What was sent with Undo, to put back if asked.
    struct Snapshot {
        QString accountId, fromAddress, replyTo, importance, to, cc, bcc, subject, bodyHtml, bodyText, quoteHeader, quote, originalHtml, inReplyTo,
            references;
        bool readReceipt = false;
        bool deliveryReceipt = false;
        Attachments attachments;
        std::shared_ptr<SendTicket> ticket;
        bool sign = false;
        bool encrypt = false;
        bool quotesEncrypted = false;
    };
    bool takeBack();
    std::optional<Snapshot> m_undo;
    void applySnapshot(const Snapshot &snap);
    QString m_to, m_cc, m_bcc, m_subject, m_bodyHtml, m_bodyText, m_quoteHeader, m_quote, m_originalHtml, m_inReplyTo, m_references;
    QString m_calendarReply;
    Attachments m_attachments;
    QString m_savedAt;
    bool m_sending = false;
    bool m_started = false;
    bool m_autoReply = false;
    bool m_sign = false;
    bool m_encrypt = false;
    bool m_quotesEncrypted = false;
    std::shared_ptr<Protected> m_protected;
    QStringList m_missingKeys;
    QStringList m_uncheckedKeys;
    bool m_needsKey = false;
    int m_keyCheck = 0;
    int m_protectRun = 0;
    void seal(const QStringList &accepted, bool ask);
    bool m_protecting = false;
    bool m_unattended = false;
    // Said once that this draft can't be kept.
    bool m_saidUnsaved = false;
    // Changed since the draft was last built.
    bool m_dirty = false;
    QTimer m_draftTimer;
    std::shared_ptr<Draft> m_draft;
    static void deleteDraftIn(const QString &account, const QString &uid);
};
