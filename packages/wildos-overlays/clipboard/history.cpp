#include "history.h"

#include <KConfigGroup>
#include <KSharedConfig>
#include <KSystemClipboard>

#include <QDir>
#include <QFile>
#include <QImage>
#include <QMimeData>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>

namespace
{
const QString groupName = QStringLiteral("History");
const QString pictureType = QStringLiteral("image/png");
// Long enough for Klipper to have deleted an item's files itself, and for
// one sweep to do when several items go at once.
constexpr int sweepDelay = 800;
constexpr int sweepTries = 5;

KSharedConfigPtr config()
{
    return KSharedConfig::openConfig(QStringLiteral("wildosclipboardrc"));
}

// Klipper opens it when the history model is made; never opened here.
QSqlDatabase database()
{
    return QSqlDatabase::database(QStringLiteral("klipper"), false);
}
}

History::History(QObject *parent)
    : QObject(parent)
    , m_watcher(KConfigWatcher::create(config()))
{
    m_on = config()->group(groupName).readEntry("Enabled", true);
    connect(m_watcher.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == groupName) {
            readChoice();
        }
    });
    m_sweep.setSingleShot(true);
    m_sweep.setInterval(sweepDelay);
    connect(&m_sweep, &QTimer::timeout, this, &History::sweep);
}

void History::readChoice()
{
    config()->reparseConfiguration();
    const bool on = config()->group(groupName).readEntry("Enabled", true);
    if (on != m_on) {
        m_on = on;
        Q_EMIT onChanged();
    }
}

void History::setOn(bool on)
{
    if (on == m_on) {
        return;
    }
    // Settings follows the file, so it hears of the change.
    config()->group(groupName).writeEntry("Enabled", on, KConfig::Notify);
    config()->sync();
    m_on = on;
    Q_EMIT onChanged();
}

QString History::dataFolder() const
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/klipper/data/");
}

bool History::copy(const QString &uuid)
{
    QSqlDatabase db = database();
    if (!db.isOpen()) {
        return false;
    }
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT mimetype, data_uuid FROM aux WHERE uuid=?"));
    query.addBindValue(uuid);
    if (!query.exec()) {
        return false;
    }
    auto *mime = new QMimeData;
    while (query.next()) {
        const QString type = query.value(0).toString();
        QFile file(dataFolder() + uuid + QLatin1Char('/') + query.value(1).toString());
        if (!file.open(QIODevice::ReadOnly)) {
            delete mime;
            return false;
        }
        const QByteArray data = file.readAll();
        mime->setData(type, data);
        if (type == pictureType) {
            // For apps that ask for a picture in another format.
            mime->setImageData(QImage::fromData(data, "PNG"));
        }
    }
    if (mime->formats().isEmpty()) {
        delete mime;
        return false;
    }
    auto *clipboard = KSystemClipboard::instance();
    if (mime->hasText()) {
        auto *selection = new QMimeData;
        selection->setText(mime->text());
        clipboard->setMimeData(selection, QClipboard::Selection);
    }
    clipboard->setMimeData(mime, QClipboard::Clipboard);
    return true;
}

void History::forgetSelection(const QString &text)
{
    auto *clipboard = KSystemClipboard::instance();
    const QMimeData *data = clipboard->mimeData(QClipboard::Selection);
    if (data && data->hasText() && data->text() == text) {
        clipboard->clear(QClipboard::Selection);
    }
}

void History::tidy()
{
    m_busy = 0;
    m_sweep.start();
}

// Klipper deletes an item's row and its folder. That leaves the row's text
// in the database's write-ahead log until later rows happen to overwrite
// it, and leaves the files of an item removed while they were still being
// written.
void History::sweep()
{
    QSqlDatabase db = database();
    if (!db.isOpen()) {
        return;
    }
    QSet<QString> kept;
    bool busy = false;
    {
        QSqlQuery query(db);
        query.exec(QStringLiteral("PRAGMA secure_delete=ON"));
        query.exec(QStringLiteral("DELETE FROM aux WHERE uuid NOT IN (SELECT uuid FROM main)"));
        if (!query.exec(QStringLiteral("SELECT uuid FROM main"))) {
            return;
        }
        while (query.next()) {
            kept.insert(query.value(0).toString());
        }
        query.finish();
        busy = !query.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)")) || !query.next() || query.value(0).toInt() != 0;
    }
    const QDir data(dataFolder());
    const QStringList folders = data.entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QString &folder : folders) {
        if (!kept.contains(folder)) {
            QDir(data.filePath(folder)).removeRecursively();
        }
    }
    if (busy && ++m_busy < sweepTries) {
        m_sweep.start();
    }
}
