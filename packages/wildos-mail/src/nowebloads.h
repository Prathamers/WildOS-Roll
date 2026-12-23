#pragma once

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlEngine>
#include <QQmlNetworkAccessManagerFactory>

// Mail's windows are part of the program and need nothing from the web, but
// a message being answered is put in a text editor that fetches any picture
// it names, in more ways of writing one than a filter can be sure to catch.
// So the engine itself refuses. Pictures the person asked to see come through
// HtmlView, which has a network of its own.
class NoWebLoads : public QQmlNetworkAccessManagerFactory
{
    class Refusing : public QNetworkAccessManager
    {
    public:
        using QNetworkAccessManager::QNetworkAccessManager;

    protected:
        QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request, QIODevice *data) override
        {
            const QString scheme = request.url().scheme();
            const bool here = request.url().isLocalFile() && request.url().host().isEmpty();
            if (here || scheme == QLatin1String("qrc") || scheme == QLatin1String("data")) {
                return QNetworkAccessManager::createRequest(operation, request, data);
            }
            // An address with nothing in it fails at once.
            return QNetworkAccessManager::createRequest(GetOperation, QNetworkRequest(QUrl()), nullptr);
        }
    };

public:
    QNetworkAccessManager *create(QObject *parent) override
    {
        return new Refusing(parent);
    }
    static void guard(QQmlEngine *engine)
    {
        static NoWebLoads factory;
        engine->setNetworkAccessManagerFactory(&factory);
    }
};
