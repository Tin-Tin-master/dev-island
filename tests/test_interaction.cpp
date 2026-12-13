#include "FolderBrowser.h"
#include <QQmlComponent>
#include <QQmlEngine>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class InteractionTests:public QObject {
    Q_OBJECT
    QStringList names(FolderBrowser &browser){QStringList result;for(int i=0;i<browser.rowCount();++i)result.append(browser.data(browser.index(i,0),Qt::UserRole).toString());return result;}
private slots:
    void foldersStayLocalAndSelectionUsesTheCanonicalExistingDirectory(){
        QTemporaryDir dir;QVERIFY(QDir().mkpath(dir.filePath("Project space $literal")));QVERIFY(QDir().mkpath(dir.filePath(".hidden")));
        QFile file(dir.filePath("not-a-folder"));QVERIFY(file.open(QIODevice::WriteOnly));file.close();
        FolderBrowser browser;browser.navigate(dir.path());QTRY_VERIFY(!browser.busy());QCOMPARE(browser.directory(),dir.path());QVERIFY(browser.canChoose());QCOMPARE(names(browser),QStringList{"Project space $literal"});
        browser.setShowHidden(true);QTRY_VERIFY(!browser.busy());QVERIFY(names(browser).contains(".hidden"));
        browser.navigate(dir.filePath("Project space $literal"));QTRY_VERIFY(!browser.busy());QCOMPARE(browser.chosenDirectory(),dir.filePath("Project space $literal"));QCOMPARE(browser.parentDirectory(),dir.path());
        browser.navigate(dir.filePath("missing"));QTRY_VERIFY(!browser.busy());QVERIFY(!browser.status().isEmpty());QCOMPARE(browser.directory(),dir.filePath("Project space $literal"));
        QVERIFY(QDir().rmdir(browser.directory()));QVERIFY(browser.chosenDirectory().isEmpty());
    }
    void newerNavigationWinsAndLinksResolveWithoutCommands(){
        QTemporaryDir dir;for(const auto *name:{"first","second","second/child"})QVERIFY(QDir().mkpath(dir.filePath(name)));
        FolderBrowser browser;browser.navigate(dir.filePath("first"));browser.navigate(dir.filePath("second"));QTRY_VERIFY(!browser.busy());QCOMPARE(browser.directory(),dir.filePath("second"));QCOMPARE(names(browser),QStringList{"child"});QTest::qWait(50);QCOMPARE(browser.directory(),dir.filePath("second"));
        const auto link=dir.filePath("link");QVERIFY(QFile::link(dir.filePath("second"),link));browser.navigate(link);QTRY_VERIFY(!browser.busy());QCOMPARE(browser.chosenDirectory(),dir.filePath("second"));
        browser.navigate("https://example.org");QTRY_VERIFY(!browser.busy());QVERIFY(browser.status().contains("absolute"));QCOMPARE(browser.directory(),dir.filePath("second"));
    }
    void hoverReentryAndPopupCancelOldCloseRequests(){
        QQmlEngine engine;QQmlComponent component(&engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_DRAWER_STATE_QML)));std::unique_ptr<QObject> state(component.create());QVERIFY2(state,qPrintable(component.errorString()));
        state->setProperty("openDelay",35);state->setProperty("closeDelay",50);state->setProperty("hoverEnabled",true);QSignalSpy opened(state.get(),SIGNAL(hoverOpenRequested()));
        state->setProperty("triggerHovered",true);QCOMPARE(state->property("phase").toString(),QString("open-pending"));state->setProperty("triggerHovered",false);QTest::qWait(70);QCOMPARE(opened.size(),0);
        state->setProperty("triggerHovered",true);QTRY_COMPARE(opened.size(),1);QVERIFY(QMetaObject::invokeMethod(state.get(),"openHovered"));QVERIFY(state->property("openedByHover").toBool());
        state->setProperty("controlPopupOpen",true);state->setProperty("triggerHovered",false);QTest::qWait(80);QVERIFY(state->property("opened").toBool());
        state->setProperty("controlPopupOpen",false);QCOMPARE(state->property("phase").toString(),QString("close-pending"));QTest::qWait(20);state->setProperty("contentHovered",true);QTest::qWait(80);QVERIFY(state->property("opened").toBool());
        state->setProperty("contentHovered",false);QTRY_VERIFY(!state->property("opened").toBool());
    }
    void manualCloseAndPresentationHandoffRemainDifferent(){
        QQmlEngine engine;QQmlComponent component(&engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_DRAWER_STATE_QML)));std::unique_ptr<QObject> state(component.create());QVERIFY2(state,qPrintable(component.errorString()));
        state->setProperty("openDelay",20);state->setProperty("closeDelay",30);state->setProperty("hoverEnabled",true);state->setProperty("triggerHovered",true);QSignalSpy open(state.get(),SIGNAL(hoverOpenRequested()));
        QVERIFY(QMetaObject::invokeMethod(state.get(),"open"));QVERIFY(QMetaObject::invokeMethod(state.get(),"close"));QVERIFY(state->property("hoverBlocked").toBool());QTest::qWait(50);QCOMPARE(open.size(),0);
        state->setProperty("triggerHovered",false);state->setProperty("triggerHovered",true);state->setProperty("active",false);QTest::qWait(50);QCOMPARE(open.size(),0);
        state->setProperty("active",true);state->setProperty("triggerHovered",false);state->setProperty("handoffOnClose",true);QSignalSpy handoff(state.get(),SIGNAL(presentationCloseRequested()));
        QVERIFY(QMetaObject::invokeMethod(state.get(),"open"));QTRY_VERIFY(!state->property("opened").toBool());QCOMPARE(handoff.size(),0);QVERIFY(QMetaObject::invokeMethod(state.get(),"requestClose"));QCOMPARE(handoff.size(),1);
    }
};
QTEST_MAIN(InteractionTests)
#include "test_interaction.moc"
