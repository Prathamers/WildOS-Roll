#pragma once

#include <QString>

// The few lines of a report that say most, for the issue's own text: people
// often submit without dragging the zip in, and then this is all there is.
namespace Summary
{
// Built only from text the redactor has been over. Empty sections are left
// out, and the whole is at most `budget` characters.
QString details(const QString &about, const QString &crash, const QString &logs, int budget);
}
