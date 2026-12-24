// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "smburl.hpp"

#include <QDir>
#include <QFile>
#include <QUrl>

#include <cerrno>
#include <unistd.h>

std::optional<SmbUrl> SmbUrl::parse(const QString& text)
{
    const QString t = text.trimmed();
    if (!t.startsWith(QLatin1String("smb://"), Qt::CaseInsensitive))
        return std::nullopt;
    const QUrl u(t);
    if (u.host().isEmpty())
        return std::nullopt;
    SmbUrl s;
    s.host = u.host().toLower();
    s.port = u.port() == 445 ? -1 : u.port();
    s.user = u.userName(QUrl::FullyDecoded).section(QLatin1Char(';'), -1); // "DOMAIN;user" -> "user"
    QStringList seg = u.path(QUrl::FullyDecoded).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    seg.removeAll(QStringLiteral("."));
    if (seg.contains(QStringLiteral("..")))
        return std::nullopt;
    if (!seg.isEmpty())
        s.share = seg.takeFirst();
    s.subdir = seg.join(QLatin1Char('/'));
    return s;
}

QString SmbUrl::gvfsRoot()
{
    return QStringLiteral("/run/user/%1/gvfs").arg(static_cast<uint>(getuid()));
}

QString SmbUrl::serverUrl() const
{
    const QString h = host.contains(QLatin1Char(':')) ? QLatin1Char('[') + host + QLatin1Char(']') : host;
    return QStringLiteral("smb://") + h + (port > 0 ? QStringLiteral(":%1").arg(port) : QString())
           + QLatin1Char('/');
}

QString SmbUrl::shareUrl() const
{
    return serverUrl() + QString::fromLatin1(QUrl::toPercentEncoding(share));
}

QString SmbUrl::toString() const
{
    QString s = serverUrl() + share;
    if (!subdir.isEmpty())
        s += QLatin1Char('/') + subdir;
    // '%', '#' and '?' would otherwise be read back as URL syntax.
    const qsizetype start = serverUrl().size();
    QString tail = s.mid(start);
    tail.replace(QLatin1Char('%'), QStringLiteral("%25"));
    tail.replace(QLatin1Char('#'), QStringLiteral("%23"));
    tail.replace(QLatin1Char('?'), QStringLiteral("%3F"));
    return s.left(start) + tail;
}

QString SmbUrl::mountDir() const
{
    if (share.isEmpty())
        return {};
    const QDir root(gvfsRoot());
    const QString prefix = QStringLiteral("smb-share:");
    const QStringList entries = root.entryList({prefix + QLatin1Char('*')}, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& name : entries) {
        QString server;
        QString shareName;
        int mountedPort = -1;
        const QStringList fields = name.mid(prefix.size()).split(QLatin1Char(','));
        for (const QString& field : fields) {
            const QString key = field.section(QLatin1Char('='), 0, 0);
            const QString value = QUrl::fromPercentEncoding(field.section(QLatin1Char('='), 1).toUtf8());
            if (key == QLatin1String("server"))
                server = value;
            else if (key == QLatin1String("share"))
                shareName = value;
            else if (key == QLatin1String("port"))
                mountedPort = value.toInt();
        }
        if (server.compare(host, Qt::CaseInsensitive) == 0 && shareName.compare(share, Qt::CaseInsensitive) == 0
            && mountedPort == port)
            return root.filePath(name);
    }
    return {};
}

QString SmbUrl::localPath() const
{
    if (share.isEmpty())
        return {};
    QString dir = mountDir();
    if (dir.isEmpty()) {
        dir = gvfsRoot() + QStringLiteral("/smb-share:server=") + host
              + (port > 0 ? QStringLiteral(",port=%1").arg(port) : QString()) + QStringLiteral(",share=")
              + QString::fromLatin1(QUrl::toPercentEncoding(share.toLower(), "$&'()*+"));
    }
    return subdir.isEmpty() ? dir : dir + QLatin1Char('/') + subdir;
}

QString SmbUrl::urlForLocalPath(const QString& path) const
{
    const QString dir = mountDir();
    const QString clean = QDir::cleanPath(path);
    if (dir.isEmpty() || (clean != dir && !clean.startsWith(dir + QLatin1Char('/'))))
        return {};
    SmbUrl s = *this;
    s.user.clear();
    s.subdir = clean.mid(dir.size() + 1);
    // Keep a user name that was part of the address, the next connection needs it.
    QString out = s.toString();
    if (!user.isEmpty())
        out.insert(6, QString::fromLatin1(QUrl::toPercentEncoding(user)) + QLatin1Char('@'));
    return out;
}

bool SmbUrl::answers(const QString& path)
{
    // access() on purpose: just after connecting, stat() may still succeed from a cache while every
    // real request for the folder fails.
    return ::access(QFile::encodeName(path).constData(), F_OK) == 0 || errno == ENOENT;
}
