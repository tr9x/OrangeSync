// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QString>
#include <optional>

// An smb://[user@]host[:port]/share/folder address and its place in the GVfs FUSE tree
// (/run/user/<uid>/gvfs), which is how the rest of the program reads and writes the share.
struct SmbUrl
{
    QString host;    // lower case
    int port = -1;   // -1 = default (445)
    QString user;    // from the address, may be empty
    QString share;   // empty for a server-only address
    QString subdir;  // folder inside the share, without leading or trailing slash

    static std::optional<SmbUrl> parse(const QString& text);
    static QString gvfsRoot();

    // smb://host[:port]/  - used to list the shares
    QString serverUrl() const;
    // smb://host[:port]/share  - what gets mounted (never contains a user name)
    QString shareUrl() const;
    // smb://host[:port]/share/folder  - readable form for the profile
    QString toString() const;

    // Directory of the mounted share; empty when it is not mounted (GVfs may add user= or domain= to the
    // directory name, so the existing directories are compared field by field).
    QString mountDir() const;
    // Local path of the folder: inside mountDir(), or the expected place while the share is not mounted.
    // Empty for a server-only address.
    QString localPath() const;
    // The address of a directory chosen inside the mounted share; empty when it lies outside of it.
    QString urlForLocalPath(const QString& path) const;

    // True when the file system gives a definite answer about `path` ("it is there" or "no such folder").
    // Right after connecting, GVfs can answer with a passing error (input/output error) instead.
    static bool answers(const QString& path);
};
