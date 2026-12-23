// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QObject>
#include <QString>
#include <QUuid>

#include <functional>

// Passwords never touch the profile file: they live in the desktop wallet (KWallet on Plasma, any other
// Secret Service provider elsewhere) through QtKeychain. All calls are asynchronous; callbacks run on the
// thread that made the call.
class Credentials : public QObject
{
    Q_OBJECT
public:
    using ReadCallback = std::function<void(bool ok, const QString& password)>;
    using ResultCallback = std::function<void(bool ok, const QString& error)>;

    static Credentials& instance();

    // ok == false when there is no entry or no wallet is available.
    void readPassword(const QUuid& profileId, ReadCallback callback);
    void storePassword(const QUuid& profileId, const QString& password, ResultCallback callback = {});
    // A missing entry counts as success.
    void deletePassword(const QUuid& profileId, ResultCallback callback = {});

    static QString entryKey(const QUuid& profileId);

private:
    explicit Credentials(QObject* parent = nullptr);
};
