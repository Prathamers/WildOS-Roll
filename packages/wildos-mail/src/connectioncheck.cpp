#include "connectioncheck.h"

#include <QByteArray>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QStringList>

#include "mailaddress.h"
#include "mailengine.h"

Q_LOGGING_CATEGORY(checkLog, "wildos.mail.check", QtInfoMsg)

namespace ConnectionCheck
{
namespace
{
struct Progress {
    bool lookedUp = false;
    GTlsCertificateFlags certificate = GTlsCertificateFlags(0);
};

gboolean noteCertificate(GTlsConnection *, GTlsCertificate *, GTlsCertificateFlags errors, gpointer data)
{
    static_cast<Progress *>(data)->certificate = errors;
    return FALSE;
}

void watch(GSocketClient *, GSocketClientEvent event, GSocketConnectable *, GIOStream *stream, gpointer data)
{
    if (event == G_SOCKET_CLIENT_RESOLVED) {
        static_cast<Progress *>(data)->lookedUp = true;
    } else if (event == G_SOCKET_CLIENT_TLS_HANDSHAKING) {
        g_signal_connect(stream, "accept-certificate", G_CALLBACK(noteCertificate), data);
    }
}

Problem fromCertificate(GTlsCertificateFlags errors)
{
    // Out of date first: a PC whose clock is wrong finds every certificate so.
    if (errors & (G_TLS_CERTIFICATE_EXPIRED | G_TLS_CERTIFICATE_NOT_ACTIVATED)) {
        return Problem::CertificateDate;
    }
    if (errors & G_TLS_CERTIFICATE_BAD_IDENTITY) {
        return Problem::CertificateName;
    }
    return errors ? Problem::CertificateUnknown : Problem::None;
}

Problem fromError(const GError *error, const Progress &progress)
{
    qCInfo(checkLog) << g_quark_to_string(error->domain) << error->code << error->message;
    if (const Problem p = fromCertificate(progress.certificate); p != Problem::None) {
        return p;
    }
    if (error->domain == G_RESOLVER_ERROR) {
        return error->code == G_RESOLVER_ERROR_NOT_FOUND ? Problem::NoSuchName : Problem::LookupFailed;
    }
    if (!progress.lookedUp && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_HOST_NOT_FOUND)) {
        return Problem::LookupFailed;
    }
    if (error->domain == G_TLS_ERROR) {
        return Problem::NotSecure;
    }
    if (error->domain != G_IO_ERROR) {
        return Problem::Other;
    }
    switch (error->code) {
    case G_IO_ERROR_HOST_NOT_FOUND:
        return Problem::NoSuchName;
    case G_IO_ERROR_CONNECTION_REFUSED:
        return Problem::Refused;
    case G_IO_ERROR_TIMED_OUT:
        return Problem::NoAnswer;
    case G_IO_ERROR_HOST_UNREACHABLE:
    case G_IO_ERROR_NETWORK_UNREACHABLE:
        return Problem::Unreachable;
    case G_IO_ERROR_CONNECTION_CLOSED:
        return Problem::Closed;
    default:
        return Problem::Other;
    }
}

// One line from the server, without its line ending. False with `error` set,
// or without when the server hung up.
bool readLine(GDataInputStream *in, QByteArray *line, GCancellable *cancellable, GError **error)
{
    gsize length = 0;
    gchar *text = g_data_input_stream_read_line(in, &length, cancellable, error);
    if (!text) {
        return false;
    }
    *line = QByteArray(text, qsizetype(length));
    g_free(text);
    return true;
}

bool send(GIOStream *stream, const QByteArray &command, GCancellable *cancellable)
{
    return g_output_stream_write_all(g_io_stream_get_output_stream(stream), command.constData(), gsize(command.size()), nullptr, cancellable, nullptr);
}

// Asks for STARTTLS and makes the connection secure, as Camel would.
Problem startTls(const Server &server, GSocketConnection *connection, GDataInputStream *in, GCancellable *cancellable)
{
    GIOStream *stream = G_IO_STREAM(connection);
    QByteArray line;
    if (server.outgoing) {
        if (!send(stream, "EHLO [127.0.0.1]\r\n", cancellable)) {
            return Problem::Closed;
        }
        do {
            if (!readLine(in, &line, cancellable, nullptr)) {
                return Problem::Closed;
            }
        } while (line.startsWith("250-"));
        if (!send(stream, "STARTTLS\r\n", cancellable) || !readLine(in, &line, cancellable, nullptr)) {
            return Problem::Closed;
        }
        if (!line.startsWith("220")) {
            return Problem::NoStartTls;
        }
    } else {
        if (!send(stream, "a1 STARTTLS\r\n", cancellable)) {
            return Problem::Closed;
        }
        do {
            if (!readLine(in, &line, cancellable, nullptr)) {
                return Problem::Closed;
            }
        } while (line.startsWith("* "));
        if (!line.toUpper().startsWith("A1 OK")) {
            return Problem::NoStartTls;
        }
    }
    GSocketConnectable *identity = mailAddressNew(server.host, server.port);
    GError *error = nullptr;
    Progress progress{true};
    Problem problem = Problem::None;
    GIOStream *secure = g_tls_client_connection_new(stream, identity, &error);
    if (secure) {
        g_signal_connect(secure, "accept-certificate", G_CALLBACK(noteCertificate), &progress);
        g_tls_connection_handshake(G_TLS_CONNECTION(secure), cancellable, &error);
    }
    if (error) {
        problem = fromError(error, progress);
        g_error_free(error);
    }
    g_clear_object(&secure);
    g_object_unref(identity);
    return problem;
}

Problem readGreeting(const Server &server, GSocketConnection *connection, GCancellable *cancellable)
{
    GDataInputStream *in = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(connection)));
    g_filter_input_stream_set_close_base_stream(G_FILTER_INPUT_STREAM(in), FALSE);
    g_data_input_stream_set_newline_type(in, G_DATA_STREAM_NEWLINE_TYPE_ANY);
    QByteArray line;
    GError *error = nullptr;
    Problem problem = Problem::None;
    if (!readLine(in, &line, cancellable, &error)) {
        problem = !error ? Problem::Closed : g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) ? Problem::Silent : fromError(error, Progress{true});
        g_clear_error(&error);
    } else if (line.startsWith("+OK")) {
        problem = Problem::Pop3;
    } else if (server.outgoing) {
        // A code of its own (554, 421) is an outgoing server that won't have
        // this PC just now; Camel reports that.
        while (line.size() > 3 && line.at(3) == '-' && readLine(in, &line, cancellable, nullptr)) { }
        static const QRegularExpression code(QStringLiteral("^[245]\\d\\d( |$)"));
        problem = code.match(QString::fromLatin1(line)).hasMatch() ? Problem::None : Problem::OtherServer;
    } else if (!line.startsWith("* ")) {
        problem = Problem::OtherServer;
    }
    if (problem == Problem::None && server.security == QLatin1String("starttls")) {
        problem = startTls(server, connection, in, cancellable);
    }
    g_object_unref(in);
    return problem;
}
}

Problem probe(const Server &server, GCancellable *cancellable, int seconds)
{
    Progress progress;
    GSocketClient *client = g_socket_client_new();
    g_socket_client_set_timeout(client, guint(seconds));
    if (server.security == QLatin1String("ssl")) {
        g_socket_client_set_tls(client, TRUE);
    }
    g_signal_connect(client, "event", G_CALLBACK(watch), &progress);
    GSocketConnectable *address = mailAddressNew(server.host, server.port);
    GError *error = nullptr;
    GSocketConnection *connection = g_socket_client_connect(client, address, cancellable, &error);
    Problem problem = Problem::None;
    if (connection) {
        problem = readGreeting(server, connection, cancellable);
        g_io_stream_close(G_IO_STREAM(connection), nullptr, nullptr);
        g_object_unref(connection);
    } else {
        problem = fromError(error, progress);
        g_clear_error(&error);
    }
    g_object_unref(address);
    g_object_unref(client);
    return cancellable && g_cancellable_is_cancelled(cancellable) ? Problem::NoAnswer : problem;
}

QString describe(Problem problem, const Server &server)
{
    const QString &host = server.host;
    const int port = server.port;
    switch (problem) {
    case Problem::NoSuchName:
        return MailEngine::tr("There is no server called %1. Check the spelling.").arg(host);
    case Problem::LookupFailed:
        return MailEngine::tr("Couldn't look up %1. Check that this PC is online.").arg(host);
    case Problem::Refused:
        return MailEngine::tr("%1 refused the connection on port %2. Check the port.").arg(host).arg(port);
    case Problem::NoAnswer:
        return MailEngine::tr("%1 didn't answer on port %2. Check the port, and that your network or VPN doesn't block it.").arg(host).arg(port);
    case Problem::Unreachable:
        return MailEngine::tr("Couldn't get through to %1 on port %2. Check that this PC is online.").arg(host).arg(port);
    case Problem::CertificateDate:
        return MailEngine::tr("The security certificate of %1 is out of date, so Mail didn't connect. Check that this PC's date and time are right.").arg(host);
    case Problem::CertificateName:
        return MailEngine::tr("The security certificate of %1 is for a different server name, so Mail didn't connect. Check the server name.").arg(host);
    case Problem::CertificateUnknown:
        return MailEngine::tr("This PC doesn't trust the security certificate of %1, so Mail didn't connect.").arg(host);
    case Problem::NotSecure:
        return MailEngine::tr("Mail couldn't make a secure connection to %1 on port %2. Check the port and the security setting.").arg(host).arg(port);
    case Problem::NoStartTls:
        return MailEngine::tr("%1 doesn't offer STARTTLS on port %2. Choose SSL/TLS, or another port.").arg(host).arg(port);
    case Problem::Silent:
        return MailEngine::tr("%1 took the connection on port %2 but said nothing. Check the port and the security setting.").arg(host).arg(port);
    case Problem::Pop3:
        return MailEngine::tr("%1 is a POP3 server. Mail works with IMAP, so it needs your email provider's IMAP server instead.").arg(host);
    case Problem::OtherServer:
        return (server.outgoing ? MailEngine::tr("%1 on port %2 isn't an outgoing mail server (SMTP). Check the server name and the port.")
                                : MailEngine::tr("%1 on port %2 isn't an incoming mail server (IMAP). Check the server name and the port."))
            .arg(host)
            .arg(port);
    case Problem::Closed:
        return MailEngine::tr("%1 closed the connection on port %2. Try again in a moment.").arg(host).arg(port);
    case Problem::None:
    case Problem::Other:
        break;
    }
    return {};
}

Server imapInstead(const Server &pop3, GCancellable *cancellable)
{
    static const QRegularExpression pop(QStringLiteral("^pop(3|3s|s)?\\."), QRegularExpression::CaseInsensitiveOption);
    QStringList hosts;
    if (pop.match(pop3.host).hasMatch()) {
        hosts << QString(pop3.host).replace(pop, QStringLiteral("imap."));
    }
    hosts << pop3.host;
    for (const QString &host : std::as_const(hosts)) {
        const Server imap{host, 993, QStringLiteral("ssl"), false};
        if (probe(imap, cancellable, 5) == Problem::None) {
            return imap;
        }
    }
    return {};
}
}
