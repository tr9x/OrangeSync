// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QString>

struct MountInfo
{
    bool mounted = false;     // path lives on a mounted (non-root) filesystem / GVfs share
    QString device;           // e.g. //orangepi5b/share
    QString fsType;           // cifs, smb3, nfs, gvfs, ...
    QString mountPoint;
    QString host;             // SMB host when it could be detected
};

// Looks at /proc/self/mounts (and GVfs paths) to describe where `path` lives.
MountInfo queryMount(const QString& path);

// True when /etc/fstab declares a mount point covering `path` which is NOT mounted right now.
// Used as a safety net so that we never write into an empty, unmounted mount-point directory.
bool isUnmountedFstabMountPoint(const QString& path);
