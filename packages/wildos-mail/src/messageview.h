#pragma once

#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QSet>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <memory>

#include "sendercheck.h"

namespace Crypt
{
class Stop;
}

// The message in the reading pane: who sent it, its body ready for
// HtmlView, its attachments and what was kept out of it. Set key to load a
// message; everything else follows. The address of a file (file:...) shows a
// message that came attached to another.
class QNetworkAccessManager;

class MessageView : public QObject
{
    Q_OBJECT
    // Hands the same data to other programs on this PC (dataservice.cpp).
    friend class DataService;
    QML_ELEMENT

    Q_PROPERTY(QString key READ key WRITE setKey NOTIFY keyChanged)
    // A message is on its way; what is shown (shownKey) stays until it is
    // ready, so the pane never blanks between messages.
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    // The message the fields below describe. It trails key while the next
    // one loads.
    Q_PROPERTY(QString shownKey READ shownKey NOTIFY loaded)
    // Every field is that of shownKey, body included. False while only the
    // header (from the list) is known.
    Q_PROPERTY(bool ready READ ready NOTIFY loaded)
    // Loading has taken long enough (250 ms) to be worth showing.
    Q_PROPERTY(bool slow READ slow NOTIFY loaded)
    // Shown within moments of the one before, as when stepping through the
    // list: nothing should animate.
    Q_PROPERTY(bool quick READ quick NOTIFY loaded)
    Q_PROPERTY(QString error READ error NOTIFY loaded)
    Q_PROPERTY(QString subject READ subject NOTIFY loaded)
    Q_PROPERTY(QString fromName READ fromName NOTIFY loaded)
    Q_PROPERTY(QString fromAddress READ fromAddress NOTIFY loaded)
    Q_PROPERTY(QString to READ to NOTIFY loaded)
    Q_PROPERTY(QString cc READ cc NOTIFY loaded)
    Q_PROPERTY(QString date READ date NOTIFY loaded)
    Q_PROPERTY(QString accountName READ accountName NOTIFY loaded)
    Q_PROPERTY(QString html READ html NOTIFY loaded)
    // Mail with its own colours and layout is shown on white paper, as it
    // was designed; plain and simple mail takes the window's colours.
    Q_PROPERTY(bool paper READ paper NOTIFY loaded)
    // In dark mode designed mail is turned dark unless the person switched
    // this sender back to their light design, which is remembered.
    Q_PROPERTY(bool lightSheet READ lightSheet WRITE setLightSheet NOTIFY lightSheetChanged)
    Q_PROPERTY(int remoteImages READ remoteImages NOTIFY loaded)
    Q_PROPERTY(int trackers READ trackers NOTIFY loaded)
    Q_PROPERTY(bool showPictures READ showPictures WRITE setShowPictures NOTIFY showPicturesChanged)
    // The sender or their domain is on the "always show pictures" list.
    Q_PROPERTY(bool picturesTrusted READ picturesTrusted NOTIFY showPicturesChanged)
    Q_PROPERTY(QString senderDomain READ senderDomain NOTIFY loaded)
    // List-Unsubscribe (RFC 2369), one click when the list offers RFC 8058.
    Q_PROPERTY(bool canUnsubscribe READ canUnsubscribe NOTIFY loaded)
    Q_PROPERTY(bool unsubscribed READ unsubscribed NOTIFY unsubscribedChanged)
    Q_PROPERTY(QVariantList attachments READ attachments NOTIFY loaded)
    // Small pictures of the attached photos, by attachment number, as they
    // are made after the message is up.
    Q_PROPERTY(QVariantMap thumbnails READ thumbnails NOTIFY thumbnailsChanged)
    Q_PROPERTY(QString plainText READ plainText NOTIFY loaded)
    // The event in an invitation, as iCalendar text; empty for other mail.
    Q_PROPERTY(QString calendarData READ calendarData NOTIFY loaded)
    // The sender asked for a read receipt and hasn't been answered yet.
    Q_PROPERTY(bool receiptRequested READ receiptRequested NOTIFY receiptChanged)
    // Why the message may not be from who it says, and a quieter line when
    // it is the first from its sender, which comes a moment after the
    // message as every folder is asked. Empty for nearly all mail.
    Q_PROPERTY(QString senderWarning READ senderWarning NOTIFY loaded)
    Q_PROPERTY(QString senderNote READ senderNote NOTIFY senderNoteChanged)
    // Signed or encrypted mail (crypt.h), empty for the rest: encrypted,
    // failure, signature, signer, signerAddress, fingerprint and partial.
    Q_PROPERTY(QVariantMap protection READ protection NOTIFY loaded)
    // The parts of a signed or encrypted message that weren't protected are
    // left out until this is set, which shows them alone and unverified.
    Q_PROPERTY(bool showUnprotected READ showUnprotected WRITE setShowUnprotected NOTIFY loaded)
    // The sender's public key came with the message.
    Q_PROPERTY(bool offersKey READ offersKey NOTIFY loaded)

public:
    explicit MessageView(QObject *parent = nullptr);
    ~MessageView() override;

    QString key() const
    {
        return m_key;
    }
    void setKey(const QString &key);
    bool loading() const
    {
        return m_loading;
    }
    QString shownKey() const
    {
        return m_shownKey;
    }
    bool ready() const
    {
        return m_ready;
    }
    bool slow() const
    {
        return m_slow;
    }
    bool quick() const
    {
        return m_quick;
    }
    bool picturesTrusted() const;
    bool lightSheet() const;
    void setLightSheet(bool light);
    QString senderDomain() const
    {
        return m_fromAddress.section(QLatin1Char('@'), 1).toLower();
    }
    bool canUnsubscribe() const
    {
        return !m_unsubscribeMail.isEmpty() || !m_unsubscribeWeb.isEmpty();
    }
    bool unsubscribed() const;
    QString error() const
    {
        return m_error;
    }
    QString subject() const
    {
        return m_subject;
    }
    QString fromName() const
    {
        return m_fromName;
    }
    QString fromAddress() const
    {
        return m_fromAddress;
    }
    QString to() const
    {
        return m_to;
    }
    QString cc() const
    {
        return m_cc;
    }
    QString date() const;
    QString accountName() const
    {
        return m_accountName;
    }
    QString html() const
    {
        return m_html;
    }
    bool paper() const
    {
        return m_paper;
    }
    int remoteImages() const
    {
        return m_remoteImages;
    }
    int trackers() const
    {
        return m_trackers;
    }
    bool showPictures() const
    {
        return m_showPictures;
    }
    void setShowPictures(bool show);
    QVariantList attachments() const
    {
        return m_attachments;
    }
    QString plainText() const
    {
        return m_plain;
    }
    QString calendarData() const
    {
        return m_calendar;
    }

    // An image the message carries itself (cid: or data:), for HtmlView.
    QImage inlineImage(const QString &src) const;
    // A picture written into the HTML itself.
    static QImage dataImage(const QString &src);
    // Whether a picture from the web looks like a tracker: so small or
    // hidden it can only be there to report the opening.
    bool isTracker(const QString &src) const
    {
        return m_trackerUrls.contains(src);
    }

    QVariantMap protection() const
    {
        return m_protection;
    }
    bool showUnprotected() const
    {
        return m_showUnprotected;
    }
    void setShowUnprotected(bool show);
    bool offersKey() const
    {
        return !m_offeredKey.isEmpty();
    }
    // The key itself, for KeyRing, which asks before keeping it.
    Q_INVOKABLE QByteArray offeredKey() const
    {
        return m_offeredKey;
    }
    // False while the message picked is still on its way, or if it couldn't be
    // fetched: nothing is known
    // of it yet, not even whether it is encrypted, and what is on screen may
    // be the one before.
    Q_INVOKABLE bool answerable() const
    {
        return m_error.isEmpty() && (!m_loading || (m_ready && m_shownKey == m_key));
    }
    // False for a draft that didn't open: carrying on from nothing would
    // replace it with nothing.
    Q_INVOKABLE bool editable() const
    {
        return m_ready && m_protection.value(QStringLiteral("failure")).toString().isEmpty();
    }
    bool isEncrypted() const
    {
        return m_protection.value(QStringLiteral("encrypted")).toBool();
    }
    // Whether what is in it stays off the disk: it was encrypted, or came
    // attached to a message that was.
    bool isSecret() const;
    // For loading a message nobody is looking at: an encrypted one stays
    // closed, so no passphrase is ever asked for behind someone's back.
    Q_INVOKABLE void setUnattended()
    {
        m_unattended = true;
    }

    // Loads the message again, after it failed.
    Q_INVOKABLE void reload();
    // Pictures from this sender (or anyone at their domain) show without
    // asking from now on, or ask again.
    Q_INVOKABLE void trustPictures(bool wholeDomain);
    Q_INVOKABLE void distrustPictures();
    // Takes the person off the list: a one-click request (RFC 8058) when
    // the list offers it, else an email to its unsubscribe address. When
    // neither can be done here, unsubscribeFinished hands back the web page.
    Q_INVOKABLE void unsubscribe();

    QVariantMap thumbnails() const { return m_thumbnails; }

    Q_INVOKABLE void openAttachment(int index);
    // The attachment as a file for the preview, gone when Mail closes.
    Q_INVOKABLE QUrl previewFile(int index) const;
    Q_INVOKABLE void saveAttachment(int index);
    Q_INVOKABLE void saveAllAttachments();
    // To, Cc, subject and the quoted text for a reply ("reply", "replyAll")
    // or a forward ("forward").
    Q_INVOKABLE QVariantMap replyData(const QString &mode) const;
    // A message in Drafts as the composer carries it on: every field, the
    // words with their pictures, the attachments, and which draft it
    // replaces when saved or sent.
    Q_INVOKABLE QVariantMap draftData() const;
    // The message body can't be selected (litehtml draws it), so its text
    // and links are copied whole.
    Q_INVOKABLE void copyText() const;
    bool receiptRequested() const
    {
        return !m_receiptTo.isEmpty() && !m_receiptAnswered;
    }
    // Outlook's prompt: send the receipt, or don't. Either way the message
    // is marked ($MDNSent, as other mail apps mark it) so it isn't asked
    // again here or in them.
    Q_INVOKABLE void answerReceipt(bool send);
    QString senderWarning() const
    {
        return SenderCheck::warning(m_sender);
    }
    QString senderNote() const;
    Q_INVOKABLE static void copyToClipboard(const QString &text);
    // The same for words from this message: a decrypted one's are kept out
    // of the clipboard history, which is a file.
    void copyWords(const QString &text, bool selection = false) const;

    static QString plainToHtml(const QString &text);

Q_SIGNALS:
    void keyChanged();
    void loaded();
    void loadingChanged();
    void showPicturesChanged();
    void lightSheetChanged();
    void unsubscribedChanged();
    void unsubscribeFinished(bool done, const QString &openUrl);
    void attachmentSaved(const QString &path);
    void thumbnailsChanged();
    void receiptChanged();
    void senderNoteChanged();

private:
    void askAboutSender();
    QVariantList attachedFiles() const;
    QString carriedHtml() const;
    QString quotable() const;
    struct Attachment {
        QString name;
        QString mimeType;
        QByteArray data;
    };

    void load();
    void showListHeader();
    void makeThumbnails();
    void clearContent();
    void setLoading(bool loading);
    bool unsubscribeByMail();
    QString ownAddress(const QString &accountId) const;
    QString writeAttachment(int index, const QString &dir) const;

    QString m_key;
    QString m_shownKey;
    bool m_loading = false;
    bool m_ready = false;
    // The message being loaded is encrypted, and is being opened.
    bool m_opening = false;
    void showOpening();
    bool m_slow = false;
    bool m_quick = false;
    qint64 m_shownAt = 0;
    QTimer m_debounce;
    QTimer m_slowTimer;
    QString m_unsubscribeMail;
    QString m_unsubscribeWeb;
    bool m_oneClick = false;
    QNetworkAccessManager *m_network = nullptr;
    QString m_error;
    QString m_subject;
    QString m_fromName;
    QString m_fromAddress;
    QString m_replyTo;
    QString m_to;
    QString m_cc;
    QString m_toAddresses;
    QString m_ccAddresses;
    QString m_messageId;
    QString m_references;
    QString m_bccAddresses;
    QString m_inReplyTo;
    QString m_importance;
    QDateTime m_date;
    QString m_receiptTo;
    bool m_receiptAnswered = false;
    SenderCheck::Facts m_sender;
    bool m_stranger = false;
    std::shared_ptr<std::atomic_bool> m_stopAsking;
    QVariantMap m_protection;
    bool m_showUnprotected = false;
    bool m_unattended = false;
    QByteArray m_offeredKey;
    // The subject anyone can read, for what is sent unencrypted.
    QString m_outerSubject;
    // How an encrypted draft was to be sent.
    QString m_draftState;
    std::shared_ptr<Crypt::Stop> m_stop;
    QString m_accountName;
    QString m_html;
    QString m_plain;
    QString m_calendar;
    bool m_paper = false;
    int m_remoteImages = 0;
    int m_trackers = 0;
    bool m_showPictures = false;
    QVariantList m_attachments;
    QVariantMap m_thumbnails;
    QList<Attachment> m_attachmentData;
    QHash<QString, QByteArray> m_inline;
    // The same pictures decoded, by the address the HTML gives them.
    QHash<QString, QImage> m_inlineImages;
    QSet<QString> m_trackerUrls;
    int m_generation = 0;
};
