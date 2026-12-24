// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "giomount.hpp"

#include "i18n.hpp"
#include "smburl.hpp"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStringList>
#include <QTimer>

#include <utility>

GioMounter::GioMounter(QObject* parent)
    : QObject(parent)
{
}

void GioMounter::finish(bool ok, const QString& detail)
{
    if (m_done)
        return;
    m_done = true;
    emit finished(ok, detail);
}

void GioMounter::run(const QString& program, const QStringList& args, const QString& input, int timeoutMs,
                     void (GioMounter::*done)(int, const QString&, const QString&))
{
    auto* proc = new QProcess(this);
    m_proc = proc;
    // The answers below are recognised by their English text.
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
    env.insert(QStringLiteral("LANGUAGE"), QStringLiteral("C"));
    proc->setProcessEnvironment(env);

    connect(proc, &QProcess::finished, this, [this, proc, done](int code, QProcess::ExitStatus status) {
        const QString out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
        // Library warnings ("... is not supported") share stderr with gio's own message - drop them.
        QStringList messages = QString::fromUtf8(proc->readAllStandardError()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        messages.removeIf([](const QString& line) {
            return line.contains(QLatin1String("-WARNING")) || line.contains(QLatin1String("-CRITICAL"))
                   || line.trimmed().isEmpty();
        });
        const QString err = messages.join(QLatin1Char('\n')).trimmed();
        proc->deleteLater();
        (this->*done)(status == QProcess::NormalExit ? code : -1, out, err);
    });
    connect(proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish(false, T("The \"gio\" command was not found (install glib2)."));
    });

    proc->start(program, args);
    if (!input.isEmpty())
        proc->write(input.toUtf8());
    proc->closeWriteChannel();

    QTimer::singleShot(timeoutMs, proc, [this, proc] {
        if (proc->state() != QProcess::NotRunning) {
            finish(false, T("Timed out while mounting the share"));
            proc->kill();
        }
    });
}

void GioMounter::mount(const QString& url, const QString& user, const QString& password, const QString& program,
                       int timeoutMs)
{
    m_done = false;
    const auto parsed = SmbUrl::parse(url);
    if (!parsed) {
        finish(false, T("This is not a valid smb:// address: %1").arg(url));
        return;
    }
    m_target = parsed->share.isEmpty() ? parsed->serverUrl() : parsed->shareUrl();
    m_address = url;
    m_program = program;
    const QString name = user.isEmpty() ? parsed->user : user;

    QStringList args{QStringLiteral("mount")};
    QString input;
    if (name.isEmpty()) {
        args << QStringLiteral("--anonymous");
    } else {
        // Order of gio's prompts: User, Domain (empty line = default), Password. Extra lines are ignored
        // when gio decides not to ask (for example when GVfs already knows the credentials).
        input = name + QLatin1Char('\n') + QLatin1Char('\n') + password + QLatin1Char('\n');
    }
    args << m_target;
    run(program, args, input, timeoutMs, &GioMounter::onMountDone);
}

void GioMounter::onMountDone(int code, const QString& out, const QString& err)
{
    const QString all = out + QLatin1Char('\n') + err;
    if (code == 0 || all.contains(QLatin1String("already mounted"), Qt::CaseInsensitive)) {
        const auto url = SmbUrl::parse(m_target);
        if (m_list) {
            run(m_program, {QStringLiteral("list"), url->serverUrl()}, QString(), 20000, &GioMounter::onListDone);
            return;
        }
        // The files are reached through the GVfs FUSE directory, so it has to be there.
        if (m_program.endsWith(QLatin1String("gio")) && url && !url->share.isEmpty()) {
            awaitFolder(m_address, 200);
            return;
        }
        finish(true, QString());
        return;
    }

    if (all.contains(QLatin1String("not mountable"), Qt::CaseInsensitive)
        || all.contains(QLatin1String("implement mount"), Qt::CaseInsensitive)
        || all.contains(QLatin1String("Operation not supported"), Qt::CaseInsensitive)) {
        finish(false, T("SMB support is missing: install the packages \"gvfs\" and \"gvfs-smb\", then log out "
                        "and in again."));
    } else if (all.contains(QLatin1String("Anonymous access denied"), Qt::CaseInsensitive)) {
        finish(false, T("The server does not allow guests - enter the user name and password in the profile."));
    } else if (out.contains(QLatin1String("Password:")) || out.contains(QLatin1String("Authentication Required"))) {
        finish(false, T("The server rejected the user name or password."));
    } else {
        // gio prints its prompts to stdout; the useful message is the last line of stderr
        const QString detail = err.isEmpty() ? out : err;
        finish(false, detail.section(QLatin1Char('\n'), -1).trimmed());
    }
}

void GioMounter::awaitFolder(const QString& address, int triesLeft)
{
    const auto url = SmbUrl::parse(address);
    const QString dir = url ? url->mountDir() : QString();
    if (!dir.isEmpty() && QFileInfo(dir).isDir() && (SmbUrl::answers(url->localPath()) || triesLeft == 0)) {
        finish(true, QString());
    } else if (triesLeft > 0) {
        QTimer::singleShot(100, this, [this, address, triesLeft] { awaitFolder(address, triesLeft - 1); });
    } else {
        finish(false, T("The share is connected, but its folder did not appear in %1. Log out and in again "
                        "(needed once after installing gvfs).").arg(SmbUrl::gvfsRoot()));
    }
}

void GioMounter::listShares(const QString& url, const QString& user, const QString& password,
                            const QString& program)
{
    const auto parsed = SmbUrl::parse(url);
    m_list = true;
    mount(parsed ? parsed->serverUrl() : url, user.isEmpty() && parsed ? parsed->user : user, password, program);
}

void GioMounter::onListDone(int code, const QString& out, const QString& err)
{
    if (code != 0) {
        finish(false, err.section(QLatin1Char('\n'), -1).trimmed());
        return;
    }
    QStringList shares;
    const QStringList lines = out.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines)
        if (!line.trimmed().endsWith(QLatin1Char('$'))) // administrative shares
            shares << line.trimmed();
    m_done = true;
    emit sharesListed(shares);
}
