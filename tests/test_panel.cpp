#include "PanelBackend.h"
#include "PanelInspector.h"
#include <QLockFile>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class PanelTests : public QObject {
    Q_OBJECT
    QTemporaryDir config;
    QString path() const { return config.path() + "/dev-island/items.json"; }
    QByteArray write(const QJsonArray &items) {
        const auto data = QJsonDocument(QJsonObject{{"schemaVersion", 1}, {"items", items}}).toJson();
        QFile file(path());
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(data) != data.size())
            qFatal("Could not write fixture");
        return data;
    }
    QJsonObject shortcut(QString id = "terminal") const {
        return {{"id", id}, {"label", "Terminal"}, {"kind", "command"},
                {"target", "konsole"}, {"arguments", QJsonArray{"--workdir", "/tmp/a b"}}};
    }
private slots:
    void initTestCase() {
        QVERIFY(config.isValid());
        qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
        QVERIFY(QDir().mkpath(config.path() + "/dev-island"));
    }
    void init() { QFile::remove(path()); }
    void legacyUpgradeOnlyDetectsActivePanelProfileLeases() {
        QTemporaryDir profiles;
        const auto profile = [&](const QString &role, bool installed) {
            auto options = installed ? NativeAppSession::installedOptions("editor.desktop", "Editor", true)
                                     : NativeAppSession::webOptions("youtube", true);
            options.role = role;
            options.profileRoot = profiles.filePath(installed ? "installed-apps" : "embedded-web");
            NativeAppSession session(path(), options);
            const auto directory = session.profilePath();
            QDir().mkpath(directory);
            return directory + "/.island.lock";
        };
        write({QJsonObject{{"kind", "embedded"}, {"target", "editor.desktop"}, {"label", "Editor"}}});
        const auto discover = [&](bool installed) {
            return legacyPanelClients(path(), profiles.path(), QCoreApplication::applicationPid(), installed);
        };
        QLockFile floating(profile("floating", false)), youtube(profile("panel", false)), editor(profile("panel", true));
        QVERIFY(floating.tryLock());
        QVERIFY(discover(true).isEmpty());
        QVERIFY(youtube.tryLock());
        QCOMPARE(discover(false), QStringList{"YouTube"});
        youtube.unlock();
        QVERIFY(editor.tryLock());
        QVERIFY(discover(false).isEmpty());
        QCOMPARE(discover(true), QStringList{"Editor"});
        editor.unlock();
        QFile stale(profile("panel", false));
        QVERIFY(stale.open(QIODevice::WriteOnly)); stale.write("1\n"); stale.close();
        QVERIFY(discover(true).isEmpty());
    }
    void missingFileIsNeverCreated() {
        PanelBackend panel;
        QVERIFY(panel.hasError());
        QVERIFY(!QFile::exists(path()));
    }
    void readsSharedConfigWithoutChangingBytes() {
        const auto before = write({shortcut()});
        PanelBackend panel;
        QVERIFY(!panel.hasError());
        QCOMPARE(panel.entries().size(), 1);
        QVERIFY(panel.activate("terminal", true));
        QCOMPARE(panel.status(), "Would open: konsole");
        QFile file(path()); QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), before);
    }
    void activationSeesLatestAtomicConfiguration() {
        write({shortcut()});
        PanelBackend panel;
        write({shortcut("replacement")});
        QVERIFY(!panel.activate("terminal", true));
        QVERIFY(panel.hasError());
        QVERIFY(panel.activate("replacement", true));
    }
    void corruptOrDuplicateConfigClearsStaleEntries() {
        write({shortcut()});
        PanelBackend panel;
        const auto before = write({shortcut(), shortcut()});
        QVERIFY(!panel.reload());
        QVERIFY(panel.entries().isEmpty());
        QVERIFY(!panel.activate("terminal", true));
        QFile file(path()); QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), before);
    }
    void unsafeUrlIsRejected() {
        auto item = shortcut();
        item["kind"] = "url"; item["target"] = "file:///tmp/test"; item["arguments"] = QJsonArray{};
        write({item});
        PanelBackend panel;
        QVERIFY(panel.hasError());
        QVERIFY(panel.entries().isEmpty());
    }
};
QTEST_GUILESS_MAIN(PanelTests)
#include "test_panel.moc"
