#include "officepreview.h"
#include "attachmentpreview.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

#include <algorithm>
#include <memory>

namespace
{
// A big spreadsheet can take a while; one that takes longer than this is
// not worth holding LibreOffice open for in a preview.
constexpr int TimeLimit = 60 * 1000;

const QStringList &officeTypes()
{
    static const QStringList types = {
        QStringLiteral("application/vnd.openxmlformats-officedocument.wordprocessingml.document"),
        QStringLiteral("application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"),
        QStringLiteral("application/vnd.openxmlformats-officedocument.presentationml.presentation"),
        QStringLiteral("application/vnd.oasis.opendocument.text"),
        QStringLiteral("application/vnd.oasis.opendocument.spreadsheet"),
        QStringLiteral("application/vnd.oasis.opendocument.presentation"),
        QStringLiteral("application/rtf"),
        QStringLiteral("text/rtf"),
        QStringLiteral("application/msword"),
        QStringLiteral("application/vnd.ms-excel"),
        QStringLiteral("application/vnd.ms-powerpoint"),
    };
    return types;
}

// A document out of encrypted mail is converted where it was put, so no copy
// of it reaches the disk either.
QString officeDir(const QString &path)
{
    if (Previews::isSecret(path)) {
        return Previews::secretDir() + QStringLiteral("/office-preview");
    }
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/office-preview");
}

QString cachedPdf(const QString &key, const QString &path)
{
    return (Previews::isSecret(path) ? Previews::secretDir() : Previews::dir()) + QLatin1Char('/') + key + QStringLiteral(".pdf");
}

// Its own LibreOffice profile, so converting never meets the lock of a
// Write or Tables window that is open, and with macros switched off for
// good: a preview must never run what is inside a document.
bool prepareProfile(const QString &profile)
{
    const QString user = profile + QStringLiteral("/user");
    const QString settings = user + QStringLiteral("/registrymodifications.xcu");
    if (QFileInfo::exists(settings)) {
        return true;
    }
    if (!QDir().mkpath(user)) {
        return false;
    }
    QFile file(settings);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(R"(<?xml version="1.0" encoding="UTF-8"?>
<oor:items xmlns:oor="http://openoffice.org/2001/registry" xmlns:xs="http://www.w3.org/2001/XMLSchema" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance">
<item oor:path="/org.openoffice.Office.Common/Security/Scripting"><prop oor:name="MacroSecurityLevel" oor:op="fuse"><value>3</value></prop></item>
<item oor:path="/org.openoffice.Office.Common/Security/Scripting"><prop oor:name="DisableMacrosExecution" oor:op="fuse"><value>true</value></prop></item>
<item oor:path="/org.openoffice.Office.Common/Security/Scripting"><prop oor:name="BlockUntrustedRefererLinks" oor:op="fuse"><value>true</value></prop></item>
</oor:items>
)");
    return file.error() == QFileDevice::NoError;
}

// One LibreOffice at a time for the whole app: two windows previewing at
// once take turns rather than start two copies.
class Converter : public QObject
{
public:
    static Converter *instance()
    {
        static Converter converter;
        return &converter;
    }

    void request(OfficePreview *who, const QString &path, const QString &key)
    {
        cancel(who);
        m_queue.append({who, path, key});
        next();
    }

    // The preview moved on: its waiting turn goes, and a conversion already
    // running for it is stopped.
    void cancel(OfficePreview *who)
    {
        m_queue.erase(std::remove_if(m_queue.begin(), m_queue.end(), [who](const Job &job) {
            return job.who == who;
        }), m_queue.end());
        if (m_process && m_current.who == who) {
            m_current.who = nullptr;
            m_process->kill();
        }
    }

private:
    struct Job {
        QPointer<OfficePreview> who;
        QString path;
        QString key;
    };

    void next()
    {
        while (!m_process && !m_queue.isEmpty()) {
            m_current = m_queue.takeFirst();
            if (m_current.who) {
                start();
            }
        }
    }

    void fail()
    {
        if (m_current.who) {
            m_current.who->finish(QString());
        }
    }

    void start()
    {
        const QString soffice = QStandardPaths::findExecutable(QStringLiteral("soffice"));
        const QString bwrap = QStandardPaths::findExecutable(QStringLiteral("bwrap"));
        const QString dir = officeDir(m_current.path);
        const QString profile = dir + QStringLiteral("/profile");
        if (soffice.isEmpty() || bwrap.isEmpty() || !QDir().mkpath(dir) || !prepareProfile(profile)) {
            fail();
            return;
        }
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        m_work = std::make_unique<QTemporaryDir>(dir + QStringLiteral("/job-XXXXXX"));
        if (!m_work->isValid()) {
            fail();
            return;
        }
        const QString out = m_work->path();
        const QString canonicalHome = QDir(QDir::homePath()).canonicalPath();
        const QString home = canonicalHome.isEmpty() ? QDir::homePath() : canonicalHome;

        // LibreOffice runs with no network, nothing of Home but the one
        // document (read only) and its own folder in the cache, so a
        // document cannot reach out or read anything else while it is
        // drawn.
        QStringList args{
            QStringLiteral("--ro-bind"), QStringLiteral("/"), QStringLiteral("/"),
            QStringLiteral("--dev"), QStringLiteral("/dev"),
            QStringLiteral("--proc"), QStringLiteral("/proc"),
            QStringLiteral("--tmpfs"), QStringLiteral("/tmp"),
            QStringLiteral("--tmpfs"), QStringLiteral("/run"),
            QStringLiteral("--tmpfs"), home,
            QStringLiteral("--ro-bind"), m_current.path, m_current.path,
            QStringLiteral("--bind"), dir, dir,
            QStringLiteral("--unshare-all"),
            QStringLiteral("--die-with-parent"),
            QStringLiteral("--new-session"),
            QStringLiteral("--clearenv"),
            QStringLiteral("--setenv"), QStringLiteral("PATH"), QStringLiteral("/usr/bin:/bin"),
            QStringLiteral("--setenv"), QStringLiteral("HOME"), out,
            QStringLiteral("--setenv"), QStringLiteral("SAL_USE_VCLPLUGIN"), QStringLiteral("svp"),
        };
        const QString lang = qEnvironmentVariable("LANG");
        if (!lang.isEmpty()) {
            args << QStringLiteral("--setenv") << QStringLiteral("LANG") << lang;
        }
        args << QStringLiteral("--") << soffice
             << QStringLiteral("-env:UserInstallation=") + QUrl::fromLocalFile(profile).toString(QUrl::FullyEncoded)
             << QStringLiteral("--headless") << QStringLiteral("--norestore") << QStringLiteral("--nologo")
             << QStringLiteral("--nodefault") << QStringLiteral("--nolockcheck")
             << QStringLiteral("--convert-to") << QStringLiteral("pdf")
             << QStringLiteral("--outdir") << out << m_current.path;

        m_process = new QProcess(this);
        m_process->setProcessChannelMode(QProcess::ForwardedErrorChannel);
        m_process->setStandardOutputFile(QProcess::nullDevice());
        QTimer::singleShot(TimeLimit, m_process, [process = m_process] {
            process->kill();
        });
        connect(m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            done(status == QProcess::NormalExit && code == 0);
        });
        connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                done(false);
            }
        });
        m_process->start(bwrap, args);
    }

    void done(bool ok)
    {
        QString made;
        if (ok && m_work) {
            const QFileInfoList pdfs = QDir(m_work->path()).entryInfoList({QStringLiteral("*.pdf")}, QDir::Files);
            if (!pdfs.isEmpty()) {
                const QString target = cachedPdf(m_current.key, m_current.path);
                QFile::remove(target);
                if (QFile::rename(pdfs.constFirst().absoluteFilePath(), target)) {
                    made = target;
                }
            }
        }
        m_process->deleteLater();
        m_process = nullptr;
        m_work.reset();
        if (m_current.who) {
            m_current.who->finish(made);
        }
        m_current = {};
        next();
    }

    QList<Job> m_queue;
    Job m_current;
    QProcess *m_process = nullptr;
    std::unique_ptr<QTemporaryDir> m_work;
};
}

OfficePreview::OfficePreview(QObject *parent)
    : QObject(parent)
{
}

OfficePreview::~OfficePreview()
{
    Converter::instance()->cancel(this);
}

bool OfficePreview::handles(const QString &mimeType)
{
    static const bool installed = !QStandardPaths::findExecutable(QStringLiteral("soffice")).isEmpty()
        && !QStandardPaths::findExecutable(QStringLiteral("bwrap")).isEmpty();
    if (!installed) {
        return false;
    }
    const QMimeType mime = QMimeDatabase().mimeTypeForName(mimeType);
    const QStringList &types = officeTypes();
    return std::any_of(types.cbegin(), types.cend(), [&](const QString &type) {
        return mimeType == type || (mime.isValid() && mime.inherits(type));
    });
}

void OfficePreview::setUrl(const QUrl &url)
{
    if (url == m_url) {
        return;
    }
    Converter::instance()->cancel(this);
    m_url = url;
    Q_EMIT urlChanged();
    m_pdf.clear();
    m_status.clear();
    if (url.isEmpty()) {
        Q_EMIT changed();
        return;
    }
    const QFileInfo info(url.toLocalFile());
    const QString path = info.canonicalFilePath();
    if (!url.isLocalFile() || path.isEmpty() || !info.isFile()) {
        m_status = QStringLiteral("failed");
        Q_EMIT changed();
        return;
    }
    // A changed file is a new preview; an unchanged one is the PDF from
    // last time.
    const QByteArray id = path.toUtf8() + '\n' + QByteArray::number(info.lastModified().toMSecsSinceEpoch()) + '\n' + QByteArray::number(info.size());
    const QString key = QString::fromLatin1(QCryptographicHash::hash(id, QCryptographicHash::Sha256).toHex());
    const QString cached = cachedPdf(key, path);
    if (QFileInfo(cached).isFile()) {
        m_status = QStringLiteral("ready");
        m_pdf = QUrl::fromLocalFile(cached);
        Q_EMIT changed();
        return;
    }
    m_status = QStringLiteral("loading");
    Q_EMIT changed();
    Converter::instance()->request(this, path, key);
}

void OfficePreview::finish(const QString &pdfPath)
{
    m_status = pdfPath.isEmpty() ? QStringLiteral("failed") : QStringLiteral("ready");
    m_pdf = pdfPath.isEmpty() ? QUrl() : QUrl::fromLocalFile(pdfPath);
    Q_EMIT changed();
}
