// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "mountinfo.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace {

QString unescapeMount(QString s)
{
    s.replace(QStringLiteral("\\040"), QStringLiteral(" "));
    s.replace(QStringLiteral("\\011"), QStringLiteral("\t"));
    s.replace(QStringLiteral("\\012"), QStringLiteral("\n"));
    s.replace(QStringLiteral("\\134"), QStringLiteral("\\"));
    return s;
}

bool covers(const QString& mountPoint, const QString& path)
{
    return path == mountPoint || path.startsWith(mountPoint + QLatin1Char('/'));
}

QSet<QString> mountedPoints()
{
    QSet<QString> out;
    QFile f(QStringLiteral("/proc/self/mounts"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    while (!f.atEnd()) {
        const QList<QByteArray> parts = f.readLine().split(' ');
        if (parts.size() >= 2)
            out.insert(unescapeMount(QString::fromUtf8(parts.at(1))));
    }
    return out;
}

} // namespace

MountInfo queryMount(const QString& path)
{
    MountInfo info;
    const QString clean = QDir::cleanPath(path);
    if (clean.isEmpty() || clean == QLatin1String("."))
        return info;

    static const QRegularExpression gvfsRe(
        QStringLiteral("/gvfs/smb-share:server=([^,/]+),share=([^/]+)"));
    const QRegularExpressionMatch gm = gvfsRe.match(clean);
    if (gm.hasMatch()) {
        info.mountPoint = clean.left(gm.capturedEnd(2));
        info.mounted = QFileInfo::exists(info.mountPoint);
        info.fsType = QStringLiteral("gvfs");
        info.host = gm.captured(1);
        info.device = QStringLiteral("//%1/%2").arg(gm.captured(1), gm.captured(2));
        return info;
    }

    QFile f(QStringLiteral("/proc/self/mounts"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return info;
    qsizetype bestLen = -1;
    while (!f.atEnd()) {
        const QList<QByteArray> parts = f.readLine().split(' ');
        if (parts.size() < 3)
            continue;
        const QString mp = unescapeMount(QString::fromUtf8(parts.at(1)));
        if (mp == QLatin1String("/") || !covers(mp, clean))
            continue;
        if (mp.size() > bestLen) {
            bestLen = mp.size();
            info.mounted = true;
            info.mountPoint = mp;
            info.device = unescapeMount(QString::fromUtf8(parts.at(0)));
            info.fsType = QString::fromUtf8(parts.at(2));
        }
    }
    if (info.mounted && info.device.startsWith(QLatin1String("//")))
        info.host = info.device.mid(2).section(QLatin1Char('/'), 0, 0);
    return info;
}

bool isUnmountedFstabMountPoint(const QString& path)
{
    const QString clean = QDir::cleanPath(path);
    QFile f(QStringLiteral("/etc/fstab"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    const QSet<QString> mounted = mountedPoints();
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        const QStringList cols = line.split(ws, Qt::SkipEmptyParts);
        if (cols.size() < 3)
            continue;
        const QString mp = unescapeMount(cols.at(1));
        if (mp == QLatin1String("/") || mp == QLatin1String("none") || cols.at(2) == QLatin1String("swap"))
            continue;
        if (covers(mp, clean) && !mounted.contains(mp))
            return true;
    }
    return false;
}
