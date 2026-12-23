// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "rsyncparse.hpp"

#include <QDir>
#include <QRegularExpression>

namespace Rsync {

QString shellQuote(const QString& s)
{
    QString out = s;
    out.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + out + QLatin1Char('\'');
}

QString sshTarget(const SyncProfile& p)
{
    const QString host = p.host.trimmed();
    if (host.isEmpty())
        return {};
    const QString user = p.username.trimmed();
    return user.isEmpty() ? host : user + QLatin1Char('@') + host;
}

QStringList sshOptions(const SyncProfile& p)
{
    QStringList o{QStringLiteral("-p"), QString::number(p.sshPort),
                  QStringLiteral("-o"), QStringLiteral("BatchMode=yes"),
                  QStringLiteral("-o"), QStringLiteral("ConnectTimeout=10"),
                  QStringLiteral("-o"), QStringLiteral("ServerAliveInterval=15"),
                  QStringLiteral("-o"), QStringLiteral("ServerAliveCountMax=4"),
                  QStringLiteral("-o"), QStringLiteral("StrictHostKeyChecking=accept-new")};
    const QString key = p.sshKeyPath.trimmed();
    if (!key.isEmpty())
        o << QStringLiteral("-i") << key << QStringLiteral("-o") << QStringLiteral("IdentitiesOnly=yes");
    return o;
}

QString sshCommandLine(const SyncProfile& p)
{
    QStringList parts{QStringLiteral("ssh")};
    for (const QString& o : sshOptions(p)) {
        if (o.contains(QLatin1Char(' ')) || o.contains(QLatin1Char('"')))
            parts << QLatin1Char('"') + QString(o).replace(QLatin1Char('"'), QStringLiteral("\\\"")) + QLatin1Char('"');
        else
            parts << o;
    }
    return parts.join(QLatin1Char(' '));
}

QString destination(const SyncProfile& p)
{
    QString dir = QDir::cleanPath(p.remotePath.trimmed());
    if (!dir.endsWith(QLatin1Char('/')))
        dir += QLatin1Char('/');
    const QString target = sshTarget(p);
    return target.isEmpty() ? dir : target + QLatin1Char(':') + dir;
}

QStringList commonArgs(const SyncProfile& p, const QString& excludeFile, const QString& stamp, bool withDelete)
{
    QStringList a{QStringLiteral("-rlptD"), QStringLiteral("-8"), QStringLiteral("--partial"),
                  QStringLiteral("--partial-dir=.orangesync-partial"), QStringLiteral("--modify-window=2")};
    if (!sshTarget(p).isEmpty())
        a << QStringLiteral("-e") << sshCommandLine(p);
    a << QStringLiteral("--exclude-from=") + excludeFile;
    if (p.mode == SyncMode::Update)
        a << QStringLiteral("--update");
    if (p.mode == SyncMode::Mirror && p.deleteExtraneous && withDelete)
        a << QStringLiteral("--delete-after");
    if (p.checksum)
        a << QStringLiteral("--checksum");
    if (p.bandwidthMBps > 0.0)
        a << QStringLiteral("--bwlimit=%1").arg(static_cast<qint64>(p.bandwidthMBps * 1024.0));
    if (p.useTrash)
        a << QStringLiteral("--backup") << QStringLiteral("--backup-dir=.orangesync-trash/") + stamp;
    return a;
}

QString anchoredPattern(const QString& relPath)
{
    QString out;
    out.reserve(relPath.size() + 8);
    out += QLatin1Char('/');
    for (const QChar c : relPath) {
        if (c == QLatin1Char('*') || c == QLatin1Char('?') || c == QLatin1Char('[') || c == QLatin1Char('\\'))
            out += QLatin1Char('\\');
        out += c;
    }
    return out;
}

QString excludeFileContent(const SyncProfile& p, const QStringList& anchoredExtras)
{
    QStringList lines{QStringLiteral(".orangesync-trash/"), QStringLiteral(".orangesync-partial/"),
                      QStringLiteral("*.orangesync-part")};
    for (const QString& pattern : p.effectiveIgnore()) {
        const QString t = pattern.trimmed();
        if (!t.isEmpty() && !t.startsWith(QLatin1Char('#')))
            lines << t;
    }
    lines << anchoredExtras;
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

std::optional<PlanItem> parseItemizedLine(const QString& line)
{
    const qsizetype first = line.indexOf(QLatin1Char('|'));
    if (first < 0)
        return std::nullopt;
    const qsizetype second = line.indexOf(QLatin1Char('|'), first + 1);
    if (second < 0)
        return std::nullopt;
    const QString itemize = line.left(first);
    bool sizeOk = false;
    const qint64 size = line.mid(first + 1, second - first - 1).trimmed().toLongLong(&sizeOk);
    QString name = line.mid(second + 1);
    if (name.isEmpty())
        return std::nullopt;

    PlanItem it;
    it.dir = PlanItem::Dir::ToRemote;
    const bool isDirName = name.endsWith(QLatin1Char('/'));
    if (isDirName)
        name.chop(1);
    it.rel = name;
    it.isDir = isDirName;

    if (itemize.startsWith(QLatin1String("*deleting"))) {
        it.kind = PlanItem::Kind::Delete;
        return it;
    }
    if (itemize.size() < 11)
        return std::nullopt;

    const QChar y = itemize.at(0);
    const QChar x = itemize.at(1);
    const QString attrs = itemize.mid(2);
    if (y == QLatin1Char('.') || y == QLatin1Char('*'))
        return std::nullopt; // attribute-only change or a message
    if ((y == QLatin1Char('<') || y == QLatin1Char('>')) && x == QLatin1Char('f')) {
        it.kind = attrs.contains(QLatin1Char('+')) ? PlanItem::Kind::New : PlanItem::Kind::Update;
        it.isDir = false;
        it.size = sizeOk ? size : 0;
        it.lsize = it.size;
        return it;
    }
    if (y == QLatin1Char('c') && x == QLatin1Char('d') && attrs.contains(QLatin1Char('+'))) {
        it.kind = PlanItem::Kind::MkDir;
        it.isDir = true;
        return it;
    }
    if ((y == QLatin1Char('c') || y == QLatin1Char('<') || y == QLatin1Char('>')) && x == QLatin1Char('L')) {
        it.kind = attrs.contains(QLatin1Char('+')) ? PlanItem::Kind::New : PlanItem::Kind::Update;
        it.isDir = false;
        return it;
    }
    return std::nullopt;
}

std::optional<Progress> parseProgress(const QString& line)
{
    static const QRegularExpression re(
        QStringLiteral("^\\s*([\\d,]+)\\s+(\\d+)%\\s+(\\d+(?:\\.\\d+)?)([kMGT]?)B/s\\s+(\\d+):(\\d{2}):(\\d{2})"));
    const QRegularExpressionMatch m = re.match(line);
    if (!m.hasMatch())
        return std::nullopt;
    Progress p;
    p.done = QString(m.captured(1)).remove(QLatin1Char(',')).toLongLong();
    p.percent = m.captured(2).toInt();
    double speed = m.captured(3).toDouble();
    const QString unit = m.captured(4);
    if (unit == QLatin1String("k"))
        speed *= 1024.0;
    else if (unit == QLatin1String("M"))
        speed *= 1024.0 * 1024.0;
    else if (unit == QLatin1String("G"))
        speed *= 1024.0 * 1024.0 * 1024.0;
    else if (unit == QLatin1String("T"))
        speed *= 1024.0 * 1024.0 * 1024.0 * 1024.0;
    p.bytesPerSec = speed;
    p.etaSec = m.captured(5).toLongLong() * 3600 + m.captured(6).toLongLong() * 60 + m.captured(7).toLongLong();
    return p;
}

qint64 parseFileCount(const QString& statsOutput)
{
    static const QRegularExpression re(QStringLiteral("Number of files:\\s*([\\d,]+)"));
    const QRegularExpressionMatch m = re.match(statsOutput);
    return m.hasMatch() ? QString(m.captured(1)).remove(QLatin1Char(',')).toLongLong() : -1;
}

bool looksLikeConnectionFailure(const QString& text)
{
    static const QRegularExpression re(
        QStringLiteral("Connection refused|Connection timed out|Operation timed out|No route to host|"
                       "Could not resolve hostname|Network is unreachable|Connection closed by|Connection reset|"
                       "kex_exchange_identification|ssh_exchange_identification|Host is down|Broken pipe"),
        QRegularExpression::CaseInsensitiveOption);
    return re.match(text).hasMatch();
}

} // namespace Rsync
