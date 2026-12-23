#pragma once

#include <QCoreApplication>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>

#include <camel/camel.h>

class MailEngine;

// What a message's headers say about whether it is from who it says. The
// words over the message come from here; false alarms teach people to look
// past them, so anything ordinary mail does is let through.
class SenderCheck
{
    Q_DECLARE_TR_FUNCTIONS(SenderCheck)

public:
    struct Facts {
        QString name;
        QString address;
        // Set only when answers would go to someone else's site.
        QString replyTo;
        // The receiving server found that the sender's domain doesn't stand
        // behind the message.
        bool unproven = false;
        // From a mailing list, a newsletter or a machine.
        bool list = false;
        bool bulk = false;
    };
    // On a worker thread, from the message itself.
    static Facts read(CamelMimeMessage *message);
    // The notice over the message, or nothing.
    static QString warning(const Facts &facts);
    // The quiet line for someone never heard from before.
    static QString note(const Facts &facts);

    // Asks what is on this PC whether the sender of a message was ever heard
    // from or written to, in the background, and calls stranger only if not.
    // Setting the flag it returns stops it.
    static std::shared_ptr<std::atomic_bool> ifStranger(MailEngine *engine, const QString &key, const Facts &facts, std::function<void()> stranger);
    static bool isContact(const QString &address);
};
