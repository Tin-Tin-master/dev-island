#include "DesktopApps.h"
#include "Backend.h"
#include <QDBusConnection>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>
#include <QtTest>

class ActivationService : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Application")
public:
    int activations = 0;
public slots:
    void Activate(const QVariantMap &) { ++activations; }
};

class DesktopTests : public QObject {
    Q_OBJECT
    QTemporaryDir fixture;
    QTemporaryDir busDirectory{QDir::tempPath() + "/di-bus-XXXXXX"};
    QProcess busDaemon;
    QString user, system, config;
    bool privateBusAvailable = false;
    QStringList locations() const { return {user, system}; }
    QString recorder() const { return QStringLiteral(ISLAND_DESKTOP_RECORDER); }
    QString write(const QString &root, const QString &relative, const QString &body) {
        const auto path = root + "/applications/" + relative;
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(body.toUtf8()) != body.toUtf8().size()) qFatal("Fixture write failed");
        return path;
    }
    QString entry(const QString &name, const QString &extra = {}) const {
        return "[Desktop Entry]\nType=Application\nName=" + name + "\nExec=\"" + recorder() + "\"\n" + extra;
    }
    bool contains(const DesktopApps::ScanResult &result, const QString &id) {
        for (const auto &app : result.applications) if (app.id == id) return true;
        return false;
    }
private slots:
    void initTestCase() {
        QVERIFY(fixture.isValid());
        QVERIFY(busDirectory.isValid());
        user = fixture.filePath("user"); system = fixture.filePath("system"); config = fixture.filePath("config");
        qputenv("XDG_DATA_HOME", user.toUtf8()); qputenv("XDG_DATA_DIRS", system.toUtf8());
        qputenv("XDG_CONFIG_HOME", config.toUtf8()); qputenv("XDG_CURRENT_DESKTOP", "KDE");
        // NixOS' default --session config can refer to host /etc files that do
        // not exist in a build sandbox. This private bus has its own complete
        // configuration and short, unique socket path; no host config/services.
        const auto address = "unix:path=" + QUrl::toPercentEncoding(busDirectory.filePath("bus"), "/");
        const auto busConfig = busDirectory.filePath("bus.conf");
        QFile configFile(busConfig);
        QVERIFY(configFile.open(QIODevice::WriteOnly));
        const QByteArray xml = "<busconfig>\n<type>session</type>\n<auth>EXTERNAL</auth>\n<listen>" + address
            + "</listen>\n<policy context=\"default\">\n<allow own=\"*\"/>\n"
              "<allow send_destination=\"*\"/>\n<allow receive_sender=\"*\"/>\n</policy>\n</busconfig>\n";
        QCOMPARE(configFile.write(xml), xml.size()); configFile.close();
        busDaemon.start("dbus-daemon", {"--config-file=" + busConfig, "--nofork", "--print-address=1"});
        QVERIFY2(busDaemon.waitForStarted(), qPrintable(busDaemon.errorString()));
        if (busDaemon.waitForReadyRead(5000)) {
            const auto address = busDaemon.readLine().trimmed(); QVERIFY(!address.isEmpty());
            qputenv("DBUS_SESSION_BUS_ADDRESS", address);
            privateBusAvailable = true;
        } else {
            const auto error = busDaemon.readAllStandardError();
            const bool socketDenied = (error.contains("Failed to open socket") || error.contains("Failed to bind socket"))
                && (error.contains("Operation not permitted") || error.contains("Permission denied"));
            const auto diagnostic = "Private D-Bus failed with its explicit test config.\n" + error
                + "\nProcess: " + busDaemon.errorString().toUtf8();
            QVERIFY2(socketDenied, diagnostic.constData());
            qputenv("DBUS_SESSION_BUS_ADDRESS", ("unix:path=" + fixture.filePath("unavailable-bus")).toUtf8());
        }
    }
    void init() {
        QDir(user).removeRecursively(); QDir(system).removeRecursively(); QDir(config).removeRecursively();
        QVERIFY(QDir().mkpath(user + "/applications")); QVERIFY(QDir().mkpath(system + "/applications"));
    }
    void cleanupTestCase() {
        if (busDaemon.state() == QProcess::NotRunning) return;
        busDaemon.terminate(); if (!busDaemon.waitForFinished(3000)) { busDaemon.kill(); busDaemon.waitForFinished(); }
    }
    void xdgPrecedenceVisibilityAndNestedIds() {
        write(system, "same.desktop", entry("System"));
        write(user, "same.desktop", entry("User override"));
        write(system, "hidden.desktop", entry("Hidden system"));
        write(user, "hidden.desktop", "[Desktop Entry]\nHidden=true\n");
        write(user, "nodisplay.desktop", entry("NoDisplay", "NoDisplay=true\n"));
        write(user, "other.desktop", entry("Other desktop", "OnlyShowIn=GNOME;\n"));
        write(user, "kde.desktop", entry("KDE", "OnlyShowIn=KDE;\n"));
        write(user, "missing.desktop", entry("Missing", "TryExec=dev-island-nonexistent-fixture-binary\n"));
        write(user, "folder/nested.desktop", entry("Nested"));
        write(user, "link.desktop", "[Desktop Entry]\nType=Link\nName=Link\nURL=https://example.org\n");
        const auto result = DesktopApps::scan(locations());
        QCOMPARE(result.applications.size(), 3);
        QVERIFY(contains(result, "same.desktop")); QVERIFY(contains(result, "kde.desktop"));
        QVERIFY(contains(result, "folder-nested.desktop"));
        QCOMPARE(DesktopApps::resolve("same.desktop", locations())->name, "User override");
        QVERIFY(!DesktopApps::resolve("hidden.desktop", locations()));
        QVERIFY(!DesktopApps::resolve("../same.desktop", locations()));
        QVERIFY(!DesktopApps::resolve("/tmp/same.desktop", locations()));
    }
    void profileSymlinksAndIconsAreReadWithoutLaunching() {
        const auto profile = fixture.filePath("profile-share"); QDir(profile).removeRecursively();
        write(profile, "profile.desktop", entry("Profile application", "Icon=utilities-terminal\n"));
        QDir().rmdir(system + "/applications");
        QVERIFY(QFile::link(profile + "/applications", system + "/applications"));
        const auto result = DesktopApps::scan(locations());
        QCOMPARE(result.applications.size(), 1);
        QCOMPARE(result.applications.first().iconName, "utilities-terminal");
        const auto icon = fixture.filePath("icon.png");
        write(user, "fileicon.desktop", entry("File icon", "Icon=" + icon + "\n"));
        const auto app = DesktopApps::resolve("fileicon.desktop", locations()); QVERIFY(app);
        QVERIFY(app->iconSource.startsWith("file:")); QVERIFY(app->iconSource.endsWith("icon.png"));
    }
    void desktopIdSurvivesReplacementAndRemovalKeepsShortcut() {
        write(user, "app.desktop", entry("Installed app"));
        Backend backend(fixture.filePath("items.json"), true);
        QFile originalFile(fixture.filePath("items.json")); QVERIFY(originalFile.open(QIODevice::ReadOnly));
        const auto originalBytes = originalFile.readAll(); originalFile.close();
        QVERIFY(backend.saveItem({{"label", "My app"}, {"kind", "desktop"}, {"target", "app.desktop"}, {"arguments", QStringList{}}}));
        QFile backup(fixture.filePath("items.json.before-desktop.bak")); QVERIFY(backup.open(QIODevice::ReadOnly));
        QCOMPARE(backup.readAll(), originalBytes);
        const auto id = backend.items()->items().last().id;
        QCOMPARE(backend.items()->items().last().target, "app.desktop");
        write(user, "app.desktop", entry("Updated app", "Icon=updated-icon\n"));
        backend.refreshApplications();
        QTRY_VERIFY(!backend.applicationsLoading());
        QCOMPARE(backend.entries().last().toMap()["iconName"].toString(), "updated-icon");
        auto original = backend.entries().last().toMap(), changed = original;
        changed["label"] = "Renamed app";
        QVERIFY(backend.saveItem(changed, original)); // presentation-only icon fields do not cause conflicts
        QVERIFY(QFile::remove(user + "/applications/app.desktop"));
        const auto result = DesktopApps::launch("app.desktop", locations()); QVERIFY(!result.ok);
        QVERIFY(backend.reload()); QCOMPARE(backend.count(), 5);
        QVERIFY(backend.removeItem(id, backend.entries().last().toMap()));
        QCOMPARE(backend.count(), 4);
    }
    void embeddedShortcutOpensItsOwnPageAndTracksRemoval() {
        const auto path = write(user,"embedded.desktop","[Desktop Entry]\nType=Application\nName=Example\n"
            "Icon=test-icon\nPath="+fixture.path()+"\nExec=\""+recorder()+"\" \"two words\" %c %k %i %% %U\n");
        const auto app = DesktopApps::resolve("embedded.desktop",locations());
        QVERIFY(app);
        const auto command = DesktopApps::embeddedCommand(*app);
        QVERIFY2(command.error.isEmpty(),qPrintable(command.error));
        QCOMPARE(command.program,recorder());
        QCOMPARE(command.directory,fixture.path());
        QCOMPARE(command.arguments,QStringList({"two words","Example",path,"--icon","test-icon","%"}));
        Backend backend(fixture.filePath("embedded-items.json"),true);
        QVERIFY(backend.addItem("Example","embedded",app->id,{}));
        const auto id = backend.items()->items().last().id;
        QSignalSpy navigation(&backend,&Backend::embeddedAppRequested);
        QVERIFY(backend.activate(id));
        QCOMPARE(navigation.size(),1);
        QCOMPARE(navigation.first().first().toString(),id);
        auto *session = qobject_cast<NativeAppSession *>(backend.embeddedAppFor(id));
        QVERIFY(session);
        QCOMPARE(backend.embeddedAppFor(id),session);
        QCOMPARE(session->service(),app->id);
        QCOMPARE(session->applicationName(),QString("Example"));
        auto expected = QStringList{"--",recorder()} + command.arguments;
        QCOMPARE(session->launchPlan()["arguments"].toStringList(),expected);
        QVERIFY(session->socketName().startsWith("wayland-di-app-"));
        QVERIFY(!session->running());
        QVERIFY(backend.removeItem(id));
        QVERIFY(!backend.embeddedAppFor(id));
    }
    void gioLaunchPreservesQuotingFieldCodesAndWorkingDirectory() {
        const auto output = fixture.filePath("argv.json"); QFile::remove(output);
        const auto working = fixture.filePath("working folder"); QVERIFY(QDir().mkpath(working));
        const auto path = write(user, "argv.desktop", "[Desktop Entry]\nType=Application\nName=Launch Fixture\nIcon=utilities-terminal\nPath="
            + working + "\nExec=\"" + recorder() + "\" --record \"" + output + "\" \"a folder\" %c %k %i %% %u %U %f %F\n");
        const auto result = DesktopApps::launch("argv.desktop", locations());
        QVERIFY2(result.ok, qPrintable(result.error)); QTRY_VERIFY(QFileInfo::exists(output));
        QFile file(output); QVERIFY(file.open(QIODevice::ReadOnly));
        const auto document = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(document["directory"].toString(), working);
        QCOMPARE(document["arguments"].toArray(), QJsonArray({"a folder", "Launch Fixture", path, "--icon", "utilities-terminal", "%"}));
    }
    void gioUsesTheDesktopTerminalSetting() {
        const auto output = fixture.filePath("terminal.json"); QFile::remove(output);
        const auto bin = fixture.filePath("fake-bin"); QVERIFY(QDir().mkpath(bin));
        for (const auto *name : {"xdg-terminal-exec", "konsole", "xterm"}) {
            QFile terminal(bin + '/' + QLatin1String(name)); QVERIFY(terminal.open(QIODevice::WriteOnly));
            terminal.write(("#!/bin/sh\nexec \"" + recorder() + "\" --record \"" + output + "\" \"$@\"\n").toUtf8());
            terminal.close(); QVERIFY(terminal.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        }
        const auto oldPath = qgetenv("PATH"); qputenv("PATH", bin.toUtf8());
        write(user, "terminal.desktop", entry("Terminal app", "Terminal=true\n"));
        const auto app = DesktopApps::resolve("terminal.desktop",locations()); QVERIFY(app);
        const auto embedded = DesktopApps::embeddedCommand(*app);
        const auto result = DesktopApps::launch("terminal.desktop", locations()); qputenv("PATH", oldPath);
        QCOMPARE(embedded.program,bin+"/konsole");
        QCOMPARE(embedded.arguments,QStringList({"--separate","-e",recorder()}));
        QVERIFY2(result.ok, qPrintable(result.error)); QTRY_VERIFY(QFileInfo::exists(output));
        QFile file(output); QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(QJsonDocument::fromJson(file.readAll()).object()["arguments"].toArray().contains(recorder()));
    }
    void gioActivatesDbusApplications() {
        if (!privateBusAvailable) QSKIP("This execution environment denies private D-Bus sockets; run this case on the NixOS target.");
        auto bus = QDBusConnection::connectToBus(QString::fromUtf8(qgetenv("DBUS_SESSION_BUS_ADDRESS")), "desktop-test-bus");
        QVERIFY(bus.isConnected()); QVERIFY(bus.registerService("org.example.DevIslandFixture"));
        ActivationService service;
        QVERIFY(bus.registerObject("/org/example/DevIslandFixture", &service, QDBusConnection::ExportAllSlots));
        write(user, "org.example.DevIslandFixture.desktop", entry("D-Bus app", "DBusActivatable=true\n"));
        auto future = QtConcurrent::run([roots = locations()] { return DesktopApps::launch("org.example.DevIslandFixture.desktop", roots); });
        QTRY_VERIFY_WITH_TIMEOUT(future.isFinished(), 10000);
        QVERIFY2(future.result().ok, qPrintable(future.result().error));
        QTRY_COMPARE(service.activations, 1);
        bus.unregisterObject("/org/example/DevIslandFixture"); bus.unregisterService("org.example.DevIslandFixture");
        QDBusConnection::disconnectFromBus("desktop-test-bus");
    }
    void missingApplicationReportsAsyncFailure() {
        write(user, "missing-after-save.desktop", entry("Soon gone"));
        Backend backend(fixture.filePath("async-items.json"), false);
        QVERIFY(backend.saveItem({{"label", "Soon gone"}, {"kind", "desktop"}, {"target", "missing-after-save.desktop"}, {"arguments", QStringList{}}}));
        const auto id = backend.items()->items().last().id;
        QVERIFY(QFile::remove(user + "/applications/missing-after-save.desktop"));
        QSignalSpy failed(&backend, &Backend::activationFailed);
        QVERIFY(backend.activate(id));
        QTRY_COMPARE(failed.count(), 1); QVERIFY(backend.hasError());
    }
};
QTEST_GUILESS_MAIN(DesktopTests)
#include "test_desktop_apps.moc"
