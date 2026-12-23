// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QObject>
#include <QString>

class QProcess;

// Mounts an smb:// address through GVfs ("gio mount"). When a user name is given, the answers to gio's
// interactive prompts (user, domain, password) are fed through stdin - the password never appears in the
// command line or in the process list.
class GioMounter : public QObject
{
    Q_OBJECT
public:
    explicit GioMounter(QObject* parent = nullptr);

    // `program` can be replaced for tests.
    void mount(const QString& url, const QString& user, const QString& password,
               const QString& program = QStringLiteral("gio"), int timeoutMs = 30000);

signals:
    // detail: error text on failure, empty on success
    void finished(bool ok, const QString& detail);

private:
    void finish(bool ok, const QString& detail);

    QProcess* m_proc = nullptr;
    bool m_done = false;
};
