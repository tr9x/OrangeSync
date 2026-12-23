// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "wire.hpp"

#include <QJsonArray>
#include <QJsonDocument>

namespace Wire {

namespace {
QString key(const char* k) { return QString::fromLatin1(k); }
qint64 number(const QJsonObject& o, const char* k) { return o.value(key(k)).toInteger(); }
} // namespace

QByteArray toBytes(const QJsonObject& o)
{
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QJsonObject fromBytes(const QByteArray& data)
{
    return QJsonDocument::fromJson(data).object();
}

QJsonObject item(const PlanItem& i)
{
    return {{key("rel"), i.rel},
            {key("kind"), static_cast<int>(i.kind)},
            {key("dir"), static_cast<int>(i.dir)},
            {key("isDir"), i.isDir},
            {key("size"), i.size},
            {key("lsize"), i.lsize},
            {key("rsize"), i.rsize},
            {key("lmtime"), i.lmtime},
            {key("rmtime"), i.rmtime},
            {key("reason"), i.reason}};
}

PlanItem item(const QJsonObject& o)
{
    PlanItem i;
    i.rel = o.value(key("rel")).toString();
    i.kind = static_cast<PlanItem::Kind>(qBound(0, o.value(key("kind")).toInt(), static_cast<int>(PlanItem::Kind::Skip)));
    i.dir = static_cast<PlanItem::Dir>(qBound(0, o.value(key("dir")).toInt(), static_cast<int>(PlanItem::Dir::None)));
    i.isDir = o.value(key("isDir")).toBool();
    i.size = number(o, "size");
    i.lsize = number(o, "lsize");
    i.rsize = number(o, "rsize");
    i.lmtime = number(o, "lmtime");
    i.rmtime = number(o, "rmtime");
    i.reason = o.value(key("reason")).toString();
    return i;
}

QByteArray plan(const QList<PlanItem>& items, const PlanStats& s)
{
    QJsonArray a;
    for (const PlanItem& i : items)
        a.append(item(i));
    const QJsonObject stats{{key("newFiles"), s.newFiles},     {key("updated"), s.updated},
                            {key("deleted"), s.deleted},       {key("dirs"), s.dirs},
                            {key("conflicts"), s.conflicts},   {key("skipped"), s.skipped},
                            {key("unchanged"), s.unchanged},   {key("bytes"), s.bytes},
                            {key("guardTripped"), s.guardTripped}, {key("spaceProblem"), s.spaceProblem}};
    return qCompress(toBytes({{key("items"), a}, {key("stats"), stats}}), 1);
}

bool plan(const QByteArray& data, QList<PlanItem>& items, PlanStats& s)
{
    const QJsonObject root = fromBytes(qUncompress(data));
    if (!root.contains(key("items")))
        return false;
    items.clear();
    const QJsonArray a = root.value(key("items")).toArray();
    items.reserve(a.size());
    for (const QJsonValue& v : a)
        items.append(item(v.toObject()));
    const QJsonObject o = root.value(key("stats")).toObject();
    s.newFiles = o.value(key("newFiles")).toInt();
    s.updated = o.value(key("updated")).toInt();
    s.deleted = o.value(key("deleted")).toInt();
    s.dirs = o.value(key("dirs")).toInt();
    s.conflicts = o.value(key("conflicts")).toInt();
    s.skipped = o.value(key("skipped")).toInt();
    s.unchanged = o.value(key("unchanged")).toInt();
    s.bytes = number(o, "bytes");
    s.guardTripped = o.value(key("guardTripped")).toBool();
    s.spaceProblem = o.value(key("spaceProblem")).toString();
    return true;
}

QJsonObject result(const SyncResult& r)
{
    return {{key("id"), r.id.toString()},
            {key("dryRun"), r.dryRun},
            {key("ok"), r.ok},
            {key("cancelled"), r.cancelled},
            {key("remoteUnavailable"), r.remoteUnavailable},
            {key("guardTripped"), r.guardTripped},
            {key("message"), r.message},
            {key("copied"), r.copied},
            {key("updated"), r.updated},
            {key("deleted"), r.deleted},
            {key("skipped"), r.skipped},
            {key("errors"), r.errors},
            {key("bytes"), r.bytes},
            {key("durationMs"), r.durationMs}};
}

SyncResult result(const QJsonObject& o)
{
    SyncResult r;
    r.id = QUuid::fromString(o.value(key("id")).toString());
    r.dryRun = o.value(key("dryRun")).toBool();
    r.ok = o.value(key("ok")).toBool();
    r.cancelled = o.value(key("cancelled")).toBool();
    r.remoteUnavailable = o.value(key("remoteUnavailable")).toBool();
    r.guardTripped = o.value(key("guardTripped")).toBool();
    r.message = o.value(key("message")).toString();
    r.copied = o.value(key("copied")).toInt();
    r.updated = o.value(key("updated")).toInt();
    r.deleted = o.value(key("deleted")).toInt();
    r.skipped = o.value(key("skipped")).toInt();
    r.errors = o.value(key("errors")).toInt();
    r.bytes = number(o, "bytes");
    r.durationMs = number(o, "durationMs");
    return r;
}

} // namespace Wire
