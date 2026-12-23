// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "syncengine.hpp"

#include <QByteArray>
#include <QJsonObject>
#include <QList>

// D-Bus payloads shared by the background service and the GUI: plain JSON (compressed for plans, which can
// hold tens of thousands of entries). Also the single definition of the bus names.
namespace Wire {

inline constexpr auto kService = "org.orangesync.Daemon";
inline constexpr auto kPath = "/org/orangesync/Daemon";
inline constexpr auto kInterface = "org.orangesync.Daemon1";

QByteArray toBytes(const QJsonObject& o);
QJsonObject fromBytes(const QByteArray& data);

QJsonObject item(const PlanItem& i);
PlanItem item(const QJsonObject& o);
QByteArray plan(const QList<PlanItem>& items, const PlanStats& stats);
bool plan(const QByteArray& data, QList<PlanItem>& items, PlanStats& stats);
QJsonObject result(const SyncResult& r);
SyncResult result(const QJsonObject& o);

} // namespace Wire
