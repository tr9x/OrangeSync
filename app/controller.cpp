// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "controller.hpp"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

QString SyncController::configDir() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(dir);
    return dir;
}

const SyncProfile* SyncController::find(const QUuid& id) const
{
    for (const SyncProfile& p : profiles())
        if (p.id == id)
            return &p;
    return nullptr;
}

QUuid SyncController::profileForPath(const QString& path) const
{
    const auto normal = [](const QString& p) {
        const QString canonical = QFileInfo(p).canonicalFilePath(); // resolves symlinks; empty if missing
        return canonical.isEmpty() ? QDir::cleanPath(p) : canonical;
    };
    const QString wanted = normal(path);
    QUuid best;
    qsizetype bestLength = -1;
    for (const SyncProfile& p : profiles()) {
        if (p.localPath.isEmpty())
            continue;
        const QString local = normal(p.localPath);
        const QString prefix = local.endsWith(QLatin1Char('/')) ? local : local + QLatin1Char('/');
        if ((wanted == local || wanted.startsWith(prefix)) && local.size() > bestLength) {
            best = p.id;
            bestLength = local.size();
        }
    }
    return best;
}

QUuid SyncController::profileByName(const QString& nameOrId) const
{
    for (const SyncProfile& p : profiles()) {
        if (p.id.toString(QUuid::WithoutBraces) == nameOrId || p.id.toString() == nameOrId
            || p.name.compare(nameOrId, Qt::CaseInsensitive) == 0)
            return p.id;
    }
    return {};
}
