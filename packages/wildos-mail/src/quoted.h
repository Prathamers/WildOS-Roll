#pragma once

#include <QRegularExpression>
#include <QString>

// The message being answered, as it sits under a reply: a line, who it was
// from, and the message with its own formatting. The ids are Outlook's, which
// Outlook, Gmail and others know a quoted message by; a draft is split at
// them again when it is opened.
namespace Quoted
{
inline constexpr QLatin1String mark("<div id=\"appendonsend\"></div>");

// A whole document made into something that can go inside another: its style
// sheets, then what its body holds in a box with the body's own look.
inline QString inner(const QString &html)
{
    constexpr auto options = QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption;
    static const QRegularExpression style(QStringLiteral(R"(<style\b[^>]*>.*?</style\s*>)"), options);
    static const QRegularExpression head(QStringLiteral(R"(<head\b[^>]*>.*?</head\s*>)"), options);
    static const QRegularExpression title(QStringLiteral(R"(<title\b[^>]*>.*?</title\s*>)"), options);
    static const QRegularExpression wrapper(QStringLiteral(R"(<!doctype[^>]*>|</?(?:html|head|body)\b[^>]*>)"), options);
    static const QRegularExpression body(QStringLiteral(R"(<body\b([^>]*)>)"), options);
    static const QRegularExpression look(QStringLiteral(R"(\bstyle\s*=\s*("[^"]*"|'[^']*'))"), options);
    QString sheets;
    for (auto it = style.globalMatch(html); it.hasNext();) {
        sheets += it.next().captured(0);
    }
    const auto b = body.match(html);
    const QString own = b.hasMatch() ? look.match(b.captured(1)).captured(1) : QString();
    QString rest = html;
    rest.remove(style);
    rest.remove(head);
    rest.remove(title);
    rest.remove(wrapper);
    return sheets + (own.isEmpty() ? QStringLiteral("<div>") : QStringLiteral("<div style=%1>").arg(own)) + rest + QStringLiteral("</div>");
}

inline QString frame(const QString &header, const QString &html)
{
    return mark + QStringLiteral("<hr style=\"width:98%\"><div id=\"divRplyFwdMsg\" dir=\"ltr\" style=\"font-family:'Albert Sans','Segoe UI',Arial,sans-serif;font-size:11pt\">")
        + header + QStringLiteral("<br>&nbsp;</div>") + inner(html);
}

// Where the quoted message starts in a draft that kept it apart, or -1.
inline qsizetype startIn(const QString &html)
{
    static const QRegularExpression re(QStringLiteral(R"(<div\b[^>]*\bid\s*=\s*["']?appendonsend\b[^>]*>)"), QRegularExpression::CaseInsensitiveOption);
    return re.match(html).capturedStart();
}
}
