#pragma once

#include <QFile>
#include <QList>
#include <QString>
#include <QStringList>

// What Settings' keyboard page and wildos-access share about typing methods
// (see keyboard.h): where the list is kept and what each method needs.
namespace TypingMethods
{
// In kxkbrc's [Layout], beside LayoutList: one entry per layout, empty for
// a plain one. KDE's keyboard module leaves keys it doesn't know alone.
inline const char *configKey()
{
    return "WildOSInputMethods";
}

// Every typing method Wild OS offers, in the order Settings lists them.
// The keys are US English for all of them: Fcitx turns what is typed into
// the language's own script.
//   id        what kxkbrc keeps (WildOSInputMethods)
//   engine    the Fcitx 5 input method that types it
//   download  what settings-input-method installs for it
//   language  ISO code: the indicator's short name and the shell's label
struct Method {
    const char *id;
    const char *engine;
    const char *download;
    const char *language;
};

inline const QList<Method> &all()
{
    static const QList<Method> list = {
        // Lotus types straight into the app, with no underlined word
        // waiting to be finished, which is what Vietnamese typists on
        // Windows know.
        {"telex", "lotus", "lotus", "vi"},
        {"vni", "lotus", "lotus", "vi"},
        // Simplified Chinese with Pinyin, as Microsoft Pinyin does.
        {"pinyin", "pinyin", "chinese", "zh"},
        // Traditional Chinese with Zhuyin (Bopomofo), as in Taiwan.
        {"zhuyin", "chewing", "chewing", "zh"},
        // Mozc, the open source Google Japanese Input.
        {"japanese", "mozc", "mozc", "ja"},
        {"korean", "hangul", "hangul", "ko"},
        // Avro Phonetic, how most of Bangladesh types Bangla: a word typed
        // in English letters as it sounds.
        {"bangla-avro", "openbangla", "openbangla", "bn"},
        // The same for Hindi and Marathi through Varnam, with Wild OS's own
        // word lists (wildos-phonetic).
        {"hindi", "hi", "phonetic", "hi"},
        {"marathi", "mr", "phonetic", "mr"},
        // Exact ITRANS spelling, with no suggestions, through m17n.
        {"tamil", "m17n_ta_itrans", "m17n", "ta"},
        {"telugu", "m17n_te_itrans", "m17n", "te"},
    };
    return list;
}

inline const Method *find(const QString &method)
{
    for (const Method &m : all()) {
        if (method == QLatin1String(m.id)) {
            return &m;
        }
    }
    return nullptr;
}

// Varnam's engines are named after their language alone.
inline bool isPhonetic(const QString &engine)
{
    return engine == QLatin1String("hi") || engine == QLatin1String("mr");
}

// The words a person starts out with, which wildos-phonetic installs.
inline QString startingWords(const QString &engine)
{
    return QStringLiteral("/usr/share/wildos/phonetic/") + engine + QStringLiteral(".learnings");
}

// The Fcitx addon an engine comes in: m17n carries a whole family.
inline QString addonOf(const QString &engine)
{
    if (isPhonetic(engine)) {
        return QStringLiteral("varnamfcitx");
    }
    return engine.startsWith(QLatin1String("m17n_")) ? QStringLiteral("m17n") : engine;
}

inline bool installed(const QString &engine)
{
    return !engine.isEmpty() && QFile::exists(QStringLiteral("/usr/share/fcitx5/addon/") + addonOf(engine) + QStringLiteral(".conf"))
        && (!isPhonetic(engine) || QFile::exists(startingWords(engine)));
}

// Everything the download brings. Lotus comes with Fcitx's GTK 3 module,
// which Electron apps on XWayland type through; removing a hand-made Fcitx
// setup can take the module away and leave Lotus, so the download is
// offered again until both are there.
inline bool complete(const QString &engine)
{
    return installed(engine) && QFile::exists(QStringLiteral("/usr/lib/x86_64-linux-gnu/gtk-3.0/3.0.0/immodules/im-fcitx5.so"));
}

// The Fcitx 5 engine a method types with.
inline QString engine(const QString &method)
{
    const Method *m = find(method);
    return m ? QString::fromLatin1(m->engine) : QString();
}

// What settings-input-method installs for a method.
inline QString download(const QString &method)
{
    const Method *m = find(method);
    return m ? QString::fromLatin1(m->download) : QString();
}

inline QString language(const QString &method)
{
    const Method *m = find(method);
    return m ? QString::fromLatin1(m->language) : QString();
}

// What Wild OS used for a method before the engine it uses now.
inline QString olderEngine(const QString &engine)
{
    if (engine == QLatin1String("lotus")) {
        return QStringLiteral("bamboo");
    }
    return isPhonetic(engine) ? QStringLiteral("m17n_%1_itrans").arg(engine) : QString();
}

// The engine a method runs on here, or the older one on a PC that has not
// downloaded the new one yet, so typing keeps working until it has.
inline QString engineInUse(const QString &method)
{
    const QString wanted = engine(method);
    if (wanted.isEmpty() || installed(wanted)) {
        return wanted;
    }
    const QString older = olderEngine(wanted);
    return installed(older) ? older : QString();
}

// Engines Wild OS sets up itself. Fcitx running any other one was set up by
// the person using it, and is left alone.
inline bool ours(const QString &engine)
{
    for (const Method &m : all()) {
        const QString current = QString::fromLatin1(m.engine);
        if (engine == current || (!engine.isEmpty() && engine == olderEngine(current))) {
            return true;
        }
    }
    return false;
}

// Lotus and Bamboo type both Vietnamese methods and are told which in
// their own settings; every other engine types one.
inline bool hasMethodSetting(const QString &engine)
{
    return engine == QLatin1String("lotus") || engine == QLatin1String("bamboo");
}

// The name Lotus and Bamboo both give the method, in their own settings.
inline QString methodName(const QString &method)
{
    return method == QLatin1String("vni") ? QStringLiteral("VNI") : QStringLiteral("Telex");
}

// The launcher KWin takes as its input method, as kcm_virtualkeyboard
// writes it.
inline QString fcitxDesktopFile()
{
    return QStringLiteral("/usr/share/applications/org.fcitx.Fcitx5.desktop");
}

// Settings says on this when the typing methods in the list change, so
// wildos-access hands KWin to Fcitx or back without waiting for a restart.
inline QString signalPath()
{
    return QStringLiteral("/org/wildos/TypingMethods");
}

inline QString signalInterface()
{
    return QStringLiteral("org.wildos.TypingMethods");
}
}
