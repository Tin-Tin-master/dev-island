#include <gio/gdesktopappinfo.h>
#include "NativeAppSession.h"
#include "NotionLinkBridge.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QtTest>
#include <sys/stat.h>

class NotionReturnTests final:public QObject {
    Q_OBJECT
    static bool write(const QString &path,const QByteArray &bytes){QDir().mkpath(QFileInfo(path).absolutePath());QFile f(path);return f.open(QIODevice::WriteOnly) && f.write(bytes)==bytes.size();}
private slots:
    void desktopLaunchReachesTheOwnedNotionProfileAndNeverTheNormalApp(){
        QTemporaryDir dir;
        const auto before=QProcessEnvironment::systemEnvironment();
        const auto restore=qScopeGuard([&]{for(const auto *key:{"XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CURRENT_DESKTOP","DEV_ISLAND_NATIVE_FIXTURE"}){if(before.contains(key))qputenv(key,before.value(key).toUtf8());else qunsetenv(key);}});
        const auto config=dir.filePath("config"),data=dir.filePath("data"),record=dir.filePath("owned-process.json");
        qputenv("XDG_CONFIG_HOME",config.toUtf8());qputenv("XDG_DATA_HOME",data.toUtf8());qputenv("XDG_CURRENT_DESKTOP","KDE");qputenv("DEV_ISLAND_NATIVE_FIXTURE",record.toUtf8());
        const QByteArray generic="[Default Applications]\nx-scheme-handler/notion=normal-notion.desktop;\ntext/html=normal-browser.desktop;\n";
        QVERIFY(write(config+"/mimeapps.list",generic));
        QVERIFY(write(data+"/applications/normal-notion.desktop","[Desktop Entry]\nType=Application\nName=Normal Notion fixture\nExec=/bin/false %u\nMimeType=x-scheme-handler/notion;\n"));
        NativeAppOptions options;options.application=NativeAppOptions::Notion;options.supported=true;options.checkGraphicsApi=false;
        options.profileRoot=dir.filePath("profiles");options.runtimeDirectory=dir.path();options.executable=QStringLiteral(ISLAND_NATIVE_RECORDER);
        NativeAppSession notion(dir.filePath("items.json"),options);notion.setIslandExecutable(QCoreApplication::applicationFilePath());
        QVERIFY(notion.prepare());
        // This fixture checks desktop dispatch and the real process/argument
        // relay, not a Wayland connection. A socket inode supplies the launch
        // precondition without pretending to be a running compositor server.
        QVERIFY(::mknod(QFile::encodeName(dir.filePath(notion.socketName())).constData(),S_IFSOCK|0600,0)==0);
        QVERIFY(notion.start());QTRY_VERIFY(QFileInfo::exists(record));QVERIFY(notion.running());notion.surfaceReady();
        QSignalSpy activated(&notion,&NativeAppSession::linkActivated);
        const QUrl callback("notion://www.notion.so/desktop-app-callback?token=fixture-only");
        QProcess browser;auto env=QProcessEnvironment::systemEnvironment();env.insert("XDG_CURRENT_DESKTOP","GNOME");
        env.insert("XDG_CONFIG_DIRS",dir.filePath("system-config"));env.insert("XDG_DATA_DIRS",dir.filePath("system-data"));env.insert("DBUS_SESSION_BUS_ADDRESS","unix:path=/nonexistent-dev-island-notion-test");
        browser.setProcessEnvironment(env);browser.start(QCoreApplication::applicationFilePath(),{"--test-open-notion-uri",callback.toString(QUrl::FullyEncoded)});
        QVERIFY(browser.waitForFinished(5000));QCOMPARE(browser.exitStatus(),QProcess::NormalExit);QCOMPARE(browser.exitCode(),0);
        QTRY_COMPARE(activated.size(),1);QTRY_VERIFY(QFileInfo::exists(record+".link"));
        QFile link(record+".link");QVERIFY(link.open(QIODevice::ReadOnly));const auto forwarded=QJsonDocument::fromJson(link.readAll()).object();
        const auto args=forwarded["args"].toArray();
        QCOMPARE(args.first().toString(),QString("enter"));QCOMPARE(args[1].toString(),QString("123456789"));
        QCOMPARE(args[2].toString(),QString("/app/bin/electron-wrapper"));QCOMPARE(args.last().toString(),callback.toString(QUrl::FullyEncoded));
        QVERIFY(!args.contains("run"));QVERIFY(!args.contains("@@u"));QVERIFY(!args.contains("@@"));
        QVERIFY(args.contains("--user-data-dir="+notion.profilePath()+"/user-data"));QVERIFY(!args.contains("--instance-id-fd=200"));
        QCOMPARE(forwarded["display"].toString(),notion.socketName());QCOMPARE(forwarded["outerDisplay"].toString(),QString());QVERIFY(notion.running());
        notion.stop();QTRY_VERIFY(QFileInfo::exists(record+".kill"));QTRY_VERIFY(!notion.running());
        QFile restored(config+"/mimeapps.list");QVERIFY(restored.open(QIODevice::ReadOnly));QCOMPARE(restored.readAll(),generic);
    }
};
int main(int argc,char **argv){
    if(argc==3 && QByteArray(argv[1])=="--notion-link"){
        QCoreApplication app(argc,argv);QString error;return NotionLinkBridge::deliver(QUrl(QString::fromLocal8Bit(argv[2])),error)?0:2;
    }
    if(argc==3 && QByteArray(argv[1])=="--test-open-notion-uri"){
        QCoreApplication app(argc,argv);GAppInfo *info=g_app_info_get_default_for_uri_scheme("notion");if(!info)return 3;
        if(QByteArray(g_app_info_get_id(info))!="dev-island-notion-bridge.desktop"){g_object_unref(info);return 4;}
        GList *uris=g_list_append(nullptr,argv[2]);GError *error=nullptr;const bool launched=g_app_info_launch_uris(info,uris,nullptr,&error);
        if(error)g_error_free(error);g_list_free(uris);g_object_unref(info);return launched?0:5;
    }
    QGuiApplication app(argc,argv);NotionReturnTests tests;return QTest::qExec(&tests,argc,argv);
}
#include "test_notion_return.moc"
