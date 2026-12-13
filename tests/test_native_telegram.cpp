#include "NativeAppSession.h"
#include "ScopedEnvironment.h"
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSettings>
#include <QStandardPaths>
#include <QLocalServer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QtTest>
#include <sys/socket.h>
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#if ISLAND_TEST_NATIVE_COMPOSITOR
#include <QWaylandCompositor>
#include <QWaylandOutput>
#include <QWaylandOutputMode>
#endif

class NativeTests:public QObject {
    Q_OBJECT
    QTemporaryDir temp;
    NativeAppOptions options() const {
        NativeAppOptions o;o.profileRoot=temp.filePath("profiles");o.runtimeDirectory=temp.path();
        o.executable=QStringLiteral(ISLAND_NATIVE_RECORDER);o.supported=true;o.checkGraphicsApi=false;return o;
    }
private slots:
    void environmentScopesRestorePresenceAndExactValues_data(){
        QTest::addColumn<bool>("wasSet");QTest::addColumn<QByteArray>("value");
        QTest::newRow("unset")<<false<<QByteArray();
        QTest::newRow("set-empty")<<true<<QByteArray("");
        QTest::newRow("set-nonempty")<<true<<QByteArray("original value with spaces");
    }
    void environmentScopesRestorePresenceAndExactValues(){
        QFETCH(bool,wasSet);QFETCH(QByteArray,value);
        constexpr auto key="DEV_ISLAND_NATIVE_ENV_SCOPE_FIXTURE";
        const ScopedEnvironment surrounding{key};
        if(wasSet)qputenv(key,value);else qunsetenv(key);
        for(const bool earlyReturn:{false,true}){
            const auto change=[&]{
                const ScopedEnvironment restore{key};
                qputenv(key,"temporary fixture setting");
                if(earlyReturn)return;
                qunsetenv(key);
            };
            change();
            QCOMPARE(qEnvironmentVariableIsSet(key),wasSet);QCOMPARE(qgetenv(key),value);
        }
    }
    void unloadingAnActiveWebHelperDoesNotNotifyDisposedViews_data(){
        QTest::addColumn<bool>("acceptClose");
        QTest::newRow("graceful-close") << true;
        QTest::newRow("bounded-fallback") << false;
    }
    void unloadingAnActiveWebHelperDoesNotNotifyDisposedViews(){
        QFETCH(bool,acceptClose);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto marker=dir.filePath("helper");
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE"};
        qputenv("DEV_ISLAND_NATIVE_FIXTURE",marker.toUtf8());
        auto o=options();
        o.application=NativeAppOptions::Web;
        o.webService="telegram-web";
        o.executable=dir.filePath("web-helper");
        QFile helper(o.executable);
        QVERIFY(helper.open(QIODevice::WriteOnly));
        helper.write("#!"+QStandardPaths::findExecutable("sh").toUtf8()+"\n"
            "echo $$ > \"$DEV_ISLAND_NATIVE_FIXTURE\"\n"
            "while IFS= read -r line; do\n"
            " case \"$line\" in *'\"close\"'*) > \"$DEV_ISLAND_NATIVE_FIXTURE.close\"\n");
        if(acceptClose)helper.write(" exit 0\n");
        helper.write(" ;; esac\ndone\n");
        helper.close();
        QVERIFY(helper.setPermissions(QFileDevice::ReadOwner|QFileDevice::ExeOwner));
        auto session=std::make_unique<NativeAppSession>(dir.filePath("config.json"),o);
        QVERIFY(session->prepare());
        const auto socket=temp.filePath(session->socketName()).toLocal8Bit();
        QVERIFY(::mknod(socket.constData(),S_IFSOCK|0600,0)==0);
        QVERIFY(session->start());
        QTRY_VERIFY(QFileInfo(marker).size()>0);
        QFile ready(marker);
        QVERIFY(ready.open(QIODevice::ReadOnly));
        const auto pid=ready.readAll().trimmed().toInt();
        QVERIFY(pid>1);
        const auto profile=session->profilePath();
        QSignalSpy changes(session.get(),&NativeAppSession::changed);
        session.reset();
        QCOMPARE(changes.count(),0);
        QVERIFY(QFileInfo::exists(marker+".close"));
        QVERIFY(::kill(pid,0)<0 && errno==ESRCH);
        QVERIFY(!QFileInfo::exists(profile+"/.island.lock"));
    }
    void resourcePreferencesOnlyAffectOwnedChildEnvironment(){
        QProcessEnvironment inherited;
        inherited.insert("DRI_PRIME","1");inherited.insert("__NV_PRIME_RENDER_OFFLOAD","1");
        inherited.insert("__NV_PRIME_RENDER_OFFLOAD_PROVIDER","NVIDIA-G0");
        inherited.insert("__GLX_VENDOR_LIBRARY_NAME","nvidia");inherited.insert("__VK_LAYER_NV_optimus","NVIDIA_only");
        inherited.insert("KEEP_CLIENT_SETTING","fixture");
        const auto system=NativeAppSession::applyGraphicsPreference(inherited,"system");QCOMPARE(system,inherited);
        const auto saving=NativeAppSession::applyGraphicsPreference(inherited,"power-saving");
        QCOMPARE(saving.value("DRI_PRIME"),QString("0"));
        for(const auto *key:{"__NV_PRIME_RENDER_OFFLOAD","__NV_PRIME_RENDER_OFFLOAD_PROVIDER","__GLX_VENDOR_LIBRARY_NAME","__VK_LAYER_NV_optimus"})QVERIFY(!saving.contains(key));
        QCOMPARE(saving.value("KEEP_CLIENT_SETTING"),QString("fixture"));
        QCOMPARE(inherited.value("DRI_PRIME"),QString("1"));QCOMPARE(inherited.value("__NV_PRIME_RENDER_OFFLOAD"),QString("1"));
        inherited.insert("__GLX_VENDOR_LIBRARY_NAME","mesa");
        QCOMPARE(NativeAppSession::applyGraphicsPreference(inherited,"power-saving").value("__GLX_VENDOR_LIBRARY_NAME"),QString("mesa"));
        QCOMPARE(NativeAppSession::applyGraphicsPreference(inherited,"unknown"),inherited);
        NativeAppSession session("/fixture/resource-apps.json",options());
        QCOMPARE(session.launchPlan()["graphicsMode"].toString(),QString("system"));
        QCOMPARE(session.launchPlan()["memoryMode"].toString(),QString("balanced"));
        QVERIFY(session.configureResources("power-saving","low-memory"));
        const auto plan=session.launchPlan();QCOMPARE(plan["graphicsMode"].toString(),QString("power-saving"));
        QCOMPARE(plan["memoryMode"].toString(),QString("low-memory"));QCOMPARE(plan["driPrime"].toString(),QString("0"));
        QCOMPARE(plan["nvidiaOffload"].toString(),QString());
        QVERIFY(!session.configureResources("nvidia","low-memory"));QVERIFY(!session.configureResources("system","discard-all"));
        QCOMPARE(session.launchPlan(),plan);
        QVERIFY(session.configureResources("system","balanced"));
        QCOMPARE(session.launchPlan()["memoryMode"].toString(),QString("balanced"));
    }
    void nativeAppearanceUsesFallbacksAndPreservesApplicationPreferences(){
        QTemporaryDir root;
        const ScopedEnvironment configHome{"XDG_CONFIG_HOME"}, dataHome{"XDG_DATA_HOME"};
        qputenv("XDG_CONFIG_HOME",root.filePath("desktop").toUtf8());
        qputenv("XDG_DATA_HOME",root.filePath("data").toUtf8());
        QVERIFY(QDir().mkpath(root.filePath("desktop")));
        QVERIFY(QDir().mkpath(root.filePath("data/color-schemes")));
        QFile desktop(root.filePath("desktop/kdeglobals"));
        QVERIFY(desktop.open(QIODevice::WriteOnly));
        desktop.write("[General]\nColorScheme=FixtureTheme\n");desktop.close();
        QFile fixture(root.filePath("data/color-schemes/FixtureTheme.colors"));
        QVERIFY(fixture.open(QIODevice::WriteOnly));
        fixture.write("[Colors:View]\nBackgroundNormal=22,23,24\n");fixture.close();
        auto opts=options();opts.application=NativeAppOptions::Notion;opts.profileRoot=root.filePath("notion");
        NativeAppSession session(root.filePath("items.json"),opts);
        const auto privateConfig=session.profilePath()+"/config/gtk-3.0/settings.ini";
        QVERIFY(QDir().mkpath(QFileInfo(privateConfig).absolutePath()));
        QSettings app(privateConfig,QSettings::IniFormat);
        app.setValue("Settings/gtk-theme-name","OwnedTheme");app.sync();
        const auto fallback=[&](){
            for(const auto &arg:session.launchPlan().value("arguments").toStringList()){
                const QString prefix="--env=XDG_CONFIG_DIRS=";
                if(arg.startsWith(prefix))return arg.mid(prefix.size()).section(':',0,0);
            }
            return QString();
        };
        session.setAppearance("system",true);
        QVERIFY(session.prepare());
        const auto systemDir=fallback();QVERIFY(systemDir.startsWith(session.profilePath()+"/"));
        for(const auto *version:{"gtk-3.0","gtk-4.0"}){
            QSettings gtk(systemDir+"/"+version+"/settings.ini",QSettings::IniFormat);
            QVERIFY(gtk.value("Settings/gtk-application-prefer-dark-theme").toBool());
            QCOMPARE(gtk.value("Settings/gtk-decoration-layout").toString(),":");
        }
        QFile colors(systemDir+"/kdeglobals");QVERIFY(colors.open(QIODevice::ReadOnly));
        QCOMPARE(colors.readAll(),QByteArray("[Colors:View]\nBackgroundNormal=22,23,24\n"));colors.close();
        session.setAppearance("light",true);
        QCOMPARE(fallback(),systemDir);
        session.stop();QVERIFY(session.prepare());
        const auto lightDir=fallback();QVERIFY(lightDir!=systemDir);
        QVERIFY(!QFileInfo::exists(systemDir));
        QSettings light(lightDir+"/gtk-3.0/settings.ini",QSettings::IniFormat);
        QCOMPARE(light.value("Settings/gtk-application-prefer-dark-theme").toString(),"false");
        QCOMPARE(QSettings(privateConfig,QSettings::IniFormat).value("Settings/gtk-theme-name").toString(),"OwnedTheme");
    }
    void popupMenusSlideIntoTheEmbeddedViewport() {
        NativePopupPositioner menu;
        menu.anchorRect=QRect(480,560,1,1);menu.size=QSize(240,220);
        menu.anchorEdges=Qt::LeftEdge|Qt::TopEdge;
        menu.gravityEdges=Qt::RightEdge|Qt::BottomEdge;
        menu.slide=Qt::Horizontal|Qt::Vertical;
        const QRect viewport(0,0,900,600);
        // The original unconstrained menu loses its bottom 180 pixels.
        QVERIFY(!viewport.contains(QRect(menu.anchorRect.topLeft(),menu.size)));
        QCOMPARE(NativeAppSession::constrainedPopupGeometry(menu,viewport),QRect(480,380,240,220));
        // A submenu's available area is expressed relative to its parent.
        // Its parent has already moved up and left inside the same viewport.
        menu.anchorRect=QRect(170,30,120,20);menu.size=QSize(200,240);
        menu.anchorEdges=Qt::RightEdge|Qt::TopEdge;
        QCOMPARE(NativeAppSession::constrainedPopupGeometry(menu,QRect(-300,-150,520,400)),QRect(20,10,200,240));
    }
    void popupPlacementHonorsFlipResizeAndCroppedHeaderBounds() {
        NativePopupPositioner menu;
        menu.anchorRect=QRect(50,580,1,1);menu.size=QSize(100,180);
        menu.anchorEdges=Qt::LeftEdge|Qt::TopEdge;
        menu.gravityEdges=Qt::RightEdge|Qt::BottomEdge;
        menu.flip=Qt::Vertical;menu.slide=Qt::Horizontal|Qt::Vertical;
        QCOMPARE(NativeAppSession::constrainedPopupGeometry(menu,QRect(0,0,900,600)),QRect(50,401,100,180));
        menu.anchorRect=QRect(100,20,1,1);menu.size=QSize(200,800);
        menu.flip={};menu.resize=Qt::Vertical;
        const QRect visibleViewport(0,32,900,568);
        QCOMPARE(NativeAppSession::constrainedPopupGeometry(menu,visibleViewport),QRect(100,32,200,568));
        menu.size=QSize(200,100);menu.slide={};menu.resize={};
        // Clients that forbid an adjustment retain their protocol geometry.
        QCOMPARE(NativeAppSession::constrainedPopupGeometry(menu,visibleViewport),QRect(100,20,200,100));
        QVERIFY(NativeAppSession::constrainedPopupGeometry(menu,QRect()).isEmpty());
    }
    void profileAndPrivateDisplayDoNotReuseTheNormalTelegram() {
        auto o=options();NativeAppSession a("/fixture/items.json",o),b("/fixture/items.json",o);
        QVERIFY(a.socketName()!=b.socketName());QVERIFY(a.socketName().startsWith("di-tg-"));
        const auto profile=a.profilePath();b.setRole("panel");QVERIFY(profile!=b.profilePath());
        const auto plan=a.launchPlan();QCOMPARE(plan["display"].toString(),a.socketName());QCOMPARE(plan["platform"].toString(),QString("wayland"));
        QCOMPARE(plan["arguments"].toStringList(),(QStringList{"-workdir",profile,"-noupdate"}));
        QVERIFY(a.prepare());QVERIFY(!a.running());QVERIFY(!a.start());QVERIFY(!a.running());
    }
    void notionUsesItsOwnFlatpakDisplayAndProfileWithoutX11Fallback() {
        auto o=options();NativeAppSession telegram("/fixture/apps.json",o);
        o.application=NativeAppOptions::Notion;NativeAppSession notion("/fixture/apps.json",o);
        QCOMPARE(notion.service(),QString("notion"));QCOMPARE(notion.applicationName(),QString("Notion"));
        QVERIFY(notion.profilePath()!=telegram.profilePath());QVERIFY(notion.socketName().startsWith("wayland-"));
        const auto args=notion.launchPlan()["arguments"].toStringList();
        QCOMPARE(args.first(),QString("run"));QVERIFY(args.contains("com.notion.app.desktop.notion"));
        QVERIFY(args.contains("--socket=wayland"));QVERIFY(args.contains("--nosocket=x11"));QVERIFY(args.contains("--nosocket=fallback-x11"));
        QVERIFY(args.contains("--user-data-dir="+notion.profilePath()+"/user-data"));
        QVERIFY(args.contains("--env=XDG_CONFIG_HOME="+notion.profilePath()+"/config"));
        QVERIFY(args.contains("--instance-id-fd=200"));QVERIFY(args.contains("--die-with-parent"));
        QVERIFY(args.contains("--branch=stable"));QVERIFY(args.contains("--command=electron-wrapper"));QVERIFY(args.contains("--file-forwarding"));
        QVERIFY(!args.contains("--no-sandbox"));QVERIFY(!args.contains("-workdir"));
        QVERIFY(telegram.prepare());QVERIFY(notion.prepare());QVERIFY(!notion.start());QVERIFY(!notion.running());
    }
    void youtubeFindsARealBrowserWithoutChangingAnExplicitHelper() {
        const auto bin=temp.filePath("youtube-browser-bin");QVERIFY(QDir().mkpath(bin));
        QVERIFY(NativeAppSession::youtubeBrowser({}).isEmpty());
        QVERIFY(NativeAppSession::youtubeBrowser({bin}).isEmpty());
        const auto fixture=[&](const QString &name){QFile file(QDir(bin).filePath(name));return file.open(QIODevice::WriteOnly) && file.write("#!/bin/sh\nexit 0\n")>0 && file.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner);};
        QVERIFY(fixture("chromium"));
        QCOMPARE(NativeAppSession::youtubeBrowser({bin}).value("kind").toString(),QString("chromium"));
        QVERIFY(fixture("firefox"));
        const auto browser=NativeAppSession::youtubeBrowser({bin});
        QCOMPARE(browser.value("kind").toString(),QString("firefox"));
        QCOMPARE(browser.value("program").toString(),QDir(bin).filePath("firefox"));
        const auto forced=NativeAppSession::webOptions("youtube",false,"/fixture/dev-island");
        QVERIFY(forced.browserExecutable.isEmpty());QVERIFY(forced.browserKind.isEmpty());
        NativeAppSession helper("/fixture/youtube-helper.json",forced);
        QVERIFY(!helper.browserHost());QCOMPARE(helper.launchPlan().value("program").toString(),QString("/fixture/dev-island"));
        QCOMPARE(helper.launchPlan().value("arguments").toStringList(),(QStringList{"--embedded-web-client","youtube"}));
    }
    void youtubeBrowserPlansStayOnThePrivateDisplayAndOwnTheirProfiles() {
        for(const auto &kind:{QString("firefox"),QString("chromium")}){
            auto o=options();o.application=NativeAppOptions::Web;o.webService="youtube";o.executable.clear();
            o.browserKind=kind;o.browserExecutable=QStringLiteral(ISLAND_NATIVE_RECORDER);
            NativeAppSession browser("/fixture/real-youtube-"+kind+".json",o);
            QVERIFY(browser.browserHost());QVERIFY(!browser.audioMuteSupported());QVERIFY(!browser.running());
            const auto plan=browser.launchPlan();const auto profile=browser.profilePath()+"/browser-"+kind;
            QCOMPARE(plan.value("program").toString(),o.browserExecutable);
            QCOMPARE(plan.value("display").toString(),browser.socketName());QVERIFY(plan.value("display").toString().startsWith("di-web-"));
            QCOMPARE(plan.value("outerDisplay").toString(),QString());QCOMPARE(plan.value("qtPluginPath").toString(),QString());
            QCOMPARE(plan.value("waylandBrowser").toString(),QString("1"));QCOMPARE(plan.value("gtkBackend").toString(),QString("wayland"));
            const auto arguments=plan.value("arguments").toStringList();
            if(kind=="firefox")QCOMPARE(arguments,(QStringList{"--no-remote","--new-instance","--profile",profile,"--kiosk","https://www.youtube.com/"}));
            else QCOMPARE(arguments,(QStringList{"--ozone-platform=wayland","--user-data-dir="+profile,"--app=https://www.youtube.com/","--no-first-run","--no-default-browser-check"}));
            for(const auto &arg:arguments){QVERIFY(arg!="--no-sandbox");QVERIFY(arg!="--disable-setuid-sandbox");QVERIFY(arg!="--disable-web-security");QVERIFY(!arg.startsWith("--user-agent"));}
            browser.setAudioMuted(true);QVERIFY(!browser.audioMuted());
            QVERIFY(browser.prepare());QVERIFY(QFileInfo(profile).isDir());
            QVERIFY(!(QFileInfo(profile).permissions() & (QFileDevice::ReadOther|QFileDevice::WriteOther|QFileDevice::ExeOther)));
            browser.stop();
            // YouTube Music keeps the Qt renderer and its source-switch mute IPC.
            o.webService="youtube-music";NativeAppSession music("/fixture/music-"+kind+".json",o);music.setIslandExecutable("/fixture/dev-island");
            QVERIFY(!music.browserHost());QVERIFY(music.audioMuteSupported());
            QCOMPARE(music.launchPlan().value("arguments").toStringList(),(QStringList{"--embedded-web-client","youtube-music"}));
        }
    }
    void notionWebFindsAGenuineBrowserAndPreservesAnExplicitQtHelper(){
        const auto bin=temp.filePath("notion-browser-bin");QVERIFY(QDir().mkpath(bin));
        QFile executable(QDir(bin).filePath("firefox"));QVERIFY(executable.open(QIODevice::WriteOnly));QVERIFY(executable.write("#!/bin/sh\nexit 0\n")>0);executable.close();
        QVERIFY(executable.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        const ScopedEnvironment restore{"PATH"};qputenv("PATH",bin.toUtf8());
        const auto detected=NativeAppSession::webOptions("notion-web",false);
        QCOMPARE(detected.browserKind,QString("firefox"));QCOMPARE(detected.browserExecutable,executable.fileName());
        NativeAppSession real("/fixture/notion-web-real.json",detected);QVERIFY(real.browserHost());QCOMPARE(real.rendererName(),QString("Firefox"));
        const auto forced=NativeAppSession::webOptions("notion-web",false,"/fixture/dev-island");
        QVERIFY(forced.browserExecutable.isEmpty());NativeAppSession qt("/fixture/notion-web-qt.json",forced);
        QVERIFY(!qt.browserHost());QCOMPARE(qt.rendererName(),QString("Qt WebEngine"));QVERIFY(!qt.accountWindowSupported());QVERIFY(!qt.openAccountWindow());
        QCOMPARE(qt.launchPlan()["arguments"].toStringList(),(QStringList{"--embedded-web-client","notion-web"}));
    }
    void accountWindowsUseTheDesktopDisplayAndTheSameIsolatedBrowserProfile(){
        const ScopedEnvironment restore{"WAYLAND_DISPLAY","DISPLAY","QT_PLUGIN_PATH","XDG_CONFIG_HOME","XDG_DATA_HOME"};
        qputenv("WAYLAND_DISPLAY","outer-desktop-fixture");qputenv("DISPLAY",":fixture");qputenv("QT_PLUGIN_PATH","unrelated-qt-installation");
        qputenv("XDG_CONFIG_HOME","/fixture/host-desktop-config");qputenv("XDG_DATA_HOME","/fixture/host-desktop-data");
        for(const auto &service:{QString("youtube"),QString("notion-web")})for(const auto &kind:{QString("firefox"),QString("chromium")}){
            auto o=options();o.application=NativeAppOptions::Web;o.webService=service;o.executable.clear();o.browserKind=kind;o.browserExecutable=QStringLiteral(ISLAND_NATIVE_RECORDER);
            NativeAppSession browser("/fixture/account-plan-"+service+kind+".json",o);QVERIFY(browser.browserHost());QVERIFY(browser.accountWindowSupported());
            const auto plan=browser.accountWindowPlan(),embedded=browser.launchPlan();
            QCOMPARE(plan["display"].toString(),QString("outer-desktop-fixture"));QCOMPARE(plan["outerDisplay"].toString(),QString(":fixture"));
            QCOMPARE(embedded["display"].toString(),browser.socketName());QVERIFY(embedded["display"]!=plan["display"]);
            QCOMPARE(plan["profile"],embedded["profile"]);QCOMPARE(plan["qtPluginPath"].toString(),QString());
            QCOMPARE(plan["configHome"].toString(),QString("/fixture/host-desktop-config"));QCOMPARE(plan["dataHome"].toString(),QString("/fixture/host-desktop-data"));
            QCOMPARE(plan["cacheHome"].toString(),browser.profilePath()+"/cache");
            QCOMPARE(plan["ownerPid"].toString(),QString::number(QCoreApplication::applicationPid()));QCOMPARE(plan["service"].toString(),service);
            const auto args=plan["arguments"].toStringList();QVERIFY(args.contains("--new-window"));QVERIFY(!args.contains("--kiosk"));
            const auto url=service=="notion-web"?QString("https://www.notion.so/login"):QString("https://www.youtube.com/");QVERIFY(args.contains(url));
            const auto profile=browser.profilePath()+"/browser-"+kind;
            if(kind=="firefox"){QVERIFY(args.contains("--no-remote"));QVERIFY(args.contains("--new-instance"));QCOMPARE(args.value(args.indexOf("--profile")+1),profile);}
            else{QVERIFY(args.contains("--user-data-dir="+profile));for(const auto &arg:args)QVERIFY(!arg.startsWith("--app="));}
            for(const auto &arg:args){QVERIFY(arg!="--no-sandbox");QVERIFY(arg!="--disable-web-security");QVERIFY(!arg.startsWith("--user-agent"));}
            NativeAppSession other("/fixture/account-other-"+service+kind+".json",o);QVERIFY(other.profilePath()!=browser.profilePath());
            NativeAppSession otherRole("/fixture/account-plan-"+service+kind+".json",o);otherRole.setRole("panel");QVERIFY(otherRole.profilePath()!=browser.profilePath());
        }
    }
    void accountHandoffWaitsForTheOwnedHostAndRetainsItsProfileLease(){
        const auto output=temp.filePath("account-handoff.json");
        const auto normalClose=temp.filePath("account-normal-close");
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE","DEV_ISLAND_NATIVE_HOLD_BROWSER","WAYLAND_DISPLAY","DEV_ISLAND_NATIVE_CLOSE_FILE"};
        qputenv("DEV_ISLAND_NATIVE_FIXTURE",output.toUtf8());qputenv("DEV_ISLAND_NATIVE_HOLD_BROWSER","1");qputenv("WAYLAND_DISPLAY","outer-account-desktop");
        qputenv("DEV_ISLAND_NATIVE_CLOSE_FILE",normalClose.toUtf8());
        auto o=options();o.application=NativeAppOptions::Web;o.webService="notion-web";o.executable.clear();o.browserKind="firefox";o.browserExecutable=QStringLiteral(ISLAND_NATIVE_RECORDER);
        NativeAppSession browser("/fixture/account-handoff.json",o);QVERIFY(browser.prepare());
        // This process fixture does not speak Wayland. A socket-type inode
        // satisfies the unchanged launch guard without claiming a live server.
        const auto socket=temp.filePath(browser.socketName()).toLocal8Bit();QVERIFY(::mknod(socket.constData(),S_IFSOCK|0600,0)==0);
        QVERIFY(browser.start());QTRY_VERIFY(browser.running());QTRY_VERIFY(QFile::exists(output));browser.surfaceReady();
        const auto read=[&]{QFile file(output);if(!file.open(QIODevice::ReadOnly))return QJsonObject();return QJsonDocument::fromJson(file.readAll()).object();};
        QTRY_COMPARE(read()["display"].toString(),browser.socketName());const auto embeddedPid=read()["pid"].toInteger();QVERIFY(embeddedPid>0);
        QSignalSpy finished(&browser,&NativeAppSession::accountWindowFinished);QVERIFY(browser.openAccountWindow());
        QTRY_VERIFY(browser.accountWindowOpen() && !browser.accountWindowBusy());QVERIFY(!browser.running());
        const auto leasedProfile=browser.profilePath();browser.setRole("panel");QCOMPARE(browser.profilePath(),leasedProfile);
        QTRY_COMPARE(read()["display"].toString(),QString("outer-account-desktop"));QVERIFY(::kill(pid_t(embeddedPid),0)<0 && errno==ESRCH);
        NativeAppSession rival("/fixture/account-handoff.json",o);QVERIFY(!rival.prepare());QVERIFY(!browser.start());QVERIFY(!browser.prepare());QVERIFY(!rival.prepare());
        QFile marker(browser.profilePath()+"/accepted-account-fixture");QVERIFY(marker.open(QIODevice::WriteOnly));QVERIFY(marker.write("kept")>0);marker.close();
        QVERIFY(browser.returnToIsland());QTest::qWait(80);QVERIFY(browser.accountWindowOpen());QCOMPARE(finished.size(),0);QVERIFY(!rival.prepare());
        QFile closed(normalClose);QVERIFY(closed.open(QIODevice::WriteOnly));closed.close();
        QTRY_VERIFY(!browser.accountWindowOpen());QTRY_COMPARE(finished.size(),1);
        browser.setRole("panel");QCOMPARE(browser.profilePath(),leasedProfile); // The return handoff still owns this lease.
        QVERIFY(!rival.prepare());QVERIFY(browser.prepare());QVERIFY(QFile::exists(marker.fileName()));
        browser.stop();QVERIFY(rival.prepare());rival.stop();
    }
    void stoppingAnAccountWindowDoesNotRequestAnAutomaticRestart(){
        const auto output=temp.filePath("account-stop.json");
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE","DEV_ISLAND_NATIVE_HOLD_BROWSER"};
        qputenv("DEV_ISLAND_NATIVE_FIXTURE",output.toUtf8());qputenv("DEV_ISLAND_NATIVE_HOLD_BROWSER","1");
        auto o=options();o.application=NativeAppOptions::Web;o.webService="youtube";o.executable.clear();o.browserKind="chromium";o.browserExecutable=QStringLiteral(ISLAND_NATIVE_RECORDER);
        NativeAppSession browser("/fixture/account-stop.json",o);QSignalSpy finished(&browser,&NativeAppSession::accountWindowFinished);
        QVERIFY(browser.openAccountWindow());QTRY_VERIFY(browser.accountWindowOpen() && !browser.accountWindowBusy());
        browser.stop();QTRY_VERIFY(!browser.accountWindowOpen());QCOMPARE(finished.size(),0);
        NativeAppSession rival("/fixture/account-stop.json",o);QVERIFY(rival.prepare());rival.stop();
    }
    void nativeClientExitsNormallyAfterAccountFixtures(){
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE","DEV_ISLAND_NATIVE_HOLD_BROWSER","DEV_ISLAND_NATIVE_CLOSE_FILE","WAYLAND_DISPLAY"};
        qunsetenv("DEV_ISLAND_NATIVE_HOLD_BROWSER");qunsetenv("DEV_ISLAND_NATIVE_CLOSE_FILE");
        // Fresh fixture files let this regression repeat the actual account
        // tests when run either alone or as part of the whole test executable.
        NativeTests fixture;QVERIFY(fixture.temp.isValid());
        fixture.accountHandoffWaitsForTheOwnedHostAndRetainsItsProfileLease();QVERIFY(!QTest::currentTestFailed());
        fixture.stoppingAnAccountWindowDoesNotRequestAnAutomaticRestart();QVERIFY(!QTest::currentTestFailed());
        // Do not reset the hold flag after those scopes: a leaked present-but-
        // empty value made an ordinary recorder wait for the startup watchdog.
        const auto result=fixture.temp.filePath("client-after-account.json");qputenv("DEV_ISLAND_NATIVE_FIXTURE",result.toUtf8());
        NativeAppSession client("/fixture/process-after-account.json",fixture.options());QVERIFY(client.prepare());
        // The recorder does not speak Wayland. A socket-type inode exercises
        // the unchanged launch guard without needing a named Unix listener.
        const auto socket=fixture.temp.filePath(client.socketName()).toLocal8Bit();QVERIFY(::mknod(socket.constData(),S_IFSOCK|0600,0)==0);
        QVERIFY(client.start());QTRY_VERIFY(QFile::exists(result));QTRY_VERIFY(!client.running());
        QVERIFY(!qEnvironmentVariableIsSet("DEV_ISLAND_NATIVE_HOLD_BROWSER"));QVERIFY(!qEnvironmentVariableIsSet("DEV_ISLAND_NATIVE_CLOSE_FILE"));
        QFile file(result);QVERIFY(file.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(data["display"].toString(),client.socketName());QCOMPARE(data["platform"].toString(),QString("wayland"));
        QVERIFY(data["outerDisplay"].toString().isEmpty());QVERIFY(data["qtPluginPath"].toString().isEmpty());
    }
    void lowMemoryFirefoxPreferenceIsAppliedInsideTheLeasedOwnedProfile(){
        auto o=options();o.application=NativeAppOptions::Web;o.webService="youtube";o.executable.clear();o.browserKind="firefox";o.browserExecutable=QStringLiteral(ISLAND_NATIVE_RECORDER);
        NativeAppSession low("/fixture/low-memory-browser.json",o);QVERIFY(low.configureResources("system","low-memory"));QVERIFY(low.prepare());
        const auto prefs=low.profilePath()+"/browser-firefox/user.js";
        const auto read=[&]{QFile file(prefs);return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();};
        QVERIFY(read().contains("user_pref(\"dom.ipc.processPrelaunch.enabled\", false);"));
        NativeAppSession locked("/fixture/low-memory-browser.json",o);QVERIFY(!locked.prepare());
        QVERIFY(read().contains("user_pref(\"dom.ipc.processPrelaunch.enabled\", false);"));
        low.stop();QVERIFY(locked.prepare());
        QVERIFY(read().contains("user_pref(\"dom.ipc.processPrelaunch.enabled\", true);"));locked.stop();
    }
    void youtubeRefusesASymlinkedBrowserProfile() {
        auto o=options();o.application=NativeAppOptions::Web;o.webService="youtube";o.executable.clear();o.browserKind="firefox";o.browserExecutable=QStringLiteral(ISLAND_NATIVE_RECORDER);
        NativeAppSession browser("/fixture/browser-symlink.json",o);
        QVERIFY(QDir().mkpath(browser.profilePath()));const auto foreign=temp.filePath("normal-browser-profile");QVERIFY(QDir().mkpath(foreign));
        QVERIFY(QFile::link(foreign,browser.profilePath()+"/browser-firefox"));
        QVERIFY(!browser.prepare());QVERIFY(!browser.running());QVERIFY(QFileInfo(browser.profilePath()+"/browser-firefox").isSymLink());
    }
    void profileLockAndSymlinksAreRespected() {
        auto o=options();NativeAppSession a("/fixture/lock.json",o),b("/fixture/lock.json",o);
        QVERIFY(a.prepare());QVERIFY(!b.prepare());a.stop();QVERIFY(b.prepare());b.stop();
        NativeAppSession c("/fixture/link.json",o);QVERIFY(QDir().mkpath(temp.filePath("other")));
        QVERIFY(QFile::link(temp.filePath("other"),c.profilePath()));QVERIFY(!c.prepare());
    }
    void ownedProfilesKeepAccountDataAfterStoppingAndRecreatingTheSession() {
        for(int application=0;application<5;++application){
            auto o=options();
            if(application==1)o.application=NativeAppOptions::Notion;
            if(application>=2){o.application=NativeAppOptions::Web;o.webService=application==2?"notion-web":application==3?"youtube":"spotify-web";}
            if(application==3){o.executable.clear();o.browserExecutable=QStringLiteral(ISLAND_NATIVE_RECORDER);o.browserKind="firefox";}
            const auto config=temp.filePath(QString("remembered-account-%1.json").arg(application));
            QString profile;
            {
                NativeAppSession first(config,o);first.setRole("panel");profile=first.profilePath();QVERIFY(first.prepare());
                NativeAppSession simultaneous(config,o);simultaneous.setRole("panel");QVERIFY(!simultaneous.prepare());
                QFile account(profile+"/account-state-fixture");QVERIFY(account.open(QIODevice::WriteOnly));QCOMPARE(account.write("remembered owned account"),qint64(24));account.close();
                first.stop();QVERIFY(QFile::exists(account.fileName()));
            }
            NativeAppSession reopened(config,o);reopened.setRole("panel");QCOMPARE(reopened.profilePath(),profile);QVERIFY(reopened.prepare());
            QFile account(profile+"/account-state-fixture");QVERIFY(account.open(QIODevice::ReadOnly));QCOMPARE(account.readAll(),QByteArray("remembered owned account"));
            NativeAppSession independent(config+"-other",o);independent.setRole("panel");QVERIFY(independent.profilePath()!=profile);
            reopened.stop();
        }
    }
    void previewAndRegularFilesCannotLaunchAClient() {
        auto o=options();o.preview=true;NativeAppSession preview("/fixture/preview.json",o);QVERIFY(!preview.prepare());
        o.preview=false;NativeAppSession a("/fixture/file.json",o);QVERIFY(a.prepare());
        QFile fake(temp.filePath(a.socketName()));QVERIFY(fake.open(QIODevice::WriteOnly));fake.write("not a socket");fake.close();
        QVERIFY(!a.start());QVERIFY(!a.running());
    }
    void ownedProcessReceivesOnlyThePrivateWaylandDisplay() {
        auto o=options();NativeAppSession a("/fixture/process.json",o);QVERIFY(a.prepare());
        const int probe=::socket(AF_UNIX,SOCK_STREAM,0);
        if(probe<0){
            if(errno==EPERM || errno==EACCES)QSKIP("This execution environment denies private Unix sockets; run on NixOS.");
            QFAIL(std::strerror(errno));
        }
        ::close(probe);
        QLocalServer server;
        if(!server.listen(temp.filePath(a.socketName()))) {
            const auto error=server.errorString();
            if(error.contains("Operation not permitted") || error.contains("Permission denied"))QSKIP("This execution environment denies private Unix sockets; run on NixOS.");
            QFAIL(qPrintable(error));
        }
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE"};
        const auto result=temp.filePath("client.json");qputenv("DEV_ISLAND_NATIVE_FIXTURE",result.toUtf8());
        QVERIFY(a.start());QTRY_VERIFY(QFile::exists(result));QTRY_VERIFY(!a.running());
        QFile f(result);QVERIFY(f.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(data["display"].toString(),a.socketName());QCOMPARE(data["platform"].toString(),QString("wayland"));
        QVERIFY(data["outerDisplay"].toString().isEmpty());QVERIFY(data["qtPluginPath"].toString().isEmpty());
    }
    void telegramFallsBackOnlyForUnresponsiveAudioAndStopCancelsTheProbe(){
        const ScopedEnvironment restore{"PATH","PIPEWIRE_RUNTIME_DIR","PIPEWIRE_REMOTE","ALSOFT_DRIVERS","DEV_ISLAND_NATIVE_FIXTURE"};
        QTemporaryDir isolated;
        QVERIFY(isolated.isValid());
        qputenv("PATH",isolated.path().toUtf8());
        qputenv("PIPEWIRE_RUNTIME_DIR",isolated.path().toUtf8());
        qunsetenv("PIPEWIRE_REMOTE");qunsetenv("ALSOFT_DRIVERS");
        const auto report=isolated.filePath("client.json");
        qputenv("DEV_ISLAND_NATIVE_FIXTURE",report.toUtf8());
        QFile audio(isolated.filePath("pipewire-0"));QVERIFY(audio.open(QIODevice::WriteOnly));audio.close();
        // The recorder runs as a long-lived fake pw-cli until Stop or deadline.
        QVERIFY(QFile::link(QStringLiteral(ISLAND_NATIVE_RECORDER),isolated.filePath("pw-cli")));
        auto o=options();NativeAppSession client("/fixture/audio.json",o);
        QVERIFY(::mknod(temp.filePath(client.socketName()).toLocal8Bit().constData(),S_IFSOCK|0600,0)==0);
        QVERIFY(client.prepare());QVERIFY(client.start());QVERIFY(client.running());client.stop();
        QTest::qWait(850);QVERIFY(!client.running());QVERIFY(!QFileInfo::exists(report));
        QVERIFY(client.prepare());QVERIFY(client.start());
        QTRY_VERIFY(QFileInfo::exists(report));QTRY_VERIFY(!client.running());
        QFile file(report);QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object()["audioDriver"].toString(),"alsa");file.close();
        QVERIFY(file.remove());
        qputenv("ALSOFT_DRIVERS","pulse");
        QVERIFY(client.prepare());QVERIFY(client.start());QTRY_VERIFY(QFileInfo::exists(report));QTRY_VERIFY(!client.running());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object()["audioDriver"].toString(),"pulse");
    }
    void actualCompositorComponentResolvesBeforeAnySocketIsCreated() {
#if ISLAND_TEST_NATIVE_COMPOSITOR
        QQmlEngine engine;QQmlComponent c(&engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_NATIVE_HOST_QML)));
        QVERIFY2(c.isReady(),qPrintable(c.errorString()));
#else
        QSKIP("Qt Wayland Compositor was not enabled in this build.");
#endif
    }
    void notionReturnWaitsForTheCapturedInstanceAndKeepsItsPrimaryProcess(){
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE"};
        const auto result=temp.filePath("notion-enter.json");qputenv("DEV_ISLAND_NATIVE_FIXTURE",result.toUtf8());
        auto o=options();o.application=NativeAppOptions::Notion;
        NativeAppSession notion("/fixture/notion-enter.json",o);QVERIFY(notion.prepare());
        QVERIFY(::mknod(QFile::encodeName(temp.filePath(notion.socketName())).constData(),S_IFSOCK|0600,0)==0);
        QSignalSpy activated(&notion,&NativeAppSession::linkActivated);
        QVERIFY(notion.start());
        // Dispatch immediately, before the recorder can publish its instance
        // id. The bounded retry must enter the original sandbox once ready.
        const QUrl callback("notion://www.notion.so/desktop-app-callback?token=enter-fixture");
        QVERIFY(notion.openLink(callback));QTRY_COMPARE(activated.size(),1);QTRY_VERIFY(QFile::exists(result));QTRY_VERIFY(QFile::exists(result+".link"));
        QFile primary(result);QVERIFY(primary.open(QIODevice::ReadOnly));const auto original=QJsonDocument::fromJson(primary.readAll()).object();
        QFile forwarded(result+".link");QVERIFY(forwarded.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(forwarded.readAll()).object();
        QCOMPARE(data["args"].toArray(),(QJsonArray{"enter","123456789","/app/bin/electron-wrapper","--ozone-platform=wayland","--user-data-dir="+notion.profilePath()+"/user-data",callback.toString(QUrl::FullyEncoded)}));
        QCOMPARE(data["display"].toString(),notion.socketName());QVERIFY(notion.running());
        QVERIFY(::kill(pid_t(original["pid"].toInteger()),0)==0);
        NativeAppSession rival("/fixture/notion-enter.json",o);QVERIFY(!rival.prepare());
        notion.stop();QTRY_VERIFY(!notion.running());
    }
    void notionReturnNeverFallsBackToAnotherSandboxForAnInvalidInstance(){
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE","DEV_ISLAND_NATIVE_INSTANCE_FIXTURE"};
        const auto result=temp.filePath("notion-invalid-instance.json");qputenv("DEV_ISLAND_NATIVE_FIXTURE",result.toUtf8());qputenv("DEV_ISLAND_NATIVE_INSTANCE_FIXTURE","com.notion.app.desktop.notion");
        auto o=options();o.application=NativeAppOptions::Notion;
        NativeAppSession notion("/fixture/notion-invalid-instance.json",o);QVERIFY(notion.prepare());
        QVERIFY(::mknod(QFile::encodeName(temp.filePath(notion.socketName())).constData(),S_IFSOCK|0600,0)==0);
        QVERIFY(notion.start());QTRY_VERIFY(QFile::exists(result));
        QSignalSpy activated(&notion,&NativeAppSession::linkActivated);
        QVERIFY(notion.openLink(QUrl("notion://www.notion.so/desktop-app-callback?token=invalid-instance-fixture")));
        QTRY_VERIFY(notion.linkStatus().contains("not ready"));
        QVERIFY(!QFile::exists(result+".link"));QCOMPARE(activated.size(),0);QVERIFY(notion.running());
        notion.stop();QTRY_VERIFY(!notion.running());
    }
    void stoppingNotionCancelsAPendingReturnBeforeAnotherLaunch(){
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE","DEV_ISLAND_NATIVE_INSTANCE_FIXTURE"};
        const auto result=temp.filePath("notion-cancel-return.json");qputenv("DEV_ISLAND_NATIVE_FIXTURE",result.toUtf8());qputenv("DEV_ISLAND_NATIVE_INSTANCE_FIXTURE","");
        auto o=options();o.application=NativeAppOptions::Notion;
        NativeAppSession notion("/fixture/notion-cancel-return.json",o);QVERIFY(notion.prepare());
        QVERIFY(::mknod(QFile::encodeName(temp.filePath(notion.socketName())).constData(),S_IFSOCK|0600,0)==0);
        QVERIFY(notion.start());QTRY_VERIFY(QFile::exists(result));
        QSignalSpy activated(&notion,&NativeAppSession::linkActivated);
        QVERIFY(notion.openLink(QUrl("notion://www.notion.so/desktop-app-callback?token=cancel-fixture")));
        notion.stop();QTRY_VERIFY(!notion.running());qputenv("DEV_ISLAND_NATIVE_INSTANCE_FIXTURE","123456789");QVERIFY(notion.prepare());QVERIFY(notion.start());
        QTest::qWait(150);QVERIFY(notion.running());QCOMPARE(activated.size(),0);QVERIFY(!QFile::exists(result+".link"));
        notion.stop();QTRY_VERIFY(!notion.running());
    }
    void failedNotionReturnDoesNotReopenOrReplaceItsOwnedSession(){
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE","DEV_ISLAND_NATIVE_LINK_EXIT_FIXTURE"};
        const auto result=temp.filePath("notion-failed-return.json");qputenv("DEV_ISLAND_NATIVE_FIXTURE",result.toUtf8());qputenv("DEV_ISLAND_NATIVE_LINK_EXIT_FIXTURE","9");
        auto o=options();o.application=NativeAppOptions::Notion;
        NativeAppSession notion("/fixture/notion-failed-return.json",o);QVERIFY(notion.prepare());
        QVERIFY(::mknod(QFile::encodeName(temp.filePath(notion.socketName())).constData(),S_IFSOCK|0600,0)==0);
        QVERIFY(notion.start());QTRY_VERIFY(QFile::exists(result));
        QSignalSpy activated(&notion,&NativeAppSession::linkActivated);
        QVERIFY(notion.openLink(QUrl("notion://www.notion.so/desktop-app-callback?token=failed-helper-fixture")));
        QTRY_VERIFY(notion.linkStatus().startsWith("Notion could not accept"));
        QCOMPARE(activated.size(),0);QVERIFY(notion.running());QVERIFY(QFile::exists(result+".link"));
        NativeAppSession rival("/fixture/notion-failed-return.json",o);QVERIFY(!rival.prepare());
        notion.stop();QTRY_VERIFY(!notion.running());
    }
    void notionStopTargetsOnlyTheCapturedNumericInstance() {
        const int probe=::socket(AF_UNIX,SOCK_STREAM,0);
        if(probe<0){if(errno==EPERM || errno==EACCES)QSKIP("Private Unix sockets are unavailable; test on NixOS.");QFAIL(std::strerror(errno));}
        ::close(probe);
        auto o=options();o.application=NativeAppOptions::Notion;NativeAppSession notion("/fixture/notion-stop.json",o);
        QVERIFY(notion.prepare());QLocalServer server;QVERIFY(server.listen(temp.filePath(notion.socketName())));
        const ScopedEnvironment restore{"DEV_ISLAND_NATIVE_FIXTURE"};
        const auto result=temp.filePath("notion-process.json");qputenv("DEV_ISLAND_NATIVE_FIXTURE",result.toUtf8());
        QVERIFY(notion.start());QTRY_VERIFY(QFile::exists(result));QVERIFY(notion.running());
        notion.surfaceReady();QVERIFY(notion.attached());
        QVERIFY(notion.openLink(QUrl("notion://www.notion.so/desktop-app-callback?token=fixture-only")));
        QTRY_VERIFY(QFile::exists(result+".link"));QFile forwarded(result+".link");QVERIFY(forwarded.open(QIODevice::ReadOnly));
        const auto data=QJsonDocument::fromJson(forwarded.readAll()).object();
        const auto linkArgs=data["args"].toArray();QCOMPARE(linkArgs.first().toString(),QString("enter"));QCOMPARE(linkArgs[1].toString(),QString("123456789"));QCOMPARE(linkArgs[2].toString(),QString("/app/bin/electron-wrapper"));QVERIFY(linkArgs.last().toString().startsWith("notion://"));QVERIFY(!linkArgs.contains("run"));QVERIFY(!linkArgs.contains("@@u"));QVERIFY(!linkArgs.contains("--instance-id-fd=200"));QCOMPARE(data["display"].toString(),notion.socketName());
        QVERIFY(notion.running());notion.stop();
        QTRY_VERIFY(QFile::exists(result+".kill"));QFile killed(result+".kill");QVERIFY(killed.open(QIODevice::ReadOnly));
        const auto args=QJsonDocument::fromJson(killed.readAll()).array();
        QCOMPARE(args,QJsonArray({"kill","123456789"}));QTRY_VERIFY(!notion.running());
    }
    void virtualOutputTracksViewportWithoutFollowingThePanelWindow() {
#if ISLAND_TEST_NATIVE_COMPOSITOR
        QWaylandCompositor compositor;QWaylandOutput output(&compositor,nullptr);
        NativeAppSession session("/fixture/output.json",options());
        session.configureOutput(&output,900,560);QCOMPARE(output.currentMode().size(),QSize(900,560));
        QVERIFY(!output.sizeFollowsWindow());
        session.configureOutput(&output,720,480);QCOMPARE(output.currentMode().size(),QSize(720,480));
#else
        QSKIP("Qt Wayland Compositor is not enabled.");
#endif
    }
};
QTEST_MAIN(NativeTests)
#include "test_native_telegram.moc"
