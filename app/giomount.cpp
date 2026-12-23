// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "giomount.hpp"

#include "i18n.hpp"

#include <QProcess>
#include <QTimer>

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

void GioMounter::mount(const QString& url, const QString& user, const QString& password, const QString& program,
                       int timeoutMs)
{
    m_done = false;
    m_proc = new QProcess(this);

    connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const QString err = QString::fromUtf8(m_proc->readAllStandardError()).trimmed();
        const QString out = QString::fromUtf8(m_proc->readAllStandardOutput()).trimmed();
        if (status == QProcess::NormalExit && code == 0) {
            finish(true, QString());
        } else {
            // gio prints its prompts to stdout; the useful message is the last line of stderr
            const QString detail = err.isEmpty() ? out : err;
            finish(false, detail.section(QLatin1Char('\n'), -1).trimmed());
        }
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish(false, T("The \"gio\" command was not found (install glib2)."));
    });

    m_proc->start(program, {QStringLiteral("mount"), url});

    if (!user.isEmpty()) {
        // Order of gio's prompts: User, Domain (empty line = default), Password. Extra lines are ignored when
        // gio decides not to ask (for example when GVfs already knows the credentials).
        m_proc->write((user + QLatin1Char('\n') + QLatin1Char('\n') + password + QLatin1Char('\n')).toUtf8());
    }
    m_proc->closeWriteChannel();

    QTimer::singleShot(timeoutMs, m_proc, [this] {
        if (m_proc->state() != QProcess::NotRunning) {
            m_proc->kill();
            finish(false, T("Timed out while mounting the share"));
        }
    });
}
