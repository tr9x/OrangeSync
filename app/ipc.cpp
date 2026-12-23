// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "ipc.hpp"

namespace Ipc {

QByteArray encode(const Command& c)
{
    switch (c.kind) {
    case Command::Kind::Show:
        return c.argument.isEmpty() ? QByteArrayLiteral("show\n")
                                    : QByteArrayLiteral("show\t") + c.argument.toUtf8() + '\n';
    case Command::Kind::SyncPath:
        return QByteArrayLiteral("sync-path\t") + c.argument.toUtf8() + '\n';
    case Command::Kind::SyncProfile:
        return QByteArrayLiteral("sync-profile\t") + c.argument.toUtf8() + '\n';
    case Command::Kind::ShowLog:
        return c.argument.isEmpty() ? QByteArrayLiteral("show-log\n")
                                    : QByteArrayLiteral("show-log\t") + c.argument.toUtf8() + '\n';
    }
    return {};
}

QList<Command> decode(const QByteArray& data)
{
    QList<Command> out;
    const QList<QByteArray> lines = data.split('\n');
    for (const QByteArray& line : lines) {
        const qsizetype tab = line.indexOf('\t');
        const QByteArray verb = tab < 0 ? line : line.left(tab);
        const QString arg = tab < 0 ? QString() : QString::fromUtf8(line.mid(tab + 1));
        if (verb == "show")
            out.append({Command::Kind::Show, arg}); // optional Wayland activation token
        else if (verb == "show-log")
            out.append({Command::Kind::ShowLog, arg});
        else if (verb == "sync-path" && !arg.isEmpty())
            out.append({Command::Kind::SyncPath, arg});
        else if (verb == "sync-profile" && !arg.isEmpty())
            out.append({Command::Kind::SyncProfile, arg});
    }
    return out;
}

} // namespace Ipc
