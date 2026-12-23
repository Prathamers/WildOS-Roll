#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// The part of a host name one owner registered: shop.co.uk for
// www.shop.co.uk, from the public suffix list libsoup keeps for cookies.
// Names the list doesn't know (an office's own .lan) give their last two
// parts; an IP address gives itself.
QString siteOf(const QString &host);

// Looks at a link before the person is asked whether to open it.
class LinkCheck : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    using QObject::QObject;

    // What is wrong with a link to url whose words in the message are text:
    //   kind   "" for an ordinary link, else "other" (the words are one
    //          site's address, the link goes to another), "number" (a bare
    //          IP address), "letters" (another alphabet's letters made to
    //          look like a name) or "user" (a name put before an @)
    //   shown  the site the words name, for "other"
    //   real   where it goes
    // Words that aren't an address never count: newsletters send every link
    // through their own counting service, and that is no reason to warn.
    Q_INVOKABLE static QVariantMap check(const QString &url, const QString &text);
};
