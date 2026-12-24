// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class QProcess;

// Connects to an smb:// address through GVfs ("gio mount"), so the user never has to mount anything by hand.
// The answers to gio's interactive prompts (user, domain, password) are fed through stdin - the password
// never appears in the command line or in the process list.
class GioMounter : public QObject
{
    Q_OBJECT
public:
    explicit GioMounter(QObject* parent = nullptr);

    // Mounts the share of `url` (or the server itself when the address names no share). Success also
    // when it is mounted already. A user name inside the address is used when `user` is empty.
    // `program` can be replaced for tests.
    void mount(const QString& url, const QString& user, const QString& password,
               const QString& program = QStringLiteral("gio"), int timeoutMs = 30000);

    // Names of the shares of a server (connects first). Reports through sharesListed or finished(false).
    void listShares(const QString& url, const QString& user, const QString& password,
                    const QString& program = QStringLiteral("gio"));

signals:
    // detail: error text on failure, empty on success
    void finished(bool ok, const QString& detail);
    void sharesListed(const QStringList& shares);

private:
    void finish(bool ok, const QString& detail);
    void run(const QString& program, const QStringList& args, const QString& input, int timeoutMs,
             void (GioMounter::*done)(int code, const QString& out, const QString& err));
    void onMountDone(int code, const QString& out, const QString& err);
    // Finishes once the folder of the address answers (GVfs needs a moment after "gio mount" returns).
    void awaitFolder(const QString& url, int triesLeft);
    void onListDone(int code, const QString& out, const QString& err);

    QProcess* m_proc = nullptr;
    bool m_done = false;
    bool m_list = false;
    QString m_target;  // address being mounted
    QString m_address; // the whole address, with the folder
    QString m_program;
};
