#pragma once

#include <QObject>

class LinkedClipboard;
class PanelApp;
class QQmlContext;
class QQmlEngine;
class SecretWiper;

// Everything the clipboard panel is, apart from the program around it:
// its history, the secret wiper, the clipboard shared with linked devices
// and the QML, created in whatever engine it is given. wildos-clipboard runs
// it on its own; wildos-session loads it as a part beside the other helpers.
class Q_DECL_EXPORT ClipboardCore : public QObject
{
    Q_OBJECT

public:
    explicit ClipboardCore(QObject *parent = nullptr);
    ~ClipboardCore() override;

    bool load(QQmlEngine *engine);
    PanelApp *panel() const;
    LinkedClipboard *linked() const { return m_linked; }

private:
    PanelApp *m_panel;
    SecretWiper *m_wiper;
    LinkedClipboard *m_linked;
    QQmlContext *m_context = nullptr;
    QObject *m_root = nullptr;
};
