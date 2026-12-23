// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "history.hpp"
#include "i18n.hpp"
#include "ipc.hpp"
#include "notifier.hpp"
#include "syncengine.hpp"
#include "syncmanager.hpp"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::cout << "FAIL line " << __LINE__ << ": " #c << std::endl; ++fails; } } while (0)

// Minimal stand-in for the Plasma notification service.
class FakeNotifications : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")
public:
    struct Call { uint replaces; QString summary; QString body; QStringList actions; int timeout; };
    QList<Call> calls;
    uint next = 0;
public slots:
    uint Notify(const QString&, uint replaces, const QString&, const QString& summary, const QString& body,
                const QStringList& actions, const QVariantMap&, int timeout)
    {
        calls.append({replaces, summary, body, actions, timeout});
        return replaces ? replaces : ++next;
    }
};

static void pump(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("orangesync-test");
    QCoreApplication::setApplicationName("plasmatest");
    QStandardPaths::setTestModeEnabled(true);
    I18n::instance().setLanguage(I18n::Lang::EN);

    // ---- history
    {
        const QUuid id = QUuid::createUuid();
        History::remove(id);
        CHECK(History::load(id).isEmpty());
        SyncResult r;
        r.ok = true;
        r.copied = 3;
        r.bytes = 5'000'000'000LL; // beyond 32 bits
        r.durationMs = 1234;
        const QDateTime now(QDate(2026, 12, 22), QTime(12, 0));
        History::append(id, "Docs", r, 500, now.addDays(-1));
        r.ok = false;
        r.errors = 2;
        r.bytes = 10;
        r.message = "boom";
        History::append(id, "Docs", r, 500, now);
        { QFile f(History::filePath(id)); f.open(QIODevice::Append); f.write("{ damaged\n\n"); }
        auto e = History::load(id);
        CHECK(e.size() == 2);
        CHECK(e[0].bytes == 5'000'000'000LL && e[0].copied == 3 && e[0].ok && e[0].profileName == "Docs");
        CHECK(!e[1].ok && e[1].errors == 2 && e[1].message == "boom");
        const auto days = History::perDay(e, 7, now.date());
        CHECK(days.size() == 7);
        CHECK(days[6].runs == 1 && days[6].failedRuns == 1 && days[6].bytes == 10);
        CHECK(days[5].runs == 1 && days[5].failedRuns == 0 && days[5].bytes == 5'000'000'000LL);
        CHECK(days[0].runs == 0);
        CHECK(History::perDay(e, 7, now.date().addDays(30))[6].runs == 0);
        r.message = QString(400, 'x');
        for (int i = 0; i < 1200; ++i)
            History::append(id, "Docs", r, 100, now.addSecs(i));
        const auto trimmed = History::load(id);
        CHECK(trimmed.size() >= 100 && trimmed.size() <= 151);
        CHECK(trimmed.last().time == now.addSecs(1199));
        History::remove(id);
        CHECK(!QFile::exists(History::filePath(id)));
    }

    // ---- commands between instances
    {
        using K = Ipc::Command::Kind;
        QByteArray data = Ipc::encode({K::SyncPath, "/home/u/Zdjęcia i filmy"}) + Ipc::encode({K::SyncProfile, "Docs"})
                          + Ipc::encode({K::Show, {}}) + Ipc::encode({K::Show, "tok-1"}) + "garbage\nsync-path\t\n";
        const auto c = Ipc::decode(data);
        CHECK(c.size() == 4);
        CHECK(c[0].kind == K::SyncPath && c[0].argument == "/home/u/Zdjęcia i filmy");
        CHECK(c[1].kind == K::SyncProfile && c[1].argument == "Docs");
        CHECK(c[2].kind == K::Show && c[2].argument.isEmpty());
        CHECK(c[3].kind == K::Show && c[3].argument == "tok-1");
    }

    // ---- which profile covers a folder
    {
        QTemporaryDir td;
        QDir().mkpath(td.path() + "/docs/work/2026");
        QDir().mkpath(td.path() + "/docsOther");
        QFile::link(td.path() + "/docs", td.path() + "/link");
        SyncManager mgr;
        SyncProfile a;
        a.name = "Docs";
        a.localPath = td.path() + "/docs";
        a.enabled = false;
        SyncProfile b;
        b.name = "Work";
        b.localPath = td.path() + "/docs/work";
        b.enabled = false;
        mgr.addProfile(a);
        mgr.addProfile(b);
        CHECK(mgr.profileForPath(td.path() + "/docs") == a.id);
        CHECK(mgr.profileForPath(td.path() + "/docs/work/2026") == b.id); // deepest wins
        CHECK(mgr.profileForPath(td.path() + "/docs/") == a.id);
        CHECK(mgr.profileForPath(td.path() + "/link/work") == b.id);      // through a symlink
        CHECK(mgr.profileForPath(td.path() + "/docsOther").isNull());     // prefix of the name is not enough
        CHECK(mgr.profileForPath(td.path()).isNull());
        CHECK(mgr.profileByName("wORk") == b.id);
        CHECK(mgr.profileByName(a.id.toString(QUuid::WithoutBraces)) == a.id);
        CHECK(mgr.profileByName("nope").isNull());
        mgr.removeProfile(a.id);
        mgr.removeProfile(b.id);
    }

    // ---- notifications (needs a session bus: dbus-run-session ./plasma_test)
    if (!QDBusConnection::sessionBus().isConnected()) {
        std::cout << "notification tests skipped: no session bus" << std::endl;
    } else {
        const QString service = "org.orangesync.TestNotifications";
        Notifier n(nullptr, QDBusConnection::sessionBus(), service);
        CHECK(!n.send("t", "b", false, {})); // no server registered -> caller uses the fallback
        QDBusConnection server = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "fake-server");
        FakeNotifications fake;
        CHECK(server.registerObject("/org/freedesktop/Notifications", &fake, QDBusConnection::ExportAllSlots));
        CHECK(server.registerService(service));
        QStringList invoked;
        QObject::connect(&n, &Notifier::actionInvoked, [&](const QString& k) { invoked << k; });
        const auto emitSignal = [&](const char* name, const QVariantList& args) {
            QDBusMessage m = QDBusMessage::createSignal("/org/freedesktop/Notifications",
                                                        "org.freedesktop.Notifications", name);
            m.setArguments(args);
            server.send(m);
            pump(150);
        };
        CHECK(n.send("Done", "a <b> & c", false, {"default", "Open"}));
        pump(200);
        CHECK(n.send("Done again", "x", false, {"default", "Open"}));
        pump(200);
        CHECK(n.send("Failed", "y", true, {"default", "Open", "log", "Show log"}));
        pump(200);
        CHECK(fake.calls.size() == 3);
        if (fake.calls.size() == 3) {
            CHECK(fake.calls[0].replaces == 0 && fake.calls[0].body == "a &lt;b&gt; &amp; c");
            CHECK(fake.calls[1].replaces == 1);                               // status messages replace each other
            CHECK(fake.calls[2].replaces == 0 && fake.calls[2].timeout == 0); // errors stay on screen
            CHECK(fake.calls[2].actions.size() == 4);
        }
        emitSignal("ActionInvoked", {QVariant::fromValue(99u), QStringLiteral("log")}); // not ours
        CHECK(invoked.isEmpty());
        emitSignal("ActivationToken", {QVariant::fromValue(2u), QStringLiteral("abc")});
        emitSignal("ActionInvoked", {QVariant::fromValue(2u), QStringLiteral("log")});
        CHECK(invoked == QStringList{"log"});
        CHECK(qgetenv("XDG_ACTIVATION_TOKEN") == "abc");
        emitSignal("NotificationClosed", {QVariant::fromValue(2u), QVariant::fromValue(2u)});
        emitSignal("ActionInvoked", {QVariant::fromValue(2u), QStringLiteral("log")});
        CHECK(invoked.size() == 1);
        QDBusConnection::disconnectFromBus("fake-server");
    }

    std::cout << (fails ? "FAILED" : "ALL PLASMA TESTS PASSED") << " (" << fails << " failures)" << std::endl;
    return fails ? 1 : 0;
}

#include "plasma_test.moc"
