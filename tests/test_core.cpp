#include "UtilityStore.h"
#include <QProcess>
#include <QSettings>
#include <QDateTime>
#include "Backend.h"
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtTest>

class CoreTests final : public QObject {
    Q_OBJECT
    bool assign(Backend &backend, const QString &id, const QString &group) {
        for (const auto &entry : backend.entries()) {
            const auto original = entry.toMap();
            if (original.value("id").toString() != id) continue;
            auto draft = original; draft["group"] = group;
            return backend.saveItem(draft, original);
        }
        return false;
    }
private slots:
    void localGitSummaryCountsFilesWithoutExposingNames() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto repo = dir.filePath("project");
        QVERIFY(QDir().mkpath(repo));
        UtilityStore store(dir.filePath("utilities.ini"));
        QSignalSpy results(&store, &UtilityStore::gitSummary);
        auto run = [&](const QStringList &args) {
            QProcess git;
            git.setWorkingDirectory(repo);
            git.start("git", args);
            return git.waitForFinished(5000) && git.exitCode() == 0;
        };
        store.inspectGit(repo);
        QTRY_COMPARE(results.count(), 1);
        QVERIFY(results.takeFirst().at(1).toString().contains("No readable Git"));
        QVERIFY(run({"init", "--initial-branch=fixture"}));
        store.inspectGit(repo);
        QTRY_COMPARE(results.count(), 1);
        QCOMPARE(results.takeFirst().at(1).toString(), "fixture · 0 staged · 0 modified · 0 untracked");
        QFile tracked(repo + "/private file");
        QVERIFY(tracked.open(QIODevice::WriteOnly)); tracked.write("first"); tracked.close();
        QVERIFY(run({"add", "private file"}));
        QVERIFY(run({"-c", "user.name=Test", "-c", "user.email=test@example.invalid", "-c", "commit.gpgSign=false",
                     "-c", "core.hooksPath=/dev/null", "commit", "-m", "fixture"}));
        QVERIFY(tracked.open(QIODevice::Append)); tracked.write("more"); tracked.close();
        QFile staged(repo + "/Confidential");
        QVERIFY(staged.open(QIODevice::WriteOnly)); staged.close();
        QVERIFY(run({"add", "Confidential"}));
        QFile untracked(repo + "/name with\na line break");
        QVERIFY(untracked.open(QIODevice::WriteOnly)); untracked.close();
        store.inspectGit(repo);
        QTRY_COMPARE(results.count(), 1);
        QCOMPARE(results.takeFirst().at(1).toString(), "fixture · 1 staged · 1 modified · 1 untracked");
    }
    void toolsPersistAcrossModesAndDeliverDueReminderOnce() {
        QTemporaryDir dir;
        const auto file = dir.filePath("tools.ini");
        UtilityStore panel(file), floating(file);
        QVERIFY(panel.add("Pack charger", 5));
        floating.refresh();
        QCOMPARE(floating.tasks().size(), 1);
        const auto key = floating.tasks().first().toMap()["id"].toString();
        QVERIFY(floating.saveNote("Draft", ""));
        QVERIFY(!panel.saveNote("Stale edit", ""));
        QCOMPARE(panel.note(), QString("Draft"));
        QVERIFY(panel.stopwatch("start"));
        floating.refresh();
        QVERIFY(floating.started() > 0);
        QVERIFY(floating.stopwatch("pause"));
        QVERIFY(floating.stopwatch("reset"));

        QSettings settings(file, QSettings::IniFormat);
        auto task = settings.value("tasks/" + key).toMap();
        task["due"] = QDateTime::currentMSecsSinceEpoch() - 1;
        settings.setValue("tasks/" + key, task);
        settings.sync();
        QSignalSpy first(&panel, &UtilityStore::reminder), second(&floating, &UtilityStore::reminder);
        panel.setOwner(true);
        floating.setOwner(true);
        QTRY_COMPARE(first.size()+second.size(), 1);
        QTest::qWait(10);
        QCOMPARE(first.size()+second.size(), 1);
        {
            QLockFile reminderLock(file + ".reminders-lock");
            QVERIFY(reminderLock.tryLock(0));
            QVERIFY(!floating.finish(key));
        }
        QVERIFY(floating.finish(key));
        panel.refresh();
        QVERIFY(panel.tasks().isEmpty());
    }
    void fileShelfTransfersLocalReferencesWithoutChangingTheirTargets() {
        QTemporaryDir directory;
        const auto path = directory.filePath("shelf.ini");
        const auto fileUrl = QUrl::fromLocalFile(directory.filePath("շապիկ #1%.txt"));
        QFile original(fileUrl.toLocalFile());
        QVERIFY(original.open(QIODevice::WriteOnly));
        QCOMPARE(original.write("original"), 8);
        original.close();
        const auto folder = QUrl::fromLocalFile(directory.path());
        FileShelf panel(path), floating(path);
        QVERIFY(!panel.add({QUrl("https://example.test/q"), QUrl("file://remote/share")}));
        QVERIFY(panel.add({fileUrl, folder, fileUrl}));
        QCOMPARE(panel.entries().size(), 2);
        floating.refresh();
        QCOMPARE(panel.entries(), floating.entries());
        QVERIFY(floating.forget(fileUrl));
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("original"));
        panel.refresh();
        QCOMPARE(panel.entries().size(), 1);
        QCOMPARE(panel.entries().first().toMap().value("url").toUrl(), folder);
    }
    void imageConversionsSaveNewSiblingsAndRefuseIneligibleFiles() {
        QTemporaryDir dir;
        const auto source = dir.filePath("picture.png");
        QImage image(24, 20, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        image.setPixelColor(5, 5, Qt::red);
        QVERIFY(image.save(source));
        QFile original(source);
        QVERIFY(original.open(QIODevice::ReadOnly));
        const auto bytes = original.readAll();
        original.close();
        QFile collision(dir.filePath("picture (converted).jpg"));
        QVERIFY(collision.open(QIODevice::WriteOnly));
        collision.write("keep existing");
        collision.close();
        QFile oversized(dir.filePath("oversized.png"));
        QVERIFY(oversized.open(QIODevice::WriteOnly));
        QVERIFY(oversized.resize(33 * 1024 * 1024));
        oversized.close();

        const auto imageUrl = QUrl::fromLocalFile(source);
        const auto huge = QUrl::fromLocalFile(oversized.fileName());
        const auto other = QUrl::fromLocalFile(collision.fileName());
        FileShelf shelf(dir.filePath("shelf.ini"));
        QVERIFY(!shelf.isConvertibleImage(imageUrl));
        QVERIFY(shelf.add({imageUrl, huge, other}));
        QVERIFY(!shelf.isConvertibleImage(huge));
        QVERIFY(!shelf.isConvertibleImage(other));
        QVERIFY(!shelf.convertImage(other, "png"));
        QVERIFY(!shelf.convertImage(imageUrl, "svg"));
        QVERIFY(shelf.isConvertibleImage(imageUrl));
        QVERIFY(shelf.convertImage(imageUrl, "jpeg"));
        QVERIFY(!shelf.convertImage(imageUrl, "png"));
        QTRY_VERIFY(!shelf.converting());
        QVERIFY2(shelf.error().isEmpty(), qPrintable(shelf.error()));
        const auto jpeg = dir.filePath("picture (converted 2).jpg");
        QCOMPARE(QImageReader::imageFormat(jpeg), "jpeg");
        QCOMPARE(QImage(jpeg).size(), image.size());
        QVERIFY(QImage(jpeg).pixelColor(22, 18).lightness() > 240);
        QVERIFY(shelf.convertImage(imageUrl, "png"));
        QTRY_VERIFY(!shelf.converting());
        QVERIFY2(shelf.error().isEmpty(), qPrintable(shelf.error()));
        QCOMPARE(QImage(dir.filePath("picture (converted).png")).pixelColor(0,0).alpha(), 0);
        QVERIFY(shelf.conversionNote().contains("picture (converted).png"));
        QCOMPARE(shelf.entries().size(), 5);
        QVERIFY(collision.open(QIODevice::ReadOnly));
        QCOMPARE(collision.readAll(), "keep existing");
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), bytes);
    }

    void oldConfigLoadsInGeneralWithoutRewriting() {
        QTemporaryDir dir; const auto path = dir.filePath("items.json");
        Backend seed(path, true);
        QFile before(path); QVERIFY(before.open(QIODevice::ReadOnly)); const auto bytes = before.readAll(); before.close();
        Backend loaded(path, true);
        QCOMPARE(loaded.groups(), QStringList{"General"});
        for (const auto &entry : loaded.items()->items()) QCOMPARE(entry.group, "General");
        QFile after(path); QVERIFY(after.open(QIODevice::ReadOnly)); QCOMPARE(after.readAll(), bytes);
        QVERIFY(!QFileInfo::exists(path + ".before-groups.bak"));
    }
    void groupsRoundTripAndPreservePreGroupBytes() {
        QTemporaryDir dir; const auto path = dir.filePath("items.json"); Backend first(path, true);
        QFile before(path); QVERIFY(before.open(QIODevice::ReadOnly)); const auto bytes = before.readAll(); before.close();
        QVERIFY(assign(first, "github", " Development "));
        QVERIFY(assign(first, "notion", QString::fromUtf8("Ուսում")));
        Backend second(path, true);
        QCOMPARE(second.items()->items().first().group, "Development");
        QVERIFY(second.groups().contains(QString::fromUtf8("Ուսում")));
        QCOMPARE(second.groups().first(), "General");
        QFile backup(path + ".before-groups.bak"); QVERIFY(backup.open(QIODevice::ReadOnly)); QCOMPARE(backup.readAll(), bytes);
        QVERIFY(assign(second, "github", ""));
        QCOMPARE(second.items()->items().first().group, "General");
        QVERIFY(!second.groups().contains("Development"));
    }
    void invalidGroupsAndBlockedBackupLeaveDataUntouched() {
        QTemporaryDir dir; const auto path = dir.filePath("items.json"); Backend backend(path, true);
        const auto before = backend.entries();
        QVERIFY(!assign(backend, "github", QString(49, 'x')));
        QVERIFY(!assign(backend, "github", "bad\ngroup"));
        QCOMPARE(backend.entries(), before);
        QVERIFY(QDir().mkdir(path + ".before-groups.bak"));
        QVERIFY(!assign(backend, "github", "Development"));
        QCOMPARE(backend.entries(), before);
        QVERIFY(QDir(path + ".before-groups.bak").removeRecursively());
        auto item = backend.items()->items().first().toJson(); item["group"] = 12;
        QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly));
        const auto invalid = QJsonDocument(QJsonObject{{"schemaVersion", 1}, {"items", QJsonArray{item}}}).toJson();
        file.write(invalid); file.close();
        Backend corrupt(path, true); QVERIFY(!corrupt.canEdit());
        QVERIFY(!corrupt.removeItem("github"));
        QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), invalid);
    }
    void groupRenameMergesUnrelatedEditsAndRejectsChangedMembership() {
        QTemporaryDir dir; const auto path = dir.filePath("items.json"); Backend first(path, true);
        QVERIFY(assign(first, "github", "Development")); QVERIFY(assign(first, "clion", "Development"));
        Backend other(path, true);
        auto original = other.entries().first().toMap(), draft = original;
        draft["label"] = "Changed elsewhere"; QVERIFY(other.saveItem(draft, original));
        QVERIFY(first.renameGroup("Development", "Code", {"github", "clion"}));
        QCOMPARE(first.items()->items().first().label, "Changed elsewhere");
        QCOMPARE(first.items()->items().first().group, "Code");
        QVERIFY(assign(other, "notion", "Code"));
        QVERIFY(!first.renameGroup("Code", "Work", {"github", "clion"}));
        QVERIFY(first.status().contains("membership changed"));
        QVERIFY(first.reload());
        QVERIFY(first.renameGroup("Code", "Work", {"github", "clion", "notion"}));
        auto stale = original; stale["label"] = "Stale draft";
        QVERIFY(!other.saveItem(stale, original));
    }
    void removingGroupRetainsIdsTargetsAndOrder() {
        QTemporaryDir dir; Backend backend(dir.filePath("items.json"), true);
        QVERIFY(assign(backend, "github", "Development")); QVERIFY(assign(backend, "clion", "Development"));
        QVERIFY(assign(backend, "notion", "Study"));
        QVERIFY(!backend.renameGroup("Development", "Study", {"github", "clion"}));
        const auto before = backend.items()->items();
        QVERIFY(backend.removeGroup("Development", {"github", "clion"}));
        QCOMPARE(backend.count(), before.size());
        for (int i = 0; i < before.size(); ++i) {
            QCOMPARE(backend.items()->items()[i].id, before[i].id);
            QCOMPARE(backend.items()->items()[i].target, before[i].target);
        }
        QCOMPARE(backend.items()->items().first().group, "General");
        QCOMPARE(backend.items()->items()[1].group, "Study");
        QVERIFY(!backend.groups().contains("Development"));
        QVERIFY(!backend.removeGroup("General", {"github", "clion", "terminal"}));
    }
    void groupReorderingLeavesOtherGroupsInTheirSlots() {
        QTemporaryDir dir; Backend backend(dir.filePath("items.json"), true);
        QVERIFY(assign(backend, "github", "Development")); QVERIFY(assign(backend, "clion", "Development"));
        QVERIFY(assign(backend, "notion", "Study"));
        QVERIFY(backend.moveItemInGroup("github", 1, "Development"));
        QCOMPARE(backend.items()->items()[0].id, "clion");
        QCOMPARE(backend.items()->items()[1].id, "notion");
        QCOMPARE(backend.items()->items()[2].id, "github");
        QCOMPARE(backend.items()->items()[3].id, "terminal");
        QVERIFY(!backend.moveItemInGroup("github", 1, "Development"));
        QVERIFY(!backend.moveItemInGroup("github", -1, "Study"));
    }
    void independentWritersMergeLatestData()
    {
        QTemporaryDir dir;
        Backend first(dir.filePath("items.json"), true);
        Backend second(dir.filePath("items.json"), true);
        QVERIFY(first.addItem("One", "url", "https://example.org/one", ""));
        QVERIFY(second.addItem("Two", "url", "https://example.org/two", ""));
        Backend reloaded(dir.filePath("items.json"), true);
        QCOMPARE(reloaded.count(), 6);
        QCOMPARE(reloaded.items()->items().at(4).label, "One");
        QCOMPARE(reloaded.items()->items().at(5).label, "Two");
    }
    void staleEditCannotOverwriteAnotherEdit()
    {
        QTemporaryDir dir;
        Backend first(dir.filePath("items.json"), true), second(dir.filePath("items.json"), true);
        const auto original = first.entries().first().toMap();
        auto draft = original;
        draft["label"] = "My repository";
        QVERIFY(first.saveItem(draft, original));
        auto stale = original;
        stale["target"] = "https://example.org/stale";
        QVERIFY(!second.saveItem(stale, original));
        QVERIFY(second.status().contains("changed elsewhere"));
        QVERIFY(!second.removeItem("github", original));
        QVERIFY(second.reload());
        QCOMPARE(second.entries().first().toMap()["label"].toString(), "My repository");
        QCOMPARE(second.entries().first().toMap()["target"].toString(), "https://github.com");
        const auto latest = second.entries().first().toMap();
        draft = latest; draft["target"] = "https://example.org/new";
        QVERIFY(second.saveItem(draft, latest));
        QCOMPARE(second.entries().first().toMap()["id"].toString(), "github");
    }
    void liveReloadSurvivesRepeatedAtomicRenames()
    {
        QTemporaryDir dir;
        Backend first(dir.filePath("items.json"), true), second(dir.filePath("items.json"), true);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(first.addItem(QString::number(i), "url", "https://example.org", ""));
            QTRY_COMPARE(second.count(), 5 + i);
        }
        const auto id = first.items()->items().last().id;
        QVERIFY(second.removeItem(id));
        QTRY_COMPARE(first.count(), 6);
    }
    void lockedWriterDoesNotTouchFile()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("items.json");
        Backend backend(path, true);
        QLockFile lock(path + ".lock");
        QVERIFY(lock.tryLock(0));
        QVERIFY(!backend.removeItem("github"));
        QCOMPARE(backend.count(), 4);
        QVERIFY(backend.status().contains("elsewhere"));
        lock.unlock();
        QVERIFY(backend.removeItem("github"));
    }
    void structuredArgumentsAreLossless()
    {
        QTemporaryDir dir;
        Backend backend(dir.filePath("items.json"), true);
        const QStringList args{"a folder/file.cpp", "literal\"quote", "", "line\nbreak", "$HOME; $(echo no)"};
        QVERIFY(backend.saveItem({{"label", "Editor"}, {"kind", "command"}, {"target", "editor"}, {"arguments", args}}));
        Backend loaded(dir.filePath("items.json"), true);
        QCOMPARE(loaded.items()->items().last().arguments, args);
    }
    void deletedShortcutCannotBeResurrectedByStaleEditor()
    {
        QTemporaryDir dir;
        Backend first(dir.filePath("items.json"), true), second(dir.filePath("items.json"), true);
        auto original = first.entries().first().toMap(), draft = original;
        QVERIFY(second.removeItem("github"));
        draft["label"] = "Outdated";
        QVERIFY(!first.saveItem(draft, original));
        Backend loaded(dir.filePath("items.json"), true);
        QCOMPARE(loaded.count(), 3);
    }
    void roundTripAndOrder()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("items.json");
        QString movedId;
        {
            Backend backend(path, true);
            QCOMPARE(backend.count(), 4);
            QVERIFY(backend.addItem("A project", "url", "https://example.org/project", ""));
            movedId = backend.items()->items().last().id;
            QVERIFY(backend.moveItem(movedId, -1));
            QCOMPARE(backend.items()->items().at(3).id, movedId);
            QVERIFY(backend.removeItem("clion"));
            QCOMPARE(backend.count(), 4);
        }
        Backend reloaded(path, true);
        QCOMPARE(reloaded.count(), 4);
        QCOMPARE(reloaded.items()->items().at(2).id, movedId);
    }
    void invalidConfigIsPreserved()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("items.json");
        const QByteArray original("{ broken configuration");
        { QFile f(path); QVERIFY(f.open(QIODevice::WriteOnly)); f.write(original); }
        Backend backend(path, true);
        QVERIFY(backend.hasError());
        QVERIFY(!backend.canEdit());
        QVERIFY(!backend.addItem("New", "url", "https://example.org", ""));
        QFile file(path); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), original);
    }
    void duplicateIdsAreRejected()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("items.json");
        AppItem item{"same", "Example", "url", "https://example.org", {}};
        { QFile f(path); QVERIFY(f.open(QIODevice::WriteOnly));
          f.write(QJsonDocument(QJsonObject{{"schemaVersion", 1},
              {"items", QJsonArray{item.toJson(), item.toJson()}}}).toJson()); }
        Backend backend(path, true);
        QVERIFY(!backend.canEdit());
        QCOMPARE(backend.count(), 0);
    }
    void argumentBoundariesSurvive()
    {
        QTemporaryDir dir;
        Backend backend(dir.filePath("items.json"), true);
        QVERIFY(backend.addItem("Editor", "command", "/some/editor", "\"a folder/file.cpp\" --new-window"));
        QCOMPARE(backend.items()->items().last().arguments, QStringList({"a folder/file.cpp", "--new-window"}));
        QVERIFY(backend.activate(backend.items()->items().last().id));
        QVERIFY(backend.status().startsWith("Would open:"));
    }
    void invalidLinksDoNotChangeModel()
    {
        QTemporaryDir dir;
        Backend backend(dir.filePath("items.json"), true);
        for (const auto &url : {"javascript:alert(1)", "file:///etc/passwd", "https:///", "https://user:pass@example.org"})
            QVERIFY(!backend.addItem("Bad", "url", url, ""));
        QCOMPARE(backend.count(), 4);
    }
    void failedSaveKeepsModel()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("items.json");
        Backend backend(path, true);
        QVERIFY(QFile::remove(path));
        QVERIFY(QDir().mkdir(path)); // A directory cannot be atomically replaced by the JSON file.
        QVERIFY(!backend.removeItem("github"));
        QCOMPARE(backend.count(), 4);
    }
};
QTEST_GUILESS_MAIN(CoreTests)
#include "test_core.moc"
