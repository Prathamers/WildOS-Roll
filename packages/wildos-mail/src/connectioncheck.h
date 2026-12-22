#pragma once

#include <QString>

#include <gio/gio.h>

// Tries a mail server without signing in, to tell someone what is wrong with
// its settings. Camel's own errors don't name the server or the port, and it
// waits without end for a server that speaks something other than IMAP: a
// POP3 server greets with "+OK", which Camel passes over, waiting for the "*"
// an IMAP server starts with while the server waits for it.
namespace ConnectionCheck
{
enum class Problem {
    None,
    NoSuchName,
    LookupFailed,
    Refused,
    NoAnswer,
    Unreachable,
    CertificateDate,
    CertificateName,
    CertificateUnknown,
    NotSecure,
    NoStartTls,
    Silent,
    Pop3,
    OtherServer,
    Closed,
    Other,
};

struct Server {
    QString host;
    int port = 0;
    // ssl, starttls or none
    QString security;
    // The outgoing server (SMTP) rather than the incoming one (IMAP).
    bool outgoing = false;
};

// Blocks, for `seconds` at most at each step; for a worker thread.
Problem probe(const Server &server, GCancellable *cancellable = nullptr, int seconds = 15);

// The problem in words, naming the server and port; empty for None and Other.
QString describe(Problem problem, const Server &server);

// The IMAP server that goes with a POP3 one (imap.example.com for
// pop3.example.com), or an empty host if there is none that answers.
Server imapInstead(const Server &pop3, GCancellable *cancellable = nullptr);
}
