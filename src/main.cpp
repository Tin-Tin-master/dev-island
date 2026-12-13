#include "Backend.h"
#include "WebClipboardChannel.h"
#include "PanelInspector.h"
#include "PanelManager.h"
#include "TerminalView.h"
#include "MemoryReport.h"
#include <QCommandLineParser>
#include <QDir>
#include <QDesktopServices>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonDocument>
#include <QLockFile>
#include <QPainterPath>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QQuickItem>
#include <QRegion>
#include <QScreen>
#include <QTextStream>
#include <QTimer>
#include <QUuid>
#include <QThread>
#include <QSGRendererInterface>
#include <csignal>
#include <unistd.h>
#include <memory>
#ifdef ISLAND_HAVE_SPOTIFY_WEB
#include <QtWebEngineQuick/qtwebenginequickglobal.h>
#endif
#ifdef ISLAND_HAVE_LAYER_SHELL
#include <LayerShellQt/Window>
#endif

int main(int argc, char **argv)
{
    bool headless = false;
#ifdef ISLAND_HAVE_SPOTIFY_WEB
    bool webClientRequest = false;
#endif
    for(int i=1;i<argc;++i)if(QByteArray(argv[i])=="--render-timing")qputenv("QSG_RENDER_TIMING","1");
    for (int i = 1; i < argc; ++i) {
        const QByteArray arg(argv[i]);
#ifdef ISLAND_HAVE_SPOTIFY_WEB
        if(arg=="--embedded-web-client" || arg.startsWith("--embedded-web-client=")
            || arg=="--app-window" || arg.startsWith("--app-window="))webClientRequest=true;
#endif
        if (arg == "--inspect-panels" || arg == "--print-config" || arg == "--install-panel-widget"
            || arg == "--remove-panel-widget" || arg.startsWith("--install-panel-widget=")
            || arg == "--enable-panel-mode" || arg == "--disable-panel-mode"
            || arg.startsWith("--enable-panel-mode=") || arg.startsWith("--disable-panel-mode=")
            || arg.startsWith("--remove-panel-widget=") || arg == "--help"
            || arg == "--stop-floating" || arg == "--memory-report" || arg == "-h" || arg == "--version" || arg == "-v") headless = true;
        if(arg=="--notion-link" || arg.startsWith("--notion-link="))headless=true;
        if(arg=="--restore-notion-handler" || arg=="--ui-preset" || arg.startsWith("--ui-preset="))headless=true;
    }
#if defined(ISLAND_HAVE_SPOTIFY_WEB) || defined(ISLAND_HAVE_NATIVE_TELEGRAM)
    if(!headless){
        QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#ifdef ISLAND_HAVE_SPOTIFY_WEB
        // The Island UI hosts owned clients; Chromium belongs only to a web
        // helper or standalone web window, not the idle launcher process.
        if(webClientRequest)QtWebEngineQuick::initialize();
#endif
    }
#endif
    std::unique_ptr<QCoreApplication> app;
    if (headless) app = std::make_unique<QCoreApplication>(argc, argv);
    else {
        auto gui = std::make_unique<QGuiApplication>(argc, argv);
        gui->setQuitOnLastWindowClosed(false);
        app = std::move(gui);
    }
    QCoreApplication::setApplicationName("dev-island");
    QCoreApplication::setApplicationVersion("0.35.0");
    QCommandLineParser parser;
    parser.setApplicationDescription("Dev Island floating launcher and experimental full-panel island");
    parser.addHelpOption(); parser.addVersionOption();
    parser.addOptions({
        QCommandLineOption("memory-report", "Print a read-only RAM snapshot for Island and its owned processes, then exit."),
        QCommandLineOption("ui-preset", "Apply the Classic or Coucou comparison preset and exit.", "classic|coucou"),
        QCommandLineOption("config", "Use a separate JSON configuration.", "path", Backend::defaultConfigPath()),
        QCommandLineOption("dry-run", "Show actions without launching applications."),
        QCommandLineOption("windowed", "Use a regular window rather than a Wayland layer surface."),
        QCommandLineOption("show", "Expand Floating, or request the existing instance instead of opening a duplicate."),
        QCommandLineOption("request-token", "Internal presentation handoff token.", "uuid"),
        QCommandLineOption("reuse", "Start Floating collapsed, or exit quietly if it is already running."),
        QCommandLineOption("startup", "Start the saved presentation on login and optionally open its main menu."),
        QCommandLineOption("stop-floating", "End this profile's Floating process and its embedded sessions; keep panel widgets and saved data."),
        QCommandLineOption("native-notion", "Open installed Notion inside Floating."),
        QCommandLineOption("assistant", "Open one of your added assistant sections.", "id"),
        QCommandLineOption("app-window", "Open a supported service as a separate desktop app window.", "service"),
        QCommandLineOption("embedded-web-client", "Internal web renderer on a private Island Wayland display.", "service"),
        QCommandLineOption("notion-link", "Deliver a browser return link to the active Island Notion.", "url"),
        QCommandLineOption("restore-notion-handler", "Restore the Notion link default saved by Island."),
        QCommandLineOption("native-telegram", "Open the installed Telegram hosting preview in Floating."),
        QCommandLineOption("render-timing", "Print Qt scene-graph rendering timings for local diagnosis."),
        QCommandLineOption("web-page", "Open Telegram or Notion in Floating (Web build only).", "page"),
        QCommandLineOption("spotify-web", "Open the experimental Spotify Web page in Floating (Web build only)."),
        QCommandLineOption("inspect-panels", "Print read-only Plasma panel metadata as JSON and exit."),
        QCommandLineOption("install-panel-widget", "Back up and add Dev Island to a native top panel.", "id"),
        QCommandLineOption("remove-panel-widget", "Remove only the Dev Island widget from a top panel.", "id"),
        QCommandLineOption("enable-panel-mode", "Back up and enable the experimental full-panel island.", "id"),
        QCommandLineOption("disable-panel-mode", "Remove the full-panel island and release its temporary geometry bindings.", "id"),
        QCommandLineOption("print-config", "Print the configuration path and exit without writing."),
        QCommandLineOption("top-gap", "Override the saved Floating top gap for this run.", "pixels"),
        QCommandLineOption("smoke-test", "Load and expand the UI, then exit automatically."),
        QCommandLineOption("screenshot", "Save a diagnostic image of this window.", "path")
    });
    parser.process(*app);
    if(parser.isSet("memory-report")){
        for(const auto &name:parser.optionNames())if(name!="memory-report"){
            QTextStream(stderr)<<"Use --memory-report separately from other actions.\n";return 2;
        }
        QTextStream(stdout)<<QJsonDocument(memoryReport()).toJson(QJsonDocument::Indented);return 0;
    }
    if(parser.isSet("ui-preset")){
        for(const auto &name:parser.optionNames())if(name!="config"&&name!="ui-preset"){QTextStream(stderr)<<"Use --ui-preset separately from other actions.\n";return 2;}
        const auto preset=parser.value("ui-preset");if((preset!="classic"&&preset!="coucou")||parser.isSet("dry-run")||parser.isSet("embedded-web-client")){QTextStream(stderr)<<"Use --ui-preset classic or coucou, without --dry-run.\n";return 2;}
        Preferences preferences(Preferences::pathFor(parser.value("config")));auto draft=preferences.values();draft["interfaceStyle"]=preset;draft["motionProfile"]=preset;if(preset=="coucou")draft["animationsEnabled"]=true;
        if(!preferences.save(draft,preferences.values())){QTextStream(stderr)<<preferences.status()<<'\n';return 1;}
        QTextStream(stdout)<<"UI preset: "<<preset<<" (existing shortcuts and sessions preserved).\n";return 0;
    }
    if(parser.isSet("embedded-web-client") || parser.isSet("app-window")){
        const bool standalone=parser.isSet("app-window");
        const auto service=parser.value(standalone?"app-window":"embedded-web-client");QString error;
        if(!NativeAppSession::validWebService(service) || parser.isSet("dry-run") || headless || (standalone && parser.isSet("embedded-web-client"))){QTextStream(stderr)<<"Invalid embedded web request.\n";return 2;}
#ifdef ISLAND_HAVE_SPOTIFY_WEB
        if(!standalone && (QGuiApplication::platformName()!="wayland" || !NativeAppSession::validateWebDisplay(qEnvironmentVariable("XDG_RUNTIME_DIR"),qEnvironmentVariable("WAYLAND_DISPLAY"),error))){
            QTextStream(stderr)<<(error.isEmpty()?"Embedded web requires its private Wayland display.":error)<<'\n';return 2;
        }
        qobject_cast<QGuiApplication *>(app.get())->setQuitOnLastWindowClosed(true);
        registerTerminalTypes();
        WebClipboardChannel clipboardChannel;
        if(!standalone)QObject::connect(&clipboardChannel,&WebClipboardChannel::quitRequested,app.get(),&QCoreApplication::quit);
        std::unique_ptr<QObject> policy;
        if(service=="spotify-web")policy=std::make_unique<SpotifyWebPolicy>(false);
        else policy=std::make_unique<ServiceWebPolicy>(service=="telegram-web"?"telegram":service=="notion-web"?"notion":service,false);
        if(auto *p=qobject_cast<ServiceWebPolicy *>(policy.get()))QObject::connect(p,&ServiceWebPolicy::externalLinkRequested,app.get(),[standalone,&clipboardChannel](const QUrl &url){if(standalone)QDesktopServices::openUrl(url);else clipboardChannel.openExternal(url);});
        if(auto *p=qobject_cast<SpotifyWebPolicy *>(policy.get()))QObject::connect(p,&SpotifyWebPolicy::externalLinkRequested,app.get(),[standalone,&clipboardChannel](const QUrl &url){if(standalone)QDesktopServices::openUrl(url);else clipboardChannel.openExternal(url);});
        QQmlApplicationEngine embeddedEngine;
        embeddedEngine.setInitialProperties({{"lowMemory",qEnvironmentVariable("DEV_ISLAND_WEB_MEMORY_MODE")=="low-memory"},{"policy",QVariant::fromValue(policy.get())},{"standalone",standalone},{"spotify",service=="spotify-web"},{"clipboardChannel",standalone?QVariant::fromValue(static_cast<QObject *>(nullptr)):QVariant::fromValue(static_cast<QObject *>(&clipboardChannel))}});
        QObject::connect(&embeddedEngine,&QQmlApplicationEngine::quit,app.get(),&QCoreApplication::quit);
        embeddedEngine.loadFromModule("DevIsland","EmbeddedWebWindow");
        if(embeddedEngine.rootObjects().isEmpty())return 1;
        return app->exec();
#else
        QTextStream(stderr)<<"This build does not include WebEngine.\n";return 2;
#endif
    }
    if(parser.isSet("restore-notion-handler")){
        if(parser.isSet("dry-run")){QTextStream(stderr)<<"Handler changes are disabled in preview.\n";return 2;}
        QString error;if(!NotionLinkBridge::restore(error)){QTextStream(stderr)<<error<<'\n';return 1;}return 0;
    }
    if(parser.isSet("notion-link")){
        if(parser.isSet("dry-run")){QTextStream(stderr)<<"Return-link delivery is disabled in preview.\n";return 2;}
        QString error;if(!NotionLinkBridge::deliver(QUrl(parser.value("notion-link")),error)){QTextStream(stderr)<<error<<'\n';return 1;}
        return 0;
    }
    const auto servicePage=parser.value("web-page");
    const auto assistantPage=parser.value("assistant");
    if(parser.isSet("assistant") && (!AssistantSections::validId(assistantPage) || parser.isSet("native-notion") || parser.isSet("native-telegram") || parser.isSet("web-page") || parser.isSet("spotify-web"))){QTextStream(stderr)<<"Choose one valid assistant section.\n";return 2;}
    if((parser.isSet("native-telegram") || parser.isSet("native-notion")) && (parser.isSet("web-page") || parser.isSet("spotify-web") || (parser.isSet("native-telegram") && parser.isSet("native-notion")))){QTextStream(stderr)<<"Choose one native app or one web page.\n";return 2;}
    if(parser.isSet("web-page") && (parser.isSet("spotify-web") || (servicePage!="telegram" && servicePage!="notion"))) {
        QTextStream(stderr)<<"Use --web-page telegram or --web-page notion; choose one web page.\n";return 2;
    }
    const auto nativeRequest=!assistantPage.isEmpty()?assistantPage:parser.isSet("native-notion")?QString("notion-native"):parser.isSet("native-telegram")?QString("telegram-native"):QString();
    const auto requestedWebPage=parser.isSet("spotify-web")?QString("spotify-web"):servicePage;
    const auto requestNonce = parser.value("request-token");
    if(parser.isSet("request-token") && (QUuid(requestNonce).isNull() || !parser.isSet("show"))) {
        QTextStream(stderr)<<"--request-token requires --show and a valid UUID.\n"; return 2;
    }
#ifndef ISLAND_HAVE_SPOTIFY_WEB
    if(!requestedWebPage.isEmpty()){QTextStream(stderr)<<"Web pages are not enabled in this build. Use nix run .#web -- --show\n";return 2;}
#endif
    QString panelAction;
    for (const auto *option : {"install-panel-widget", "remove-panel-widget", "enable-panel-mode", "disable-panel-mode"}) {
        if (!parser.isSet(option)) continue;
        if (!panelAction.isEmpty()) { QTextStream(stderr) << "Choose one panel action.\n"; return 2; }
        panelAction = QLatin1String(option);
    }
    if (!panelAction.isEmpty()) {
        if (parser.isSet("dry-run")) {
            QTextStream(stderr) << "--dry-run previews launcher actions only. Do not combine it with panel installation.\n";
            return 2;
        }
        const bool remove = panelAction == "remove-panel-widget" || panelAction == "disable-panel-mode";
        const bool fullPanel = panelAction == "enable-panel-mode" || panelAction == "disable-panel-mode";
        bool valid = false;
        const int id = parser.value(panelAction).toInt(&valid);
        if (!valid || id <= 0) { QTextStream(stderr) << "Invalid panel ID.\n"; return 2; }
        ModeState mode;auto modeRevision=mode.revision();
        if(fullPanel && !mode.canEdit()){QTextStream(stderr)<<mode.status()<<'\n';return 1;}
        const auto previousMode=mode.mode();const int previousPanel=mode.panelId();
        const bool quiesce=fullPanel && !remove && previousMode=="panel";
        QString output, error;
        if (fullPanel && !checkLegacyPanelSessions(id, quiesce ? previousPanel : 0, Backend::defaultConfigPath(), error)) {
            QTextStream(stderr) << error << '\n'; return 1;
        }
        if(quiesce) {
            // Release the running version's host before its replacement is
            // loaded and captures native layout values. Keep revisions guarded.
            if(!mode.select("floating",0,modeRevision,true)){QTextStream(stderr)<<mode.status()<<'\n';return 1;}
            modeRevision=mode.revision();
        }
        if (!managePanelWidget(id, remove, output, error, fullPanel)) {
            if(quiesce && !mode.select(previousMode,previousPanel,modeRevision,true))error+="\n"+mode.status();
            QTextStream(stderr) << error << '\n'; return 1;
        }
        if(fullPanel && !remove && !SessionControl::upgradeManagedStartup(SessionControl::defaults(Backend::defaultConfigPath(),false),error)) {QTextStream(stderr)<<error<<'\n';return 1;}
        if(fullPanel && (!remove || (mode.mode()=="panel" && mode.panelId()==id)))
            if(!mode.select(remove?"floating":"panel",remove?0:id,modeRevision,true)){QTextStream(stderr)<<mode.status()<<'\n';return 1;}
        QTextStream(stdout) << output << '\n'; return 0;
    }
    if (parser.isSet("print-config")) { QTextStream(stdout) << parser.value("config") << '\n'; return 0; }
    if (parser.isSet("inspect-panels")) {
        QString output, error;
        if (!inspectPanels(output, error)) { QTextStream(stderr) << error << '\n'; return 1; }
        QTextStream(stdout) << output << '\n'; return 0;
    }
    bool validGap;
    const int gap = parser.isSet("top-gap") ? parser.value("top-gap").toInt(&validGap) : -1;
    if (parser.isSet("top-gap") && (!validGap || gap < 0 || gap > 2000)) { QTextStream(stderr) << "Invalid --top-gap.\n"; return 2; }
    const auto config = QFileInfo(parser.value("config")).absoluteFilePath();
    bool startupOpenMain=false;
    if(parser.isSet("startup")) {
        if(parser.isSet("show") || parser.isSet("reuse") || parser.isSet("request-token") || !nativeRequest.isEmpty() || !requestedWebPage.isEmpty()) {
            QTextStream(stderr)<<"Use --startup separately from explicit presentation requests.\n";return 2;
        }
        Preferences startupPreferences(Preferences::pathFor(config));
        ModeState startupMode;
        if(!startupPreferences.canEdit() || !startupMode.canEdit()) {
            QTextStream(stderr)<<"Cannot apply login startup: "<<(startupPreferences.canEdit()?startupMode.status():startupPreferences.status())<<'\n';return 1;
        }
        // Plasma creates the selected panel widget independently of this helper.
        // Its startup hook opens Home after native geometry becomes ready.
        if(startupMode.mode()=="panel")return 0;
        startupOpenMain=startupPreferences.values().value("startupOpenMain",true).toBool();
    }
    if(!assistantPage.isEmpty()){
        AssistantSections requestedSections(config,true);
        if(!requestedSections.contains(assistantPage)){QTextStream(stderr)<<"Add this assistant section in Island first.\n";return 2;}
    }
    QDir().mkpath(QFileInfo(config).absolutePath());
    if (parser.isSet("stop-floating")) {
        if (parser.isSet("dry-run")) { QTextStream(stderr) << "Do not combine --stop-floating with --dry-run.\n"; return 2; }
        QLockFile running(config + ".instance.lock");
        if (running.tryLock(0)) { QTextStream(stdout) << "Floating is not running for this profile.\n"; return 0; }
        qint64 pid = 0; QString host, name;
        if (!running.getLockInfo(&pid, &host, &name) || pid <= 1 || pid == QCoreApplication::applicationPid()) {
            QTextStream(stderr) << "Cannot identify the Floating process. Nothing was stopped.\n"; return 1;
        }
        const QFileInfo process("/proc/" + QString::number(pid));
        const auto executable = QFileInfo(process.filePath() + "/exe").canonicalFilePath();
        const auto base = QFileInfo(executable).fileName();
        if (process.ownerId() != uint(geteuid()) || (base != "dev-island" && base != ".dev-island-wrapped")) {
            QTextStream(stderr) << "The lock does not identify your Dev Island process. Nothing was stopped.\n"; return 1;
        }
        if (::kill(pid_t(pid), SIGTERM) != 0) { QTextStream(stderr) << "Cannot stop Floating.\n"; return 1; }
        for (int i = 0; i < 200; ++i) {
            // Reacquiring the profile lock also handles a process that exited
            // before /proc is reaped. No broad process-name kill is used.
            if (running.tryLock(0)) { QTextStream(stdout) << "Floating stopped. Panel widgets and saved data were kept.\n"; return 0; }
            QThread::msleep(25);
        }
        QTextStream(stderr) << "Floating has not exited yet. No other process was stopped.\n"; return 1;
    }
    const auto initialRequest = SessionControl::requestToken(config);
    // This lock only prevents duplicate floating windows. Transactions use .lock.
    QLockFile lock(config + ".instance.lock");
    if (!lock.tryLock(0)) {
        if (lock.error() != QLockFile::LockFailedError) {
            QTextStream(stderr) << "Cannot lock this Floating configuration. Check its folder permissions.\n"; return 1;
        }
        if (parser.isSet("show") || startupOpenMain || !nativeRequest.isEmpty() || !requestedWebPage.isEmpty()) {
            qint64 pid = 0; QString host, name;
            const auto current = QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
            if (!lock.getLockInfo(&pid, &host, &name)
                || QFileInfo("/proc/" + QString::number(pid) + "/exe").canonicalFilePath() != current) {
                QTextStream(stderr) << "A different Dev Island build is still running (PID " << pid
                    << "). Run this release with --stop-floating, then start it again. Saved settings are kept; embedded sessions end when stopped.\n";
                return 1;
            }
            QString error;
            if (SessionControl::requestExisting(config, error,startupOpenMain?QString("home"):!nativeRequest.isEmpty()?nativeRequest:requestedWebPage,requestNonce)) return 0;
            QTextStream(stderr) << error << '\n'; return 1;
        }
        if (parser.isSet("reuse") || parser.isSet("startup")) return 0;
        QTextStream(stderr) << "Another instance uses this configuration.\n"; return 1;
    }
    if(!requestNonce.isEmpty()) {
        QString error;
        if(!SessionControl::requestExisting(config,error,!nativeRequest.isEmpty()?nativeRequest:requestedWebPage,requestNonce)) {
            QTextStream(stderr)<<error<<'\n';return 1;
        }
    }
    Backend backend(config, parser.isSet("dry-run"));
    if(!assistantPage.isEmpty() && !backend.assistantSections()->contains(assistantPage)){QTextStream(stderr)<<"Add this assistant section in Island first.\n";return 2;}
#ifdef ISLAND_HAVE_SPOTIFY_WEB
    backend.setWebAvailable(true);
#endif
    if(!assistantPage.isEmpty() && backend.assistantSections()->isWeb(assistantPage) && !backend.webAvailable()){
        QTextStream(stderr)<<"This section requires the Web build. Use nix run .#web -- --assistant "<<assistantPage<<'\n';return 2;
    }
    const bool preview=parser.isSet("dry-run");
    const auto installedHelper=QStringLiteral(ISLAND_PTY_EXECUTABLE);
    backend.terminalSession()->setHelperExecutable(QFileInfo(installedHelper).isExecutable()?installedHelper:QCoreApplication::applicationDirPath()+"/dev-island-pty");
    backend.assistantSections()->setHelperExecutable(QFileInfo(installedHelper).isExecutable()?installedHelper:QCoreApplication::applicationDirPath()+"/dev-island-pty");
    registerTerminalTypes();
    const auto installedExecutable = QStringLiteral(ISLAND_RUNTIME_EXECUTABLE);
    backend.sessionManager()->configureRuntime(QFileInfo(installedExecutable).isExecutable()
        ? installedExecutable : QCoreApplication::applicationFilePath(), QStringLiteral(ISLAND_INSTALL_PREFIX));
    backend.nativeNotionSession()->setIslandExecutable(QFileInfo(installedExecutable).isExecutable()?installedExecutable:QCoreApplication::applicationFilePath());
    backend.assistantSections()->configureRuntime(QFileInfo(installedExecutable).isExecutable()?installedExecutable:QCoreApplication::applicationFilePath(),"floating");
    QQmlApplicationEngine engine;
    engine.setInitialProperties({{"backend", QVariant::fromValue(&backend)}, {"topGapOverride", gap},{"initialPage",!assistantPage.isEmpty()?assistantPage:parser.isSet("native-notion")?QString("notion"):parser.isSet("native-telegram")?QString("telegram"):backend.webAvailable()&&!requestedWebPage.isEmpty()?(requestedWebPage=="telegram"?QString("telegram-web"):requestedWebPage=="notion"?QString("notion-web"):requestedWebPage):startupOpenMain?QString("home"):QString("shortcuts")}});
    engine.loadFromModule("DevIsland", "Main");
    if (engine.rootObjects().isEmpty()) return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    if (!window) return 1;
    const auto updateAvailableScreen=[window]{if(window->screen())window->setProperty("availableScreenRect",window->screen()->availableGeometry());};
    auto availableScreenConnection=std::make_shared<QMetaObject::Connection>();
    const auto watchAvailableScreen=[window,updateAvailableScreen,availableScreenConnection](QScreen *screen){
        QObject::disconnect(*availableScreenConnection);updateAvailableScreen();
        if(screen)*availableScreenConnection=QObject::connect(screen,&QScreen::availableGeometryChanged,window,updateAvailableScreen);
    };
    watchAvailableScreen(window->screen());
    QObject::connect(window,&QWindow::screenChanged,window,watchAvailableScreen);
#ifdef ISLAND_HAVE_LAYER_SHELL
    if (QGuiApplication::platformName() == "wayland" && !parser.isSet("windowed")) {
        window->setProperty("layerSurface", true);
        auto *layer = LayerShellQt::Window::get(window);
        layer->setLayer(LayerShellQt::Window::LayerTop);
        const auto updatePlacement = [layer, window, &backend] {
            layer->setScreen(window->screen());
            if(window->property("customFloatingPosition").toBool()){
                LayerShellQt::Window::Anchors customAnchors=LayerShellQt::Window::AnchorTop;
                customAnchors.setFlag(LayerShellQt::Window::AnchorLeft);layer->setAnchors(customAnchors);
                const auto origin=window->screen()?window->screen()->geometry().topLeft():QPoint();
                const QMargins margins(window->property("placementX").toInt()-origin.x(),window->property("placementY").toInt()-origin.y(),0,0);
                if(layer->margins()!=margins)layer->setMargins(margins);
                return;
            }
            LayerShellQt::Window::Anchors anchors = LayerShellQt::Window::AnchorTop;
            const auto alignment = backend.preferencesStore()->values().value("floatingAlignment").toString();
            if (alignment == "left") anchors.setFlag(LayerShellQt::Window::AnchorLeft);
            if (alignment == "right") anchors.setFlag(LayerShellQt::Window::AnchorRight);
            layer->setAnchors(anchors);
            layer->setMargins(QMargins(12, window->property("topGap").toInt(), 12, 0));
        };
        updatePlacement();
        QObject::connect(backend.preferencesStore(), &Preferences::changed, layer, updatePlacement);
        QObject::connect(window, &QWindow::xChanged, layer, updatePlacement);
        QObject::connect(window, &QWindow::yChanged, layer, updatePlacement);
        QObject::connect(window, &QWindow::widthChanged, layer, updatePlacement);
        QObject::connect(window, &QWindow::heightChanged, layer, updatePlacement);
        QObject::connect(window, &QWindow::screenChanged, layer, updatePlacement);
        layer->setExclusiveZone(0);
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
        // Older LayerShellQt releases do not expose activateOnShow.
        if(layer->metaObject()->indexOfProperty("activateOnShow")>=0)
            layer->setProperty("activateOnShow",false);
        layer->setScope("dev-island");
    }
#endif
    auto *surface = window->findChild<QQuickItem *>("islandSurface");
    auto updateMask = [window,surface] {
        const auto rect = surface ? surface->mapRectToScene(surface->boundingRect()) : QRectF(0,0,window->width(),window->height());
        QPainterPath path;path.addRoundedRect(rect,22,22);
        const QRegion region(path.toFillPolygon().toPolygon());
        if(region!=window->mask())window->setMask(region);
    };
    auto *maskUpdate=new QTimer(window);maskUpdate->setSingleShot(true);maskUpdate->setInterval(0);
    QObject::connect(maskUpdate,&QTimer::timeout,window,updateMask);
    const auto scheduleMask=[maskUpdate]{if(!maskUpdate->isActive())maskUpdate->start();};
    QObject::connect(window, &QWindow::widthChanged, window, scheduleMask);
    QObject::connect(window, &QWindow::heightChanged, window, scheduleMask);
    if(surface) {
        QObject::connect(surface, &QQuickItem::widthChanged, window, scheduleMask);
        QObject::connect(surface, &QQuickItem::heightChanged, window, scheduleMask);
        QObject::connect(surface, &QQuickItem::xChanged, window, scheduleMask);
    }
    updateMask();
    QString appliedRevision;
    const auto applyMode=[window,&backend,preview,&appliedRevision] {
        const auto revision=backend.modeState()->revision();
        if(revision!=appliedRevision && backend.modeState()->mode()=="floating")window->setProperty("presentationDismissed",false);
        appliedRevision=revision;
        const bool show=preview || (backend.modeState()->mode()=="floating" && !window->property("presentationDismissed").toBool());
        if(show && !window->isVisible())window->show();else if(!show && window->isVisible())window->hide();
    };
    QObject::connect(backend.modeState(),&ModeState::changed,window,applyMode);
    const auto revealFloating = [window,&backend,preview](bool selectFloating) {
        if(!preview && (!backend.modeState()->reload()
            || (backend.modeState()->mode()!="floating" && (!selectFloating || !backend.modeState()->select("floating")))))return;
        window->setProperty("presentationDismissed", false);
        window->setProperty("expanded", true); window->setProperty("pinned", true);
        window->show(); window->raise(); window->requestActivate();
        QTimer::singleShot(0, window, [window,&backend] {
            if(window->isVisible())backend.sessionManager()->acknowledgeFloatingShown();
        });
    };
    const auto showFloating=[revealFloating]{revealFloating(true);};
    QObject::connect(backend.sessionManager(), &SessionControl::showRequested, window, showFloating);
    QObject::connect(backend.sessionManager(),&SessionControl::quitRequested,app.get(),&QCoreApplication::quit);
    QObject::connect(backend.sessionManager(),&SessionControl::pageRequested,window,[window,&backend,revealFloating](const QString &page){if(page=="home"){window->setProperty("requestedPage",page);revealFloating(false);return;}if(AssistantSections::validId(page))backend.assistantSections()->reload();if(((page=="spotify-web" || page=="telegram" || page=="notion") && backend.webAvailable()) || page=="telegram-native" || page=="notion-native" || backend.assistantSections()->contains(page))window->setProperty("requestedPage",page);});
    if(!preview && !parser.isSet("reuse") && !parser.isSet("startup") && !backend.modeState()->select("floating")){QTextStream(stderr)<<backend.modeState()->status()<<'\n';return 1;}
    backend.sessionManager()->listenForRequests(initialRequest);
    applyMode();
    if(startupOpenMain)revealFloating(false);
    else if (parser.isSet("show") || !nativeRequest.isEmpty() || !requestedWebPage.isEmpty()) showFloating();
    if (parser.isSet("smoke-test"))
        QTimer::singleShot(60, window, [window] { window->setProperty("expanded", true); });
    if (parser.isSet("smoke-test") || parser.isSet("screenshot")) {
        const auto screenshot = parser.value("screenshot");
        const bool smoke = parser.isSet("smoke-test");
        QTimer::singleShot(500, window, [window, screenshot, smoke] {
            if (!screenshot.isEmpty() && !window->grabWindow().save(screenshot)) {
                QTextStream(stderr) << "Cannot save the diagnostic screenshot.\n";
                QCoreApplication::exit(1);
                return;
            }
            if (smoke) {window->setProperty("quitting",true);QCoreApplication::quit();}
        });
    }
    return app->exec();
}
