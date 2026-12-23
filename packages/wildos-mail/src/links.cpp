#include "links.h"

#include <QHostAddress>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>

#include <libsoup/soup.h>

namespace
{
// The site as the public suffix list has it, or empty when the name doesn't
// end the way real ones do.
QString listedSite(const QString &host)
{
    return QString::fromUtf8(soup_tld_get_base_domain(host.toUtf8().constData(), nullptr));
}

QUrl webUrl(QString address)
{
    // Browsers open https:/name and https:name as https://name; QUrl sees
    // no host in them at all.
    static const QRegularExpression slashes(QStringLiteral("^\\s*(https?):/*"), QRegularExpression::CaseInsensitiveOption);
    address.replace(slashes, QStringLiteral("\\1://"));
    return QUrl(address);
}

// Company mail filters rewrite every link to pass through their own check,
// and Gmail through Google's. Where it goes is then inside the address.
QUrl unwrapped(const QUrl &url)
{
    const QString host = url.host().toLower();
    QString inner;
    if (host.endsWith(QLatin1String(".safelinks.protection.outlook.com"))) {
        inner = QUrlQuery(url).queryItemValue(QStringLiteral("url"), QUrl::FullyDecoded);
    } else if (host == QLatin1String("www.google.com") && url.path() == QLatin1String("/url")) {
        const QUrlQuery query(url);
        inner = query.queryItemValue(query.hasQueryItem(QStringLiteral("q")) ? QStringLiteral("q") : QStringLiteral("url"), QUrl::FullyDecoded);
    } else if (host == QLatin1String("urldefense.com") && url.path().startsWith(QLatin1String("/v3/__"))) {
        inner = url.toString().section(QStringLiteral("/v3/__"), 1).section(QStringLiteral("__;"), 0, 0);
    }
    const QUrl real = webUrl(inner);
    return real.host().isEmpty() ? url : real;
}

QString hostOf(const QUrl &url)
{
    QString host = QUrl::fromAce(url.host(QUrl::FullyEncoded).toLatin1(), QUrl::IgnoreIDNWhitelist).toLower();
    if (host.isEmpty()) {
        host = url.host().toLower();
    }
    while (host.endsWith(QLatin1Char('.'))) {
        host.chop(1);
    }
    return host;
}

// Letters of another alphabet passing for ordinary ones. Names written
// honestly in one alphabet, or in ordinary letters with accents, are fine.
bool disguised(const QString &host)
{
    // The Cyrillic and Greek letters that look like a Latin one.
    static const QString twins = QStringLiteral("асԁеһіјӏорԛԍѕѵԝхуүαικνορτυχ");
    // Latin letters easily missed as something else.
    static const QString sly = QStringLiteral("ıɑɡɩǀʟ");
    const QString ending = host.section(QLatin1Char('.'), -1);
    const bool plainEnding = std::all_of(ending.cbegin(), ending.cend(), [](QChar c) {
        return c.unicode() < 0x80;
    });
    for (const QString &label : host.split(QLatin1Char('.'))) {
        bool latin = false;
        bool eastAsian = false;
        bool allTwins = true;
        QSet<QChar::Script> others;
        for (const QChar c : label) {
            if (!c.isLetter()) {
                continue;
            }
            switch (c.script()) {
            case QChar::Script_Latin:
                latin = true;
                // A dot under a letter hides in a link's underline. It
                // belongs in Vietnamese names.
                if (sly.contains(c) || (ending != QLatin1String("vn") && QString(c).normalized(QString::NormalizationForm_D).contains(QChar(0x323)))) {
                    return true;
                }
                break;
            case QChar::Script_Han:
            case QChar::Script_Hiragana:
            case QChar::Script_Katakana:
            case QChar::Script_Hangul:
            case QChar::Script_Bopomofo:
                eastAsian = true;
                break;
            case QChar::Script_Common:
            case QChar::Script_Inherited:
                break;
            default:
                others.insert(c.script());
                allTwins = allTwins && twins.contains(c);
            }
        }
        // Chinese, Japanese and Korean names mix with Latin letters.
        if (others.size() > 1 || (!others.isEmpty() && (latin || eastAsian))) {
            return true;
        }
        if (!others.isEmpty() && allTwins && plainEnding) {
            return true;
        }
    }
    return false;
}

// The host a link's words name when they are an address and nothing else.
QString namedHost(const QString &text)
{
    QString words;
    for (const QChar c : text) {
        // Soft hyphens and zero-width spaces, which can't be seen.
        if (c.category() != QChar::Other_Format) {
            words += c;
        }
    }
    static const QRegularExpression around(QStringLiteral("^[\\s<(\\[\"'\\x{2018}\\x{201c}]+|[\\s>)\\]\"'\\x{2019}\\x{201d}.,:;!?\\x{2026}]+$"));
    words.remove(around);
    static const QRegularExpression space(QStringLiteral("\\s"));
    if (words.isEmpty() || words.contains(space)) {
        return {};
    }
    static const QRegularExpression scheme(QStringLiteral("^https?:/"), QRegularExpression::CaseInsensitiveOption);
    if (scheme.match(words).hasMatch()) {
        const QString host = hostOf(webUrl(words));
        return listedSite(host).isEmpty() ? QString() : host;
    }
    static const QRegularExpression name(QStringLiteral("^([\\w-]+(?:\\.[\\w-]+)+)(?::\\d+)?([/?#].*)?$"), QRegularExpression::UseUnicodePropertiesOption);
    const auto m = name.match(words);
    if (!m.hasMatch()) {
        return {};
    }
    const QString host = hostOf(QUrl(QStringLiteral("http://") + m.captured(1)));
    if (listedSite(host).isEmpty()) {
        return {};
    }
    // README.md and backup.zip are files, though both endings are also
    // real ones for sites.
    static const QSet<QString> files = {
        QStringLiteral("md"), QStringLiteral("rs"), QStringLiteral("sh"), QStringLiteral("py"), QStringLiteral("pl"), QStringLiteral("cc"),
        QStringLiteral("so"), QStringLiteral("ps"), QStringLiteral("mm"), QStringLiteral("zip"), QStringLiteral("mov"),
    };
    if (host.count(QLatin1Char('.')) == 1 && m.captured(2).isEmpty() && files.contains(host.section(QLatin1Char('.'), -1))) {
        return {};
    }
    return host;
}
}

QString siteOf(const QString &host)
{
    const QString name = host.toLower();
    if (!QHostAddress(name).isNull()) {
        return name;
    }
    const QString listed = listedSite(name);
    return listed.isEmpty() ? name.section(QLatin1Char('.'), -2) : listed;
}

QVariantMap LinkCheck::check(const QString &address, const QString &text)
{
    const auto found = [](const char *kind, const QString &real, const QString &shown = QString()) {
        return QVariantMap{{QStringLiteral("kind"), QString::fromLatin1(kind)}, {QStringLiteral("real"), real}, {QStringLiteral("shown"), shown}};
    };
    QUrl url = webUrl(address);
    if ((url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https")) || url.host().isEmpty()) {
        return found("", {});
    }
    url = unwrapped(url);
    const QString host = hostOf(url);
    const bool number = !QHostAddress(host).isNull();
    const bool letters = !number && disguised(host);
    // Written so that the letters give themselves away, as browsers do.
    const QString real = number ? host : letters ? url.host(QUrl::FullyEncoded).toLower() : siteOf(host);
    const QString named = namedHost(text);
    if (!named.isEmpty() && siteOf(named) != siteOf(host)) {
        return found("other", real, siteOf(named));
    }
    if (number) {
        return found("number", real);
    }
    if (letters) {
        return found("letters", real);
    }
    if (!url.userInfo().isEmpty()) {
        return found("user", real);
    }
    return found("", real);
}
