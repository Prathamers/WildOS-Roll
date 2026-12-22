#include "clipboardcore.h"
#include "filethumbs.h"
#include "linkedclipboard.h"
#include "panelapp.h"
#include "secretwiper.h"

#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>

ClipboardCore::ClipboardCore(QObject *parent)
    : QObject(parent)
    , m_panel(new PanelApp(this))
    , m_wiper(new SecretWiper(this))
    , m_linked(new LinkedClipboard(m_wiper, this))
{
}

ClipboardCore::~ClipboardCore()
{
    // The windows go before the objects their bindings read.
    delete m_root;
    delete m_context;
}

bool ClipboardCore::load(QQmlEngine *engine)
{
    // Its own context, so PanelApp means this panel even in an engine
    // other parts share.
    m_context = new QQmlContext(engine->rootContext());
    m_context->setContextProperty(QStringLiteral("PanelApp"), m_panel);
    // Inside wildos-session, the host shows this part's windows under its
    // own app id by this name.
    m_context->setContextProperty(QStringLiteral("wildosPart"), QStringLiteral("clipboard"));
    // The engine owns it, and drops the one before when it is given another.
    engine->addImageProvider(QStringLiteral("clipboardfile"), new FileThumbs);
    QQmlComponent component(engine);
    component.loadFromModule("WildOS.Clipboard", "Main");
    m_root = component.create(m_context);
    if (!m_root) {
        qWarning().noquote() << component.errorString();
        return false;
    }
    return true;
}

PanelApp *ClipboardCore::panel() const
{
    return m_panel;
}
