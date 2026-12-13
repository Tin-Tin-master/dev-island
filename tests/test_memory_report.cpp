#include "MemoryReport.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>
#include <unistd.h>

class MemoryReportTests:public QObject {
    Q_OBJECT
    static void write(const QString &path,const QByteArray &data){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(data),data.size());}
    static void process(const QTemporaryDir &root,int pid,int parent,const QByteArray &name,int rss,int pss=-1,int uid=1000,QByteArray environment={}){
        const auto directory=root.filePath(QString::number(pid));QVERIFY(QDir().mkpath(directory));
        write(directory+"/status","Name:\t"+name+"\nUid:\t"+QByteArray::number(uid)+"\t"+QByteArray::number(uid)+"\t"+QByteArray::number(uid)+"\t"+QByteArray::number(uid)+"\nPPid:\t"+QByteArray::number(parent)+"\nVmRSS:\t"+QByteArray::number(rss)+" kB\n");
        write(directory+"/cmdline",QByteArray("/test/")+name+'\0');write(directory+"/environ",environment);
        if(pss>=0)write(directory+"/smaps_rollup","Rss: "+QByteArray::number(rss)+" kB\nPss: "+QByteArray::number(pss)+" kB\n");
    }
private slots:
    void wrappedNixosPanelIncludesItsMarkedWorkerAndDescendants(){
        QTemporaryDir root;
        process(root, 10, 1, ".plasmashell-wrapped", 900, 600);
        write(root.filePath("10/maps"), "/local/libdevislandfullpanelv0350plugin.so");
        process(root, 20, 10, "python3", 500, 100, 1000, QByteArrayLiteral("DEV_ISLAND_OWNER_PID=10\0DEV_ISLAND_SERVICE=jarvis\0"));
        process(root, 21, 20, "speech", 70, 50);
        process(root, 30, 10, "unrelated", 300, 200);
        auto report = memoryReport({root.path(), 1000, 999});
        QCOMPARE(report["plasmaHosts"].toArray().size(), 1);
        QCOMPARE(report["processes"].toArray().size(), 2);
        QCOMPARE(report["islandProcessTotals"].toObject()["pssKiB"].toInt(), 150);
    }
    void totalsOwnedTreeWithoutDoubleCountingOrLeakingArguments(){
        QTemporaryDir root;
        process(root,100,1,".dev-island-wrapped",1000,600);
        process(root,101,100,"QtWebEngineProcess",500,200);
        process(root,102,101,"zygote",300,100);
        process(root,200,1,"firefox",900,700,1000,QByteArrayLiteral("WAYLAND_DISPLAY=di-web-0123456789abcdef\0ACCESS_TOKEN=PRIVATE_SECRET\0"));
        process(root,201,200,"Web Content",700,300);
        process(root,300,1,"firefox",9999,9999); // The user's normal browser is unrelated.
        process(root,400,100,"other-user",9999,9999,1001);
        write(root.filePath("200/cmdline"),QByteArrayLiteral("firefox\0https://accounts.google.com/?code=SECRET_LOGIN_CODE\0"));
        const auto report=memoryReport({root.path(),1000,999});const auto totals=report["islandProcessTotals"].toObject();
        QCOMPARE(totals["processCount"].toInt(),5);QCOMPARE(totals["rssKiB"].toInteger(),3400);QCOMPARE(totals["pssKiB"].toInteger(),1900);
        const auto encoded=QJsonDocument(report).toJson();QVERIFY(!encoded.contains("PRIVATE_SECRET"));QVERIFY(!encoded.contains("SECRET_LOGIN_CODE"));QVERIFY(!encoded.contains("accounts.google.com"));
    }
    void plasmaIsSeparateFromIslandRendererTotals(){
        QTemporaryDir root;process(root,100,1,"plasmashell",20000,15000);write(root.filePath("100/maps"),"/nix/store/example/libdevislandfullpanelv0350plugin.so\n");
        process(root,101,100,"firefox",2000,1000,1000,QByteArrayLiteral("WAYLAND_DISPLAY=di-web-0123456789abcdef\0"));
        process(root,102,100,"unrelated-widget-helper",10000,9000);
        const auto report=memoryReport({root.path(),1000,999});
        QCOMPARE(report["plasmaHosts"].toArray().size(),1);QCOMPARE(report["islandProcessTotals"].toObject()["pssKiB"].toInteger(),1000);
        QCOMPARE(report["islandProcessTotals"].toObject()["processCount"].toInt(),1);
    }
    void deniedPssStaysUnknownInsteadOfPretendingRssIsPss(){
        QTemporaryDir root;process(root,100,1,"dev-island",1000,500);process(root,101,100,"child",800);
        const auto report=memoryReport({root.path(),1000,999});const auto totals=report["islandProcessTotals"].toObject();
        QVERIFY(totals["pssKiB"].isNull());QVERIFY(!totals["pssComplete"].toBool());QCOMPARE(totals["knownPssKiB"].toInteger(),500);
        QCOMPARE(totals["rssKiB"].toInteger(),1800);QCOMPARE(totals["pssProcessCount"].toInt(),1);
    }
    void desktopAccountBrowserNeedsAnActualOwnedHost(){
        QTemporaryDir root;process(root,100,1,"plasmashell",20000,15000);write(root.filePath("100/maps"),"/nix/store/example/libdevislandfullpanelv0350plugin.so\n");
        process(root,200,1,"firefox",3000,1200,1000,QByteArrayLiteral("DEV_ISLAND_OWNER_PID=100\0DEV_ISLAND_SERVICE=notion-web\0"));
        process(root,201,200,"Web Content",1000,500);
        process(root,300,1,"firefox",9000,8000);
        process(root,400,1,"firefox",9000,8000,1000,QByteArrayLiteral("DEV_ISLAND_OWNER_PID=999\0DEV_ISLAND_SERVICE=youtube\0"));
        process(root,500,1,"other-app",8000,7000);
        process(root,501,500,"firefox",8000,7000,1000,QByteArrayLiteral("DEV_ISLAND_OWNER_PID=500\0DEV_ISLAND_SERVICE=youtube\0"));
        const auto report=memoryReport({root.path(),1000,999});const auto totals=report["islandProcessTotals"].toObject();
        QCOMPARE(totals["processCount"].toInt(),2);QCOMPARE(totals["pssKiB"].toInteger(),1700);QVERIFY(report["panelIncrementalPssKiB"].isNull());
    }
    void panelTerminalIncludesItsShellButNotOtherWidgets(){
        QTemporaryDir root;process(root,100,1,"plasmashell",20000,15000);write(root.filePath("100/maps"),"/nix/store/example/libdevislandfullpanelv0350plugin.so\n");
        process(root,101,100,"dev-island-pty",300,150);process(root,102,101,"bash",800,400);
        process(root,103,100,"other-widget-helper",4000,3000);
        process(root,200,1,"plasmashell",10000,8000);process(root,201,200,"dev-island-pty",2000,1000);
        const auto report=memoryReport({root.path(),1000,999});const auto totals=report["islandProcessTotals"].toObject();
        QCOMPARE(totals["processCount"].toInt(),2);QCOMPARE(totals["pssKiB"].toInteger(),550);
    }
    void diagnosticAndOtherUsersAreExcluded(){
        QTemporaryDir root;process(root,100,1,"dev-island",900,600);process(root,101,1,"dev-island",800,500,1000,QByteArrayLiteral("WAYLAND_DISPLAY=di-web-0123456789abcdef\0"));process(root,102,1,"dev-island",700,400,1001);
        write(root.filePath("101/cmdline"),QByteArrayLiteral("dev-island\0--memory-report\0"));
        const auto report=memoryReport({root.path(),1000,100});QCOMPARE(report["processes"].toArray().size(),0);
    }
    void emptyOrUnreadableProcIsExplicitlyEmpty(){
        QTemporaryDir root;const auto report=memoryReport({root.filePath("missing"),1000,999});
        QCOMPARE(report["processes"].toArray().size(),0);QCOMPARE(report["plasmaHosts"].toArray().size(),0);QVERIFY(!report["procAvailable"].toBool());
    }
};
QTEST_GUILESS_MAIN(MemoryReportTests)
#include "test_memory_report.moc"
