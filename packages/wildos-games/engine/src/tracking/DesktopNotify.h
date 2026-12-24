#pragma once

#include <QString>

// A desktop notification through notify-send, which the recorder can use too: it links no
// D-Bus module. Does nothing without a title or without notify-send.
namespace DesktopNotify {
void send(const QString& title, const QString& body = {}, const QString& image = {});
} // namespace DesktopNotify
