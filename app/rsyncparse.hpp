// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "profile.hpp"
#include "syncengine.hpp"

#include <QString>
#include <QStringList>

#include <optional>

// Pure helpers for the rsync/SSH backend: argument construction and output parsing.
namespace Rsync {

QString shellQuote(const QString& s);

// "user@host" or "host"; empty when the profile has no SSH host (local rsync, used for testing).
QString sshTarget(const SyncProfile& p);

// Options for direct ssh invocations (without the target).
QStringList sshOptions(const SyncProfile& p);

// Value for rsync's -e option.
QString sshCommandLine(const SyncProfile& p);

// "user@host:/dir/" or "/dir/".
QString destination(const SyncProfile& p);

// Flags shared by the preview and the real run. `withDelete` only matters in Mirror mode.
QStringList commonArgs(const SyncProfile& p, const QString& excludeFile, const QString& stamp, bool withDelete);

// Exclude-file content: the profile's patterns plus our own bookkeeping folders, plus anchored extras.
QString excludeFileContent(const SyncProfile& p, const QStringList& anchoredExtras);

// "/dir/file name" with rsync wildcard characters escaped, for exclude files.
QString anchoredPattern(const QString& relPath);

// Parses one "%i|%l|%n" line. Lines that do not describe a content change yield std::nullopt.
std::optional<PlanItem> parseItemizedLine(const QString& line);

struct Progress
{
    qint64 done = 0;
    int percent = 0;
    double bytesPerSec = 0.0;
    qint64 etaSec = -1;
};
std::optional<Progress> parseProgress(const QString& line);

// "Number of files: 1,234 (reg: ...)" from --stats output; -1 when missing.
qint64 parseFileCount(const QString& statsOutput);

// True when ssh/rsync stderr indicates that the server cannot be reached (as opposed to e.g. a refused key).
bool looksLikeConnectionFailure(const QString& stderrText);

} // namespace Rsync
