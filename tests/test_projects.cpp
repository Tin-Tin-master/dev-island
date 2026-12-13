#include "Backend.h"
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <memory>
#include <QtTest>

class ProjectUrlHandler : public QObject {
    Q_OBJECT
public:
    QList<QUrl> urls;
public slots:
    void capture(const QUrl &url) { urls.append(url); }
};

class ProjectTests : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> work;
    QString path, folder, output;
    ProjectUrlHandler handler;
    QString recorder() const { return QStringLiteral(ISLAND_PROJECT_RECORDER); }
    QVariantMap draft() const {
        return {{"label", "My project"}, {"kind", "project"}, {"target", folder}, {"group", "Development"},
            {"arguments", QStringList{"one spaced argument", "literal\"quote", "$(do-nothing)"}},
            {"project", QVariantMap{{"ide", recorder()}, {"terminal", recorder()},
                {"repositoryUrl", "https://example.org/repository"}, {"notesUrl", "https://example.org/notes"}}}};
    }
    QByteArray bytes(const QString &name) {
        QFile file(name); if (!file.open(QIODevice::ReadOnly)) return {};
        return file.readAll();
    }
private slots:
    void init() {
        work = std::make_unique<QTemporaryDir>(); QVERIFY(work->isValid());
        path = work->filePath("items.json"); folder = work->filePath("project with spaces"); output = work->filePath("record.json");
        QVERIFY(QDir().mkpath(folder)); qputenv("DEV_ISLAND_TEST_RECORD_PATH", output.toUtf8());
        handler.urls.clear();
        for (const auto *scheme : {"file", "https", "http"}) QDesktopServices::setUrlHandler(scheme, &handler, "capture");
    }
    void cleanup() {
        for (const auto *scheme : {"file", "https", "http"}) QDesktopServices::unsetUrlHandler(scheme);
        qunsetenv("DEV_ISLAND_TEST_RECORD_PATH"); work.reset();
    }
    void legacyConfigIsUnchangedAndProjectBackupRoundTrips() {
        Backend backend(path, true); const auto original = bytes(path);
        Backend loaded(path, true); QCOMPARE(bytes(path), original);
        QVERIFY(backend.saveItem(draft()));
        QCOMPARE(bytes(path + ".before-projects.bak"), original);
        QCOMPARE(backend.count(), 5);
        Backend reloaded(path, true);
        const auto item = reloaded.items()->items().last();
        QCOMPARE(item.kind, "project"); QCOMPARE(item.target, folder); QCOMPARE(item.group, "Development");
        QCOMPARE(item.project.ide, recorder()); QCOMPARE(item.project.notesUrl, "https://example.org/notes");
        QCOMPARE(item.arguments, QStringList({"one spaced argument", "literal\"quote", "$(do-nothing)"}));
        QVERIFY(reloaded.renameGroup("Development", "Code", {item.id}));
        QCOMPARE(reloaded.items()->items().last().project.toJson(), item.project.toJson());
    }
    void ideGetsLiteralArgumentsAndTheProjectWorkingDirectory() {
        Backend backend(path, false); QVERIFY(backend.saveItem(draft()));
        const auto id = backend.items()->items().last().id;
        QVERIFY(backend.activateProject(id, "ide"));
        QTRY_VERIFY(QFileInfo::exists(output));
        const auto record = QJsonDocument::fromJson(bytes(output)).object();
        QCOMPARE(record["directory"].toString(), folder);
        QCOMPARE(record["arguments"].toArray(), QJsonArray({"one spaced argument", "literal\"quote", "$(do-nothing)", folder}));
    }
    void terminalGetsKonsoleWorkdirAsSeparateArguments() {
        Backend backend(path, false); QVERIFY(backend.saveItem(draft()));
        QVERIFY(backend.activateProject(backend.items()->items().last().id, "terminal"));
        QTRY_VERIFY(QFileInfo::exists(output));
        const auto record = QJsonDocument::fromJson(bytes(output)).object();
        QCOMPARE(record["arguments"].toArray(), QJsonArray({"--workdir", folder}));
        QCOMPARE(record["directory"].toString(), folder);
    }
    void folderAndLinksAreUrlsAndActivationUsesCurrentConfig() {
        Backend first(path, false); QVERIFY(first.saveItem(draft()));
        const auto id = first.items()->items().last().id;
        QVERIFY(first.activate(id)); QCOMPARE(handler.urls.last().toLocalFile(), folder);
        Backend other(path, false); const auto original = other.entries().last().toMap(); auto changed = original;
        auto settings = changed["project"].toMap(); settings["repositoryUrl"] = "https://example.org/new-repository";
        changed["project"] = settings; QVERIFY(other.saveItem(changed, original));
        QVERIFY(first.activateProject(id, "repository")); QCOMPARE(handler.urls.last(), QUrl("https://example.org/new-repository"));
        QVERIFY(first.activateProject(id, "notes")); QCOMPARE(handler.urls.last(), QUrl("https://example.org/notes"));
        QCOMPARE(first.folderPath(QUrl::fromLocalFile(folder + "/a # percent%")), folder + "/a # percent%");
        QVERIFY(first.folderPath(QUrl("https://example.org/path")).isEmpty());
    }
    void unavailableFolderKeepsProjectAndRemoteLinks() {
        Backend backend(path, false); QVERIFY(backend.saveItem(draft()));
        const auto id = backend.items()->items().last().id;
        QVERIFY(QDir(folder).removeRecursively());
        QVERIFY(!backend.activateProject(id, "ide")); QVERIFY(backend.hasError());
        QVERIFY(!backend.activate(id));
        QCOMPARE(backend.count(), 5);
        QVERIFY(backend.activateProject(id, "repository")); QCOMPARE(handler.urls.size(), 1);
        const auto original = backend.entries().last().toMap(); auto renamed = original; renamed["label"] = "Offline project";
        QVERIFY(backend.saveItem(renamed, original));
        QVERIFY(backend.removeItem(id, backend.entries().last().toMap())); QCOMPARE(backend.count(), 4);
    }
    void invalidProjectsCannotMutateConfig() {
        Backend backend(path, false); const auto original = bytes(path);
        auto bad = draft(); bad["target"] = "relative/project"; QVERIFY(!backend.saveItem(bad));
        bad = draft(); bad["target"] = work->filePath("absent-folder"); QVERIFY(!backend.saveItem(bad));
        for (const auto &url : {"javascript:alert(1)", "file:///tmp/notes", "https://user:password@example.org"}) {
            bad = draft(); auto settings = bad["project"].toMap(); settings["notesUrl"] = url; bad["project"] = settings;
            QVERIFY(!backend.saveItem(bad));
        }
        bad = draft(); auto settings = bad["project"].toMap(); settings["ide"] = 42; bad["project"] = settings;
        QVERIFY(!backend.saveItem(bad)); QCOMPARE(bytes(path), original);
        QVERIFY(QDir().mkdir(path + ".before-projects.bak")); QVERIFY(!backend.saveItem(draft())); QCOMPARE(bytes(path), original);
    }
    void disabledUnknownMissingAndPreviewActionsAreHandled() {
        Backend backend(path, false); auto value = draft(); auto settings = value["project"].toMap();
        settings["ide"] = ""; settings["terminal"] = ""; settings["notesUrl"] = ""; value["project"] = settings;
        QVERIFY(backend.saveItem(value)); const auto id = backend.items()->items().last().id;
        QVERIFY(!backend.activateProject(id, "ide")); QVERIFY(!backend.activateProject(id, "terminal"));
        QVERIFY(!backend.activateProject(id, "notes")); QVERIFY(!backend.activateProject(id, "delete"));
        QVERIFY(!backend.activateProject("github", "folder")); QVERIFY(!backend.activateProject("absent", "folder"));
        QVERIFY(backend.activateProject(id, "repository", true)); QVERIFY(handler.urls.isEmpty());
        const auto original = backend.entries().last().toMap(); value = original; settings = value["project"].toMap();
        settings["ide"] = work->filePath("missing-ide"); value["project"] = settings;
        QVERIFY(backend.saveItem(value, original)); QVERIFY(!backend.activateProject(id, "ide")); QVERIFY(backend.hasError());
    }
    void staleProjectEditsCannotOverwriteNewLinks() {
        Backend first(path, true); QVERIFY(first.saveItem(draft())); Backend second(path, true);
        const auto original = first.entries().last().toMap(); auto newer = original, stale = original;
        auto settings = newer["project"].toMap(); settings["notesUrl"] = "https://example.org/new-notes"; newer["project"] = settings;
        QVERIFY(second.saveItem(newer, original)); stale["label"] = "Old editor";
        QVERIFY(!first.saveItem(stale, original)); QVERIFY(first.reload());
        QCOMPARE(first.items()->items().last().project.notesUrl, "https://example.org/new-notes");
    }
};
QTEST_MAIN(ProjectTests)
#include "test_projects.moc"
