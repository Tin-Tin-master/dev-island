#include <gio/gdesktopappinfo.h>
#include "AssistantSections.h"
#include "NotionLinkBridge.h"
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QPersistentModelIndex>
#include <QStandardPaths>
#include <QProcess>
#include <QScopeGuard>
#include <QtTest>

class SectionLinkTests:public QObject {
    Q_OBJECT
    static bool write(const QString &p,const QByteArray &b){QDir().mkpath(QFileInfo(p).absolutePath());QFile f(p);return f.open(QIODevice::WriteOnly) && f.write(b)==b.size();}
    static QByteArray read(const QString &p){QFile f(p);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();}
    static NotionBridgePaths paths(const QTemporaryDir &d){return {d.filePath("links"),d.filePath("applications"),d.filePath("config/kde-mimeapps.list")};}
private slots:
    void userSectionsPersistAndModelRowsKeepTheirIdentity(){
        QTemporaryDir dir;AssistantSections a(dir.filePath("items.json"),true),b(dir.filePath("items.json"),true);
        QVERIFY(a.sections().isEmpty());QVERIFY(a.add("codex"));QTRY_COMPARE(b.sections().size(),1);
        QPersistentModelIndex retained(a.index(0,0));QSignalSpy resets(&a,&QAbstractItemModel::modelReset);
        QVERIFY(a.add("chatgpt","My ChatGPT"));QVERIFY(retained.isValid());QCOMPARE(retained.data(Qt::UserRole).toString(),QString("assistant-codex"));
        auto *terminal=a.terminalFor("assistant-codex");QVERIFY(terminal);QVERIFY(!qobject_cast<TerminalSession*>(terminal)->running());
        QVERIFY(a.setFolderUrl("assistant-codex",QUrl::fromLocalFile(dir.path())));QCOMPARE(a.terminalFor("assistant-codex"),terminal);
        QVERIFY(a.move("assistant-chatgpt",-1));QVERIFY(retained.isValid());QCOMPARE(retained.row(),1);QCOMPARE(a.terminalFor("assistant-codex"),terminal);QCOMPARE(resets.size(),0);
        QVERIFY(!a.add("codex"));QVERIFY(!a.add("unknown"));QVERIFY(!a.setFolderUrl("assistant-codex",QUrl("https://example.org/")));QVERIFY(!a.start("assistant-codex"));
        QVERIFY(a.isWeb("assistant-chatgpt"));auto *policy=qobject_cast<ServiceWebPolicy*>(a.policyFor("assistant-chatgpt"));QVERIFY(policy);QCOMPARE(policy->home(),QUrl("https://chatgpt.com/"));
        QVERIFY(a.add("openrouter"));auto *router=qobject_cast<ServiceWebPolicy*>(a.policyFor("assistant-openrouter"));QVERIFY(router);QCOMPARE(router->home(),QUrl("https://openrouter.ai/chat"));
        QVERIFY(!router->allowedNavigation(QUrl("https://openrouter.ai.evil.invalid")));QVERIFY(!policy->allowedNavigation(QUrl("https://chatgpt.com.evil.invalid")));
        QVERIFY(a.remove("assistant-chatgpt"));QTRY_COMPARE(b.sections(),a.sections());
        AssistantSections loaded(dir.filePath("items.json"),true);QCOMPARE(loaded.sections(),a.sections());
    }
    void invalidAndConcurrentlyEditedSectionFilesArePreserved(){
        QTemporaryDir dir;const auto file=dir.filePath("sections.json");AssistantSections a(dir.filePath("items.json"),true),b(dir.filePath("items.json"),true);
        QVERIFY(a.add("chatgpt"));QVERIFY(!b.add("codex"));QVERIFY(b.status().contains("elsewhere"));QVERIFY(b.add("codex"));
        QVERIFY(write(file,"broken sections"));QVERIFY(!a.reload());QVERIFY(!a.canEdit());QVERIFY(!a.add("openrouter"));QCOMPARE(read(file),QByteArray("broken sections"));
    }
    void assistantModesMigrateAndDiscoverWithoutLaunching(){
        QTemporaryDir dir;const auto file=dir.filePath("sections.json");
        const auto original=QJsonDocument(QJsonObject{{"schemaVersion",1},{"sections",QJsonArray{QJsonObject{{"id","assistant-codex"},{"provider","codex"},{"title","My Codex"},{"directory",dir.path()}}}}}).toJson();
        QVERIFY(write(file,original));AssistantSections sections(dir.filePath("items.json"),true);sections.setExecutableSearchPaths({dir.filePath("empty")});
        QCOMPARE(sections.modeFor("assistant-codex"),QString("terminal"));QCOMPARE(read(file),original);
        QVERIFY(sections.setMode("assistant-codex","auto"));QCOMPARE(read(file+".before-v3.bak"),original);QVERIFY(sections.isWeb("assistant-codex"));
        auto *policy=qobject_cast<ServiceWebPolicy *>(sections.policyFor("assistant-codex"));QVERIFY(policy);QCOMPARE(policy->home(),QUrl("https://chatgpt.com/codex"));
        QVERIFY(policy->allowedNavigation(QUrl("https://auth.openai.com/")));QVERIFY(!policy->allowedNavigation(QUrl("https://chatgpt.com.evil.invalid/")));
        const auto bin=dir.filePath("bin");QVERIFY(QDir().mkpath(bin));const auto codex=bin+"/codex";QVERIFY(write(codex,"#!/bin/sh\nexit 99\n"));QVERIFY(QFile::setPermissions(codex,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
        sections.setExecutableSearchPaths({bin});QCOMPARE(sections.executableFor("assistant-codex"),codex);QVERIFY(!sections.isWeb("assistant-codex"));
        auto *terminal=qobject_cast<TerminalSession *>(sections.terminalFor("assistant-codex"));QVERIFY(terminal);QVERIFY(!terminal->running());
        QVERIFY(sections.setMode("assistant-codex","web"));QVERIFY(sections.add("claude-code","Cloud code","web"));
        auto *claude=qobject_cast<ServiceWebPolicy *>(sections.policyFor("assistant-claude-code"));QVERIFY(claude);QCOMPARE(claude->home(),QUrl("https://claude.ai/code"));QVERIFY(!claude->allowedNavigation(QUrl("https://claude.ai.evil.invalid/")));
        QVERIFY(!sections.setMode("assistant-codex","invalid"));QVERIFY(sections.add("chatgpt"));QVERIFY(!sections.setMode("assistant-chatgpt","terminal"));
        AssistantSections loaded(dir.filePath("items.json"),true);QCOMPARE(loaded.sections(),sections.sections());
    }
    void runningCliRejectsAChangeToWeb(){
        QTemporaryDir dir;const auto bin=dir.filePath("bin");QVERIFY(QDir().mkpath(bin));const auto program=bin+"/claude";
        QVERIFY(write(program,"#!/bin/sh\nwhile read line; do :; done\n"));QVERIFY(QFile::setPermissions(program,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
        AssistantSections sections(dir.filePath("items.json"),false);sections.setExecutableSearchPaths({bin});sections.setHelperExecutable(QStringLiteral(ISLAND_TEST_PTY));
        QVERIFY(sections.add("claude-code","Fixture","auto"));QVERIFY(sections.setDirectory("assistant-claude-code",dir.path()));
        auto *terminal=qobject_cast<TerminalSession *>(sections.terminalFor("assistant-claude-code"));QVERIFY(terminal);QVERIFY(!terminal->running());QVERIFY(sections.start("assistant-claude-code"));QTRY_VERIFY(terminal->running());
        QVERIFY(!sections.setMode("assistant-claude-code","web"));QVERIFY(terminal->running());sections.setExecutableSearchPaths({dir.filePath("missing")});QCOMPARE(sections.resolvedMode("assistant-claude-code"),QString("terminal"));
        terminal->stop();QTRY_VERIFY(!terminal->running());QVERIFY(sections.setMode("assistant-claude-code","web"));
    }
    void notionReturnsToTheMostRecentlyActivatedProfileAndRestoresOnlyItsMimeKey(){
        QTemporaryDir dir;const auto p=paths(dir);
        const QByteArray original="[Default Applications]\nx-scheme-handler/notion=normal-notion.desktop;\ntext/html=firefox.desktop;\n[Added Associations]\nx-scheme-handler/notion=normal-notion.desktop;\n";
        QVERIFY(write(p.mimeApps,original));NotionLinkBridge first(p),second(p);QString error;
        QVERIFY2(first.activate(QCoreApplication::applicationFilePath(),error),qPrintable(error));QVERIFY(first.active());
        auto bytes=read(p.mimeApps);QVERIFY(bytes.contains("text/html=firefox.desktop;"));QVERIFY(bytes.contains("[Added Associations]\nx-scheme-handler/notion=normal-notion.desktop;"));
        QVERIFY(second.activate(QCoreApplication::applicationFilePath(),error));QVERIFY(second.active());QVERIFY(!first.active());
        QSignalSpy firstLinks(&first,&NotionLinkBridge::received),secondLinks(&second,&NotionLinkBridge::received);
        const QUrl callback("notion://www.notion.so/desktop-app-callback?token=fixture-only");
        QVERIFY(NotionLinkBridge::deliver(callback,error,p));first.poll();second.poll();QCOMPARE(firstLinks.size(),0);QCOMPARE(secondLinks.size(),1);QCOMPARE(secondLinks[0][0].toUrl(),callback);
        second.poll();QCOMPARE(secondLinks.size(),1);QVERIFY(!read(p.root+"/owner.json").contains("fixture-only"));
        first.release();QVERIFY(second.active());
        bytes=read(p.mimeApps);bytes.replace("text/html=firefox.desktop;","text/html=my-browser.desktop;");QVERIFY(write(p.mimeApps,bytes));second.release();
        auto expected=original;expected.replace("text/html=firefox.desktop;","text/html=my-browser.desktop;");QCOMPARE(read(p.mimeApps),expected);
        QVERIFY(!NotionLinkBridge::deliver(callback,error,p));
    }
    void notionHandlerPreservesCustomLaunchersAndLaterDefaultChanges(){
        QTemporaryDir dir;const auto p=paths(dir);QString error;const auto desktop=p.applications+"/dev-island-notion-bridge.desktop";
        QVERIFY(write(desktop,"custom launcher\n"));NotionLinkBridge bridge(p);QVERIFY(!bridge.activate(QCoreApplication::applicationFilePath(),error));QCOMPARE(read(desktop),QByteArray("custom launcher\n"));
        QVERIFY(QFile::remove(desktop));QVERIFY(bridge.activate(QCoreApplication::applicationFilePath(),error));QVERIFY(write(p.mimeApps,"[Default Applications]\nx-scheme-handler/notion=new-choice.desktop;\n"));bridge.release();
        QVERIFY(read(p.mimeApps).contains("new-choice.desktop"));
        for(const auto *url:{"https://www.notion.so/","file:///etc/passwd","javascript:test","notion://user@www.notion.so/","notion://www.notion.so:8888/","notion://www.notion.so/x?code=%00"})QVERIFY(!NotionLinkBridge::validLink(QUrl(url)));
        QVERIFY(!bridge.activate("/missing/island",error));
    }
    void browserDesktopResolutionExecutesTheReturnLauncherAndDeliversToItsOwner(){
        QTemporaryDir dir;
        const auto oldConfig=qgetenv("XDG_CONFIG_HOME"),oldData=qgetenv("XDG_DATA_HOME"),oldDesktop=qgetenv("XDG_CURRENT_DESKTOP");
        const auto restoreEnvironment=qScopeGuard([&]{
            for(const auto &entry:QList<QPair<QByteArray,QByteArray>>{{"XDG_CONFIG_HOME",oldConfig},{"XDG_DATA_HOME",oldData},{"XDG_CURRENT_DESKTOP",oldDesktop}}){
                if(entry.second.isNull())qunsetenv(entry.first.constData());else qputenv(entry.first.constData(),entry.second);
            }
        });
        const auto config=dir.filePath("config"),data=dir.filePath("data");
        qputenv("XDG_CONFIG_HOME",config.toUtf8());qputenv("XDG_DATA_HOME",data.toUtf8());qputenv("XDG_CURRENT_DESKTOP","KDE");
        const auto p=NotionBridgePaths::defaults();
        const auto generic=config+"/mimeapps.list";
        const QByteArray original="[Default Applications]\nx-scheme-handler/notion=normal-notion.desktop;\ntext/html=normal-browser.desktop;\n";
        QVERIFY(write(generic,original));
        QVERIFY(write(p.applications+"/normal-notion.desktop","[Desktop Entry]\nType=Application\nName=Normal Notion fixture\nExec=/bin/false %u\nMimeType=x-scheme-handler/notion;\n"));
        NotionLinkBridge bridge(p);QString error;QVERIFY2(bridge.activate(QCoreApplication::applicationFilePath(),error),qPrintable(error));
        QSignalSpy links(&bridge,&NotionLinkBridge::received);
        const QUrl callback("notion://www.notion.so/desktop-app-callback?token=fixture-only");
        auto env=QProcessEnvironment::systemEnvironment();
        // The browser/portal process need not share Plasma's desktop identity.
        // A new process also gives GIO a fresh desktop-association cache.
        env.insert("XDG_CURRENT_DESKTOP","GNOME");env.insert("XDG_CONFIG_DIRS",dir.filePath("system-config"));env.insert("XDG_DATA_DIRS",dir.filePath("system-data"));
        env.insert("DBUS_SESSION_BUS_ADDRESS","unix:path=/nonexistent-dev-island-test-bus");
        QProcess browser;browser.setProcessEnvironment(env);
        browser.start(QCoreApplication::applicationFilePath(),{"--test-open-notion-uri",callback.toString(QUrl::FullyEncoded)});
        QVERIFY(browser.waitForFinished(5000));
        QCOMPARE(browser.exitStatus(),QProcess::NormalExit);QVERIFY2(browser.exitCode()==0,browser.readAllStandardError().constData());
        QTRY_COMPARE(links.size(),1);QCOMPARE(links.first().first().toUrl(),callback);
        bridge.release();QCOMPARE(read(generic),original);
    }
    void notionDefaultMapsSurviveDesktopChangesAndRestoreLegacyOwners(){
        QTemporaryDir dir;const auto kde=paths(dir);auto gnome=kde;gnome.mimeApps=dir.filePath("config/gnome-mimeapps.list");
        const auto generic=dir.filePath("config/mimeapps.list");
        const QByteArray a="[Default Applications]\nx-scheme-handler/notion=normal-kde.desktop;\ntext/html=kde-browser.desktop;\n";
        const QByteArray b="[Default Applications]\nx-scheme-handler/notion=normal-gnome.desktop;\n";
        const QByteArray c="[Default Applications]\nx-scheme-handler/notion=normal-generic.desktop;\n";
        QVERIFY(write(kde.mimeApps,a));QVERIFY(write(gnome.mimeApps,b));QVERIFY(write(generic,c));
        NotionLinkBridge first(kde),second(gnome);QString error;
        QVERIFY(first.activate(QCoreApplication::applicationFilePath(),error));QVERIFY(second.activate(QCoreApplication::applicationFilePath(),error));
        first.release();QVERIFY(second.active());second.release();
        QCOMPARE(read(kde.mimeApps),a);QCOMPARE(read(gnome.mimeApps),b);QCOMPARE(read(generic),c);
        // A callback launched by another desktop must also restore a 0.29.9
        // owner's recorded KDE file rather than its own current MIME filename.
        const auto originalLine=QByteArray("x-scheme-handler/notion=normal-kde.desktop;");
        QVERIFY(write(kde.mimeApps,"[Default Applications]\nx-scheme-handler/notion=dev-island-notion-bridge.desktop;\ntext/html=kde-browser.desktop;\n"));
        const QJsonObject legacy{{"schemaVersion",1},{"mimeApps",kde.mimeApps},{"originalLine",QString::fromLatin1(originalLine.toBase64())}};
        QVERIFY(write(kde.root+"/owner.json",QJsonDocument(legacy).toJson()));
        QVERIFY(NotionLinkBridge::restore(error,gnome));QCOMPARE(read(kde.mimeApps),a);QCOMPARE(read(generic),c);
    }
    void protectedGenericMimeDefaultsAreNeverReplacedAndPartialRoutingIsVisible(){
        QTemporaryDir dir;const auto p=paths(dir);const auto generic=dir.filePath("config/mimeapps.list"),target=dir.filePath("declarative-defaults");
        const QByteArray original="[Default Applications]\nx-scheme-handler/notion=managed-normal-notion.desktop;\n";
        QVERIFY(write(target,original));QVERIFY(QDir().mkpath(QFileInfo(generic).absolutePath()));QVERIFY(QFile::link(target,generic));
        NotionLinkBridge bridge(p);QString warning;
        QVERIFY(bridge.activate(QCoreApplication::applicationFilePath(),warning));QVERIFY(warning.contains("protected"));
        QVERIFY(QFileInfo(generic).isSymLink());QCOMPARE(read(target),original);QVERIFY(bridge.active());
        warning.clear();QVERIFY(bridge.activate(QCoreApplication::applicationFilePath(),warning));QVERIFY(!warning.isEmpty());
        bridge.release();QVERIFY(QFileInfo(generic).isSymLink());QCOMPARE(read(target),original);
    }
    void declarativeDefaultsThatAlreadySelectIslandNeedNoRewrite(){
        QTemporaryDir dir;const auto p=paths(dir);const auto target=dir.filePath("declarative-kde-defaults");
        const QByteArray configured="[Default Applications]\nx-scheme-handler/notion=dev-island-notion-bridge.desktop;\ntext/html=normal-browser.desktop;\n";
        QVERIFY(write(target,configured));QVERIFY(QDir().mkpath(QFileInfo(p.mimeApps).absolutePath()));QVERIFY(QFile::link(target,p.mimeApps));
        NotionLinkBridge bridge(p);QString error;QVERIFY2(bridge.activate(QCoreApplication::applicationFilePath(),error),qPrintable(error));
        QVERIFY(bridge.active());QVERIFY(QFileInfo(p.mimeApps).isSymLink());QCOMPARE(read(target),configured);
        QSignalSpy received(&bridge,&NotionLinkBridge::received);const QUrl callback("notion://www.notion.so/desktop-app-callback?token=fixture-only");
        QVERIFY(NotionLinkBridge::deliver(callback,error,p));bridge.poll();QCOMPARE(received.size(),1);
        bridge.release();QVERIFY(QFileInfo(p.mimeApps).isSymLink());QCOMPARE(read(target),configured);QVERIFY(!QFileInfo::exists(p.root+"/owner.json"));
    }
    void directProgramGetsATtyAndLiteralArgumentsWithoutAShell(){
        QTemporaryDir dir;TerminalSession program;program.setHelperExecutable(QStringLiteral(ISLAND_TEST_PTY));
        QVERIFY(program.startProgram(QStandardPaths::findExecutable("printf"),{"%s\\n","literal $(touch not-created) ; & |"},dir.path()));
        QTRY_VERIFY(program.plainText().contains("literal $(touch not-created) ; & |"));QTRY_VERIFY(!program.running());QVERIFY(!QFileInfo::exists(dir.filePath("not-created")));
        TerminalSession tty;tty.setHelperExecutable(QStringLiteral(ISLAND_TEST_PTY));
        QVERIFY(tty.startProgram("/bin/sh",{"-c","test -t 0 && test -t 1 && printf 'ASSISTANT_TTY_OK\\n'; pwd"},dir.path()));
        QTRY_VERIFY(tty.plainText().contains("ASSISTANT_TTY_OK"));QTRY_VERIFY(tty.plainText().contains(dir.path()));QTRY_VERIFY(!tty.running());
    }
};
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    if(argc==3 && QByteArray(argv[1])=="--notion-link"){
        QString error;return NotionLinkBridge::deliver(QUrl(QString::fromLocal8Bit(argv[2])),error)?0:2;
    }
    if(argc==3 && QByteArray(argv[1])=="--test-open-notion-uri"){
        GAppInfo *info=g_app_info_get_default_for_uri_scheme("notion");
        if(!info)return 3;
        const bool island=QByteArray(g_app_info_get_id(info))=="dev-island-notion-bridge.desktop";
        if(!island){g_object_unref(info);return 4;}
        GList *uris=g_list_append(nullptr,argv[2]);GError *error=nullptr;
        const bool launched=g_app_info_launch_uris(info,uris,nullptr,&error);
        if(error)g_error_free(error);g_list_free(uris);g_object_unref(info);return launched?0:5;
    }
    SectionLinkTests tests;return QTest::qExec(&tests,argc,argv);
}
#include "test_sections_and_links.moc"
