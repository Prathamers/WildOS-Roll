#pragma once

#include <QString>

#include <gio/gio.h>

// A mail server's name and port for Camel to connect to. As GNetworkAddress,
// but the address that answers comes first: Camel connects to a server's
// addresses one after the other and gives each 90 seconds, so on a network
// whose IPv6 leads nowhere every server with an IPv6 address seemed dead.
// Returns a new reference; safe to share between threads.
GSocketConnectable *mailAddressNew(const QString &host, int port);
