// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QStringList>
#include <QTime>
#include <QUuid>

enum class SyncMode { Mirror = 0, Update = 1, TwoWay = 2 };
enum class ConflictPolicy { Newer = 0, Larger = 1, Ask = 2, KeepBoth = 3 };
enum class ScheduleKind { None = 0, Interval = 1, Daily = 2 };

// How the remote side is reached:
//  Mount    - a Samba/SMB share that is mounted (fstab/cifs, GVfs) or an smb:// address; files are copied by the app
//  RsyncSsh - rsync over SSH (key authentication), supports Mirror and Update modes
enum class Backend { Mount = 0, RsyncSsh = 1 };

enum class ProfileStatus { Disabled, Ready, Online, Offline, Queued, Scanning, Syncing, Paused, Error };

struct SyncProfile
{
    QUuid id = QUuid::createUuid();
    QString name;
    QString localPath;
    QString remotePath;          // mount point, GVfs path or smb://host/share/dir
    QString host;                // SMB: optional, auto-detected from the mount / smb:// URL; SSH: server name
    bool enabled = true;
    // Synchronize the folder itself, not only what is in it: the files go to <remotePath>/<local folder name>.
    // Off for profiles saved by older versions, so their destination does not move by itself.
    bool includeFolder = false;

    Backend backend = Backend::Mount;
    QString username;            // SMB user (password lives in the wallet) or SSH user
    int sshPort = 22;
    QString sshKeyPath;          // optional private key; empty = ssh defaults / agent

    SyncMode mode = SyncMode::Update;
    ConflictPolicy conflict = ConflictPolicy::Newer;
    bool deleteExtraneous = true; // Mirror only
    bool checksum = false;        // compare content hashes when only timestamps differ
    double bandwidthMBps = 0.0;   // 0 = unlimited
    QStringList ignore = defaultIgnore();

    // Safety (1.0.1)
    bool useTrash = true;          // move overwritten / deleted files to .orangesync-trash instead of erasing them
    int trashRetentionDays = 30;   // 0 = keep forever
    int deleteGuardPercent = 30;   // block runs that would delete more than this share of the tree (0 = off)
    bool smbNameCheck = true;      // skip names that SMB shares cannot store, detect case collisions
    int parallelTransfers = 4;     // 1.0.3: files copied at the same time (mounted shares; 1 = sequential)
    int minAgeSeconds = 5;         // do not copy files modified within the last N seconds (0 = off)

    // Conditions (1.0.4) - apply to automatic runs only; "Sync now" always runs.
    QStringList allowedSsids;      // run on Wi-Fi only when connected to one of these networks (empty = any; wired is always fine)
    bool skipOnMetered = false;    // postpone while the connection is metered
    bool pauseOnBattery = false;   // postpone while running on battery
    int minBatteryPercent = 0;     // postpone below this charge level (0 = off)

    // Speed limit that applies inside a daily time window (1.0.4); outside it bandwidthMBps is used.
    bool bwScheduleEnabled = false;
    QTime bwFrom{8, 0};
    QTime bwTo{22, 0};
    double bwScheduledMBps = 1.0;  // 0 = unlimited inside the window

    ScheduleKind schedule = ScheduleKind::None;
    int intervalMinutes = 15;
    QTime dailyTime{3, 0};
    bool liveWatch = false;
    int debounceSeconds = 8;

    QDateTime lastSync;
    qint64 lastFiles = 0;
    qint64 lastBytes = 0;

    static QStringList defaultIgnore();

    // Speed limit in MB/s that is valid at `t` (0 = unlimited), taking the daily window into account.
    double effectiveBandwidth(const QTime& t) const;
    // Profile patterns plus the lines of an optional ".syncignore" file in the local folder.
    QStringList effectiveIgnore() const;

    QJsonObject toJson() const;
    static SyncProfile fromJson(const QJsonObject& o);

    // Name of the folder added at the destination (empty when includeFolder is off).
    QString targetFolderName() const;
    // The chosen destination as a file-system path, without targetFolderName().
    QString remoteBaseDir() const;
    // Where the files really go: remoteBaseDir() plus targetFolderName().
    // smb://host/share/dir  ->  /run/user/<uid>/gvfs/smb-share:server=host,share=share/dir
    QString resolvedRemotePath() const;
    QString effectiveHost() const;
    bool remoteIsSmbUrl() const;
    // Human-readable remote location for cards and tables ("user@host:/path" for SSH).
    QString remoteDisplay() const;
    quint16 probePort() const { return backend == Backend::RsyncSsh ? static_cast<quint16>(sshPort) : quint16(445); }
    // True when the remote folder is addressed through the local file system (mount / GVfs path).
    bool remoteIsLocalPath() const { return backend == Backend::Mount || host.trimmed().isEmpty(); }
};

QString modeLabel(SyncMode m);
QString conflictLabel(ConflictPolicy c);
QString intervalLabel(int minutes);
QString scheduleSummary(const SyncProfile& p);
