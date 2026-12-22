#include "mailaddress.h"

#include <QElapsedTimer>
#include <QVarLengthArray>

#include <poll.h>

namespace
{
// How long an address gets before the next one is tried beside it, as
// browsers do (RFC 8305), and how long until none is taken to answer.
constexpr int stagger = 250;
constexpr int patience = 5000;

struct Attempt {
    GSocket *socket = nullptr;
    GSocketAddress *address = nullptr;
};

// The first address to take a connection, or null. Only finds out which it
// is; the connection made here is closed again.
GSocketAddress *firstToAnswer(GList *addresses, GCancellable *cancellable)
{
    QVarLengthArray<Attempt, 8> tries;
    GSocketAddress *winner = nullptr;
    QElapsedTimer clock;
    clock.start();
    qint64 nextAt = 0;
    GList *next = addresses;
    while (!winner && clock.elapsed() < patience && !g_cancellable_is_cancelled(cancellable) && (next || !tries.isEmpty())) {
        if (next && (tries.isEmpty() || clock.elapsed() >= nextAt)) {
            auto *address = G_SOCKET_ADDRESS(next->data);
            next = next->next;
            nextAt = clock.elapsed() + stagger;
            GSocket *socket = g_socket_new(g_socket_address_get_family(address), G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_TCP, nullptr);
            if (!socket) {
                continue;
            }
            g_socket_set_blocking(socket, FALSE);
            GError *error = nullptr;
            if (g_socket_connect(socket, address, nullptr, &error)) {
                winner = address;
                g_object_unref(socket);
            } else if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_PENDING)) {
                tries.append({socket, address});
            } else {
                g_object_unref(socket);
            }
            g_clear_error(&error);
            continue;
        }
        QVarLengthArray<pollfd, 8> waiting;
        for (const Attempt &t : std::as_const(tries)) {
            waiting.append({g_socket_get_fd(t.socket), POLLOUT, 0});
        }
        // Short enough to notice being cancelled.
        const qint64 until = next ? qMin<qint64>(nextAt, patience) : patience;
        poll(waiting.data(), nfds_t(waiting.size()), int(qBound(qint64(1), until - clock.elapsed(), qint64(200))));
        for (qsizetype i = waiting.size() - 1; i >= 0 && !winner; --i) {
            if (!waiting.at(i).revents) {
                continue;
            }
            if (g_socket_check_connect_result(tries.at(i).socket, nullptr)) {
                winner = tries.at(i).address;
            } else {
                g_object_unref(tries.at(i).socket);
                tries.remove(i);
                // No use waiting out the rest of its turn.
                nextAt = 0;
            }
        }
    }
    for (const Attempt &t : std::as_const(tries)) {
        g_object_unref(t.socket);
    }
    return winner;
}

struct MailAddresses {
    GSocketAddressEnumerator parent;
    GSocketConnectable *server;
    GList *left;
    gboolean looked;
};
struct MailAddressesClass {
    GSocketAddressEnumeratorClass parent_class;
};
G_DEFINE_TYPE(MailAddresses, mail_addresses, G_TYPE_SOCKET_ADDRESS_ENUMERATOR)

GSocketAddress *nextAddress(GSocketAddressEnumerator *enumerator, GCancellable *cancellable, GError **error)
{
    auto *self = reinterpret_cast<MailAddresses *>(enumerator);
    if (!self->looked) {
        self->looked = TRUE;
        GSocketAddressEnumerator *all = g_socket_connectable_enumerate(self->server);
        while (GSocketAddress *address = g_socket_address_enumerator_next(all, cancellable, self->left ? nullptr : error)) {
            self->left = g_list_append(self->left, address);
        }
        g_object_unref(all);
        if (self->left && self->left->next) {
            if (GSocketAddress *answers = firstToAnswer(self->left, cancellable)) {
                GList *link = g_list_find(self->left, answers);
                self->left = g_list_concat(link, g_list_remove_link(self->left, link));
            }
        }
    }
    if (!self->left) {
        return nullptr;
    }
    auto *address = G_SOCKET_ADDRESS(self->left->data);
    self->left = g_list_delete_link(self->left, self->left);
    return address;
}

// The network monitor asks this way, on the main thread.
void nextAddressAsync(GSocketAddressEnumerator *enumerator, GCancellable *cancellable, GAsyncReadyCallback callback, gpointer data)
{
    GTask *task = g_task_new(enumerator, cancellable, callback, data);
    g_task_run_in_thread(task, [](GTask *task, gpointer source, gpointer, GCancellable *cancellable) {
        GError *error = nullptr;
        GSocketAddress *address = nextAddress(G_SOCKET_ADDRESS_ENUMERATOR(source), cancellable, &error);
        if (error) {
            g_task_return_error(task, error);
        } else {
            g_task_return_pointer(task, address, g_object_unref);
        }
    });
    g_object_unref(task);
}

GSocketAddress *nextAddressFinish(GSocketAddressEnumerator *, GAsyncResult *result, GError **error)
{
    return static_cast<GSocketAddress *>(g_task_propagate_pointer(G_TASK(result), error));
}

void mail_addresses_finalize(GObject *object)
{
    auto *self = reinterpret_cast<MailAddresses *>(object);
    g_list_free_full(self->left, g_object_unref);
    g_clear_object(&self->server);
    G_OBJECT_CLASS(mail_addresses_parent_class)->finalize(object);
}

void mail_addresses_class_init(MailAddressesClass *klass)
{
    G_OBJECT_CLASS(klass)->finalize = mail_addresses_finalize;
    klass->parent_class.next = nextAddress;
    klass->parent_class.next_async = nextAddressAsync;
    klass->parent_class.next_finish = nextAddressFinish;
}

void mail_addresses_init(MailAddresses *)
{
}

// A GNetworkAddress, because that is where TLS finds the name a certificate
// has to be for.
struct MailAddress {
    GNetworkAddress parent;
};
struct MailAddressClass {
    GNetworkAddressClass parent_class;
};
void mail_address_connectable(GSocketConnectableIface *iface);
G_DEFINE_TYPE_WITH_CODE(MailAddress, mail_address, G_TYPE_NETWORK_ADDRESS, G_IMPLEMENT_INTERFACE(G_TYPE_SOCKET_CONNECTABLE, mail_address_connectable))

GSocketAddressEnumerator *enumerateAddresses(GSocketConnectable *connectable)
{
    auto *address = G_NETWORK_ADDRESS(connectable);
    auto *all = reinterpret_cast<MailAddresses *>(g_object_new(mail_addresses_get_type(), nullptr));
    // A fresh one each time: it remembers what it looked up and is not made
    // for several threads.
    all->server = g_network_address_new(g_network_address_get_hostname(address), g_network_address_get_port(address));
    return G_SOCKET_ADDRESS_ENUMERATOR(all);
}

void mail_address_connectable(GSocketConnectableIface *iface)
{
    iface->enumerate = enumerateAddresses;
}

void mail_address_class_init(MailAddressClass *)
{
}

void mail_address_init(MailAddress *)
{
}
}

GSocketConnectable *mailAddressNew(const QString &host, int port)
{
    const QByteArray name = host.toUtf8();
    gchar *ascii = g_hostname_to_ascii(name.constData());
    auto *address = G_SOCKET_CONNECTABLE(g_object_new(mail_address_get_type(), "hostname", ascii ? ascii : name.constData(), "port", guint(port), nullptr));
    g_free(ascii);
    return address;
}
