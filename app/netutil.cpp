// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "netutil.hpp"

#include <QAbstractSocket>
#include <QTcpSocket>
#include <QTimer>

#include <memory>

namespace NetUtil {

void probeTcp(QObject* ctx, const QString& host, quint16 port, int timeoutMs,
              std::function<void(bool)> callback)
{
    auto* sock = new QTcpSocket(ctx);
    auto done = std::make_shared<bool>(false);
    auto finish = [sock, done, cb = std::move(callback)](bool ok) {
        if (*done)
            return;
        *done = true;
        sock->abort();
        sock->deleteLater();
        cb(ok);
    };
    QObject::connect(sock, &QAbstractSocket::connected, ctx, [finish] { finish(true); });
    QObject::connect(sock, &QAbstractSocket::errorOccurred, ctx,
                     [finish](QAbstractSocket::SocketError) { finish(false); });
    QTimer::singleShot(timeoutMs, ctx, [finish] { finish(false); });
    sock->connectToHost(host, port);
}

} // namespace NetUtil
