#include <KSystemClipboard>

#include <QGuiApplication>
#include <QMimeData>
#include <QUrl>

// Another app on the desktop, for wildos-link's linked-clipboard.sh:
//   copier TYPE=DATA...   copies, offering each type, until something else
//                         is copied. TYPE "file" is a path, copied as Files
//                         does.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    auto *mime = new QMimeData;
    for (int i = 1; i < argc; ++i) {
        const QByteArray argument(argv[i]);
        const qsizetype at = argument.lastIndexOf('=');
        const QByteArray type = argument.left(at);
        const QByteArray data = argument.mid(at + 1);
        if (type == "file") {
            mime->setUrls({QUrl::fromLocalFile(QString::fromLocal8Bit(data))});
        } else {
            mime->setData(QString::fromLatin1(type), data);
        }
    }
    KSystemClipboard::instance()->setMimeData(mime, QClipboard::Clipboard);
    bool ours = false;
    QObject::connect(KSystemClipboard::instance(), &KSystemClipboard::changed, &app, [&ours, mime](QClipboard::Mode mode) {
        if (mode != QClipboard::Clipboard) {
            return;
        }
        if (KSystemClipboard::instance()->mimeData(mode) == mime) {
            ours = true;
        } else if (ours) {
            QCoreApplication::quit();
        }
    });
    return app.exec();
}
