// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "credentials.hpp"

#include <qt6keychain/keychain.h>

namespace {
const QString kService = QStringLiteral("OrangeSync");
}

Credentials::Credentials(QObject* parent)
    : QObject(parent)
{
}

Credentials& Credentials::instance()
{
    static Credentials inst;
    return inst;
}

QString Credentials::entryKey(const QUuid& profileId)
{
    return QStringLiteral("smb-password-") + profileId.toString(QUuid::WithoutBraces);
}

void Credentials::readPassword(const QUuid& profileId, ReadCallback callback)
{
    auto* job = new QKeychain::ReadPasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(entryKey(profileId));
    connect(job, &QKeychain::Job::finished, this, [job, callback = std::move(callback)](QKeychain::Job*) {
        const bool ok = job->error() == QKeychain::NoError;
        if (callback)
            callback(ok, ok ? job->textData() : QString());
    });
    job->start();
}

void Credentials::storePassword(const QUuid& profileId, const QString& password, ResultCallback callback)
{
    auto* job = new QKeychain::WritePasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(entryKey(profileId));
    job->setTextData(password);
    connect(job, &QKeychain::Job::finished, this, [job, callback = std::move(callback)](QKeychain::Job*) {
        const bool ok = job->error() == QKeychain::NoError;
        if (callback)
            callback(ok, ok ? QString() : job->errorString());
    });
    job->start();
}

void Credentials::deletePassword(const QUuid& profileId, ResultCallback callback)
{
    auto* job = new QKeychain::DeletePasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(entryKey(profileId));
    connect(job, &QKeychain::Job::finished, this, [job, callback = std::move(callback)](QKeychain::Job*) {
        const bool ok = job->error() == QKeychain::NoError || job->error() == QKeychain::EntryNotFound;
        if (callback)
            callback(ok, ok ? QString() : job->errorString());
    });
    job->start();
}
