// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QObject>
#include <QString>
#include <functional>

namespace NetUtil {

// Fully asynchronous TCP reachability test (e.g. SMB port 445). The callback is invoked
// exactly once on the thread of `ctx`; nothing here blocks the event loop.
void probeTcp(QObject* ctx, const QString& host, quint16 port, int timeoutMs,
              std::function<void(bool)> callback);

} // namespace NetUtil
