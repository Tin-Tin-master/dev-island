#include "NativeAppSession.h"
#include "NativeBrowserResources.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QSettings>
#include <QUuid>
#include <QQuickWindow>
#include <QQuickItem>
#include <QSGRendererInterface>
#include <QScreen>
#include <QRegularExpression>
#include <QGuiApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QJsonDocument>
#include <QJsonObject>
#if ISLAND_NATIVE_TELEGRAM_ENABLED
#include <QWaylandCompositor>
#include <wayland-server-core.h>
#include <cstring>
#include <QWaylandOutput>
#include <QWaylandOutputMode>
#include <QWaylandXdgShell>
#include <QWaylandQuickShellSurfaceItem>
#endif
#include <algorithm>
#include <cmath>
#include <functional>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>

namespace {
NativeAppOptions defaults(NativeAppOptions::Application application,bool preview) {
    NativeAppOptions o;
    o.application=application;
    o.preview=preview;o.supported=bool(ISLAND_NATIVE_TELEGRAM_ENABLED);
    o.profileRoot=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/dev-island/"+(application==NativeAppOptions::Notion?"notion-native":"telegram-native");
    o.runtimeDirectory=qEnvironmentVariable("XDG_RUNTIME_DIR");
    return o;
}
}
NativeAppSession::NativeAppSession(QString config,bool preview,QObject *parent):NativeAppSession(std::move(config),NativeAppOptions::Telegram,preview,parent){}
NativeAppSession::NativeAppSession(QString config,NativeAppOptions::Application application,bool preview,QObject *parent):NativeAppSession(std::move(config),defaults(application,preview),parent){}
NativeAppSession::NativeAppSession(QString config,NativeAppOptions options,QObject *parent)
    :QObject(parent),m_config(QFileInfo(config).absoluteFilePath()),m_socket((options.application==NativeAppOptions::Installed?"wayland-di-app-":options.application==NativeAppOptions::Web?"di-web-":options.application==NativeAppOptions::Notion?"wayland-di-nt-":"di-tg-")+QUuid::createUuid().toString(QUuid::Id128).left(16)),m_options(std::move(options)) {
    m_status=browserHost()?applicationName()+" · installed "+m_options.browserKind+" in Island":isWebHost()?applicationName()+" · embedded web":"Installed "+applicationName()+" · experimental native host";
    if(isInstalled()){
        m_process.setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
        m_x11=x11Supported() && QFileInfo::exists(profilePath()+"/.use-x11");
    }
    m_startup.setSingleShot(true);m_startup.setInterval(isNotion() || isWebHost()?30000:15000);
    m_kill.setSingleShot(true);m_kill.setInterval(1200);
    m_accountKill.setSingleShot(true);m_accountKill.setInterval(5000);
    m_linkRetry.setSingleShot(true);m_linkRetry.setInterval(50);
    connect(&m_linkRetry,&QTimer::timeout,this,&NativeAppSession::sendNotionLink);
    connect(&m_startup,&QTimer::timeout,this,[this]{hostFailed(applicationName()+" did not create a Wayland surface. "+(isInstalled()?QStringLiteral("Check that it supports Wayland, or open it outside Island."):QStringLiteral("Stop and retry, or use Web.")));stop();});
    connect(&m_kill,&QTimer::timeout,this,[this]{if(running()){if(m_appGroup>0)::kill(-m_appGroup,SIGKILL);m_process.kill();}});
    connect(&m_accountKill,&QTimer::timeout,this,[this]{if(m_accountProcess.state()!=QProcess::NotRunning)m_accountProcess.kill();});
    connect(&m_process,&QProcess::started,this,[this]{if(isInstalled())m_appGroup=m_process.processId();sendAudioState();if(!m_attached){m_status="Waiting for "+applicationName()+"'s native surface…";m_startup.start();}emit changed();});
    connect(&m_process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError){if(!running()){m_links.release();if(m_accountRequested){QTimer::singleShot(0,this,&NativeAppSession::startAccountWindow);return;}}hostFailed("Cannot start installed "+applicationName()+": "+m_process.errorString());});
    connect(&m_process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus){
        cancelNotionLink();
        m_links.release();
        // dbus-run-session and any remaining helpers belong to this launch.
        if(m_appGroup>0){::kill(-m_appGroup,SIGKILL);m_appGroup=0;}
        const bool wasAttached=m_attached;
        m_webOutput.clear();m_startup.stop();m_kill.stop();m_attached=false;m_prepared=false;
        // The same profile lease spans the whole handoff. A second instance
        // must not open it between the private and normal browser processes.
        if(m_accountRequested){startAccountWindow();return;}
        m_lock.reset();
        if(!m_failed)m_status=browserHost()?(code!=0 && !wasAttached?"The installed browser could not open on Island's Wayland display. Check its Wayland support and Retry.":applicationName()+" browser view closed. Its private profile is kept."):isWebHost()? (code!=0 && !wasAttached?"The embedded web renderer could not open. Check the Web-enabled build and graphics support, then Retry.":"Web session ended. Use Retry to open a new session."):isNotion() && code!=0 && !wasAttached ? "Notion could not open. Check its Flatpak installation and Wayland support; see NATIVE_APPS_HY.md." : "Native "+applicationName()+" stopped. Its Island profile is kept.";
        if(isInstalled() && !wasAttached && !m_failed)
            m_status=applicationName()+" exited before creating a Wayland window. Check its Wayland support, or open it outside Island.";
        emit changed();
    });
    // Keep child output drained without retaining potentially personal logs.
    connect(&m_process,&QProcess::readyReadStandardOutput,this,[this]{if(isWebHost() && !browserHost())readWebOutput();
        else if(m_x11){
            while(m_process.canReadLine()){
                if(m_process.readLine().trimmed()=="DI_APP_MAPPED"){m_x11WindowMapped=true;if(m_x11SurfaceReady)surfaceReady();}
            }
        }else m_process.readAllStandardOutput();});
    connect(&m_process,&QProcess::readyReadStandardError,this,[this]{m_process.readAllStandardError();});
    connect(&m_links,&NotionLinkBridge::received,this,[this](const QUrl &url){openLink(url);});
    connect(&m_linkProcess,&QProcess::readyReadStandardOutput,this,[this]{m_linkProcess.readAllStandardOutput();});
    connect(&m_linkProcess,&QProcess::readyReadStandardError,this,[this]{m_linkProcess.readAllStandardError();});
    connect(&m_linkProcess,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus state){
        if(!m_linkForwarding)return;
        m_linkForwarding=false;
        const bool delivered=code==0 && state==QProcess::NormalExit && running();
        m_linkStatus=delivered?"Return link sent to the running Island Notion. Complete sign-in there.":"Notion could not accept its return link. Retry sign-in in the running app.";
        emit changed();if(delivered)emit linkActivated();
    });
    connect(&m_linkProcess,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){if(!m_linkForwarding || error!=QProcess::FailedToStart)return;m_linkForwarding=false;m_linkStatus="Cannot pass the return link to the running Notion instance.";emit changed();});
    connect(&m_accountProcess,&QProcess::started,this,[this]{
        m_accountRequested=false;m_status="Sign in in the browser window, then close it with its normal close button. Island returns automatically with the same profile.";emit changed();
    });
    connect(&m_accountProcess,&QProcess::readyReadStandardOutput,this,[this]{m_accountProcess.readAllStandardOutput();});
    connect(&m_accountProcess,&QProcess::readyReadStandardError,this,[this]{m_accountProcess.readAllStandardError();});
    connect(&m_accountProcess,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
        if(error!=QProcess::FailedToStart)return;
        m_accountRequested=m_accountReturning=m_resumeAfterAccount=false;m_prepared=false;m_lock.reset();
        m_status="Cannot open the account browser: "+m_accountProcess.errorString();emit changed();
    });
    connect(&m_accountProcess,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int,QProcess::ExitStatus){
        m_accountKill.stop();const bool resume=m_resumeAfterAccount;
        m_accountRequested=m_accountReturning=m_resumeAfterAccount=false;m_prepared=false;
        if(!resume)m_lock.reset();
        m_status=resume?"The account browser closed. Returning to Island with the same profile…":"The account browser closed. Its private profile is kept.";
        emit changed();if(resume)emit accountWindowFinished();
    });
}
void NativeAppSession::setAudioMuted(bool muted){if(browserHost()){if(muted){m_status="Use the page's volume and mute controls.";emit changed();}return;}if(m_audioMuted==muted)return;m_audioMuted=muted;sendAudioState();emit audioMutedChanged();}
void NativeAppSession::sendAudioState(){
    if(isWebHost() && !browserHost() && m_process.state()==QProcess::Running && m_process.bytesToWrite()<2*1024*1024)
        m_process.write("DI_WEB "+QJsonDocument(QJsonObject{{"action","audio-mute"},{"muted",m_audioMuted}}).toJson(QJsonDocument::Compact)+'\n');
}
void NativeAppSession::readWebOutput(){
    m_webOutput+=m_process.readAllStandardOutput();if(m_webOutput.size()>8*1024*1024){m_webOutput.clear();return;}
    for(;;){const auto end=m_webOutput.indexOf('\n');if(end<0)break;const auto line=m_webOutput.left(end);m_webOutput.remove(0,end+1);
        if(!m_viewActive || !line.startsWith("DI_WEB ") || !qobject_cast<QGuiApplication *>(QCoreApplication::instance()))continue;
        const auto data=QJsonDocument::fromJson(line.mid(7)).object();
        if(data["action"]=="open-external"){
            const auto value=data["url"].toString();const QUrl url(value);
            if(value.size()<=8192 && url.isValid() && url.scheme()=="https" && !url.host().isEmpty() && url.userInfo().isEmpty())QDesktopServices::openUrl(url);
        }else if(data["action"]=="paste-request"){
            const auto text=QGuiApplication::clipboard()->text();if(text.toUtf8().size()>1024*1024 || m_process.bytesToWrite()>2*1024*1024)continue;
            m_process.write("DI_WEB "+QJsonDocument(QJsonObject{{"action","paste"},{"text",text}}).toJson(QJsonDocument::Compact)+'\n');
        }else if(data["action"]=="copy" && data["text"].isString() && data["text"].toString().toUtf8().size()<=1024*1024)QGuiApplication::clipboard()->setText(data["text"].toString());
    }
}
bool NativeAppSession::validWebService(const QString &s){return QStringList{"chatgpt","openrouter","codex-web","claude-code-web","spotify-web","telegram-web","notion-web","youtube","youtube-music","soundcloud","bandcamp"}.contains(s);}
bool NativeAppSession::embeddedWebSupported(){return bool(ISLAND_NATIVE_WEB_ENABLED);}
bool NativeAppSession::validateWebDisplay(const QString &runtime,const QString &display,QString &error){
    if(!QDir::isAbsolutePath(runtime) || !QRegularExpression("^di-web-[0-9a-f]{16}$").match(display).hasMatch()){
        error="Embedded web requires its private Island Wayland display.";return false;
    }
    const auto socket=QDir(runtime).filePath(display).toLocal8Bit();struct stat st{};
    if(::lstat(socket.constData(),&st)!=0 || !S_ISSOCK(st.st_mode) || st.st_uid!=::getuid()){
        error="The private Island web display is not ready.";return false;
    }return true;
}
NativeAppOptions NativeAppSession::webOptions(QString service,bool preview,QString executable){
    auto o=defaults(NativeAppOptions::Web,preview);o.supported=embeddedWebSupported() && validWebService(service);o.webService=std::move(service);o.executable=std::move(executable);
    // Google sign-in must remain in the genuine browser that owns the page.
    // A Qt popup opened in the ordinary desktop browser cannot authenticate
    // this renderer's separate profile when it returns to Notion.
    if((o.webService=="youtube" || o.webService=="notion-web") && o.executable.isEmpty()){
        auto paths=qEnvironmentVariable("PATH").split(QDir::listSeparator(),Qt::SkipEmptyParts);
        // Plasma launched by a display manager may have a smaller PATH than
        // the user's terminal. These are normal Nix profile executable dirs.
        paths<<QDir::home().filePath(".nix-profile/bin")<<"/run/current-system/sw/bin"<<"/nix/var/nix/profiles/default/bin";
        const auto user=qEnvironmentVariable("USER");if(!user.isEmpty() && !user.contains('/'))paths<<"/etc/profiles/per-user/"+user+"/bin";
        paths.removeDuplicates();
        const auto browser=youtubeBrowser(paths);
        o.browserExecutable=browser.value("program").toString();o.browserKind=browser.value("kind").toString();
#ifdef ISLAND_BROWSER_EXECUTABLE
        // The Nix Web package supplies a real Firefox independently of the
        // display manager's PATH. Nothing is started until the page is opened.
        if(o.browserExecutable.isEmpty()){
            const QFileInfo configured(QStringLiteral(ISLAND_BROWSER_EXECUTABLE));
            if(configured.isFile() && configured.isExecutable()){o.browserExecutable=configured.absoluteFilePath();o.browserKind="firefox";}
        }
#endif
    }
    o.profileRoot=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/dev-island/embedded-web";return o;
}
QVariantMap NativeAppSession::youtubeBrowser(const QStringList &searchPaths){
    if(searchPaths.isEmpty())return {};
    for(const auto *name:{"firefox","firefox-esr","chromium","chromium-browser","google-chrome-stable","google-chrome"}){
        const auto path=QStandardPaths::findExecutable(QString::fromLatin1(name),searchPaths);
        if(!path.isEmpty())return {{"program",path},{"kind",QString::fromLatin1(name).startsWith("firefox")?"firefox":"chromium"}};
    }
    return {};
}
NativeAppOptions NativeAppSession::installedOptions(QString id,QString name,bool preview){
    auto options=defaults(NativeAppOptions::Installed,preview);
    options.desktopId=std::move(id);
    options.desktopName=std::move(name);
    options.profileRoot=QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/dev-island/installed-apps";
    return options;
}
QString NativeAppSession::applicationName()const{
    if(isInstalled())return m_options.desktopName;
    if(!isWebHost())return isNotion()?"Notion":"Telegram";
    const auto s=service();return s=="youtube"?"YouTube":s=="youtube-music"?"YouTube Music":s=="soundcloud"?"SoundCloud":s=="bandcamp"?"Bandcamp":s=="codex-web"?"Codex":s=="claude-code-web"?"Claude Code":s=="chatgpt"?"ChatGPT":s=="openrouter"?"OpenRouter":s=="spotify-web"?"Spotify":s=="telegram-web"?"Telegram Web":"Notion Web";
}
void NativeAppSession::setDesktopName(const QString &name){
    if(!isInstalled() || m_options.desktopName == name)return;
    m_options.desktopName = name;
    emit applicationNameChanged();
}
NativeAppSession::~NativeAppSession(){
    // QProcess can emit finished, readyRead and error signals from its own
    // destructor, even after a bounded kill/wait. At this point those signals
    // must no longer update a page, restart a browser, or use session members.
    for(auto *process:{&m_process,&m_accountProcess,&m_linkProcess,&m_stopper})
        disconnect(process,nullptr,this,nullptr);
    for(auto *probe:findChildren<QProcess *>(Qt::FindDirectChildrenOnly))
        disconnect(probe,nullptr,this,nullptr);
    disconnect(&m_links,nullptr,this,nullptr);
    m_hostCompositor.clear();
    m_accountRequested=m_accountReturning=m_resumeAfterAccount=false;
    m_startup.stop();
    m_kill.stop();
    m_accountKill.stop();
    cancelAudioProbe();
    cancelNotionLink();
    m_links.release();
    if(m_accountProcess.state()!=QProcess::NotRunning){
        m_accountProcess.terminate();
        if(!m_accountProcess.waitForFinished(1500)){m_accountProcess.kill();m_accountProcess.waitForFinished(200);}
    }
    if(m_linkProcess.state()!=QProcess::NotRunning)m_linkProcess.waitForFinished(200);
    if(m_process.state()!=QProcess::NotRunning){
        // The started handler may still be pending for a just-launched group.
        if(isInstalled() && !m_appGroup)m_appGroup=m_process.processId();
        terminateOwned();
        if(!m_process.waitForFinished(800)){m_process.kill();m_process.waitForFinished(200);}
    }
    // The normal finished handler also cleans up helpers of installed apps.
    if(m_appGroup>0)::kill(-m_appGroup,SIGKILL);
    if(m_stopper.state()!=QProcess::NotRunning && !m_stopper.waitForFinished(200)){
        m_stopper.kill();m_stopper.waitForFinished(200);
    }
}
QString NativeAppSession::profilePath() const {
    const auto key=QCryptographicHash::hash((m_config+':'+m_options.role+(isInstalled()?":desktop:"+service():isWebHost()?":web:"+service():isNotion()?":notion":"")).toUtf8(),QCryptographicHash::Sha256).toHex().left(16);
    return QDir(m_options.profileRoot).filePath(QString::fromLatin1(key));
}
QString NativeAppSession::executable() const {
    if(isInstalled())return QStandardPaths::findExecutable("dbus-run-session");
    if(browserHost())return m_options.browserExecutable;
    if(!m_options.executable.isEmpty())return m_options.executable;
    if(isWebHost())return m_islandExecutable;
    if(isNotion())return QStandardPaths::findExecutable("flatpak");
    for(const auto *name:{"telegram-desktop","Telegram"}){const auto path=QStandardPaths::findExecutable(name);if(!path.isEmpty())return path;}
    return {};
}
void NativeAppSession::setRole(QString role){if(!running() && !m_prepared && !accountWindowOpen() && !m_lock && (role=="panel" || role=="floating")){m_options.role=std::move(role);emit changed();}}
bool NativeAppSession::configureResources(const QString &graphicsMode,const QString &memoryMode){
    if(!QStringList{"system","power-saving"}.contains(graphicsMode) || !QStringList{"balanced","low-memory"}.contains(memoryMode))return false;
    m_graphicsMode=graphicsMode;m_memoryMode=memoryMode;return true;
}
void NativeAppSession::setAppearance(const QString &theme,bool dark){
    if(!QStringList{"dark","light","system"}.contains(theme))return;
    m_theme=theme;
    m_dark=theme=="dark" || (theme=="system" && dark);
}

void NativeAppSession::prepareAppearance(){
    if(isWebHost() || m_theme.isEmpty())return;
    // Put desktop defaults below the application's own config in XDG's
    // search order. The directory also stays inside its Flatpak file grant.
    m_appearance=std::make_unique<QTemporaryDir>(profilePath()+"/.island-appearance-XXXXXX");
    if(!m_appearance->isValid()){m_appearance.reset();return;}
    const auto appearance=m_appearance->path();
    const auto configType=QStandardPaths::GenericConfigLocation;
    const auto dataType=QStandardPaths::GenericDataLocation;
    QString scheme=m_dark?"BreezeDark":"BreezeLight";
    if(m_theme=="system"){
        const auto path=QStandardPaths::locate(configType,"kdeglobals");
        if(!path.isEmpty()){
            const auto selected=QSettings(path,QSettings::IniFormat).value("ColorScheme").toString();
            if(!selected.isEmpty() && QFileInfo(selected).fileName()==selected)
                scheme=selected;
        }
    }
    const auto colors=QStandardPaths::locate(dataType,"color-schemes/"+scheme+".colors");
    if(!colors.isEmpty())QFile::copy(colors,appearance+"/kdeglobals");
    for(const auto *version:{"gtk-3.0","gtk-4.0"}){
        const auto directory=QDir(appearance).filePath(version);
        if(!QDir().mkpath(directory))continue;
        QSettings defaults(directory+"/settings.ini",QSettings::IniFormat);
        defaults.setValue("Settings/gtk-application-prefer-dark-theme",m_dark);
        // GTK header bars can contain application actions. Only omit their
        // window-management buttons, which have no separate desktop window.
        defaults.setValue("Settings/gtk-decoration-layout",":");
        if(m_theme!="system")continue;
        const auto path=QStandardPaths::locate(configType,QString::fromLatin1(version)+"/settings.ini");
        if(path.isEmpty())continue;
        QSettings desktop(path,QSettings::IniFormat);
        for(const auto *setting:{"gtk-theme-name","gtk-icon-theme-name","gtk-font-name"}){
            const auto key="Settings/"+QString::fromLatin1(setting);
            if(desktop.contains(key))defaults.setValue(key,desktop.value(key));
        }
    }
}
QProcessEnvironment NativeAppSession::applyGraphicsPreference(QProcessEnvironment env,const QString &graphicsMode){
    if(graphicsMode!="power-saving")return env;
    // DRI_PRIME=0 selects Mesa's default device. It is a best-effort request
    // for the desktop/default GPU, not a guarantee that this GPU is integrated.
    // Remove discrete NVIDIA offload overrides only for our new child process.
    env.insert("DRI_PRIME","0");
    for(const auto *key:{"__NV_PRIME_RENDER_OFFLOAD","__NV_PRIME_RENDER_OFFLOAD_PROVIDER","__VK_LAYER_NV_optimus"})env.remove(key);
    if(env.value("__GLX_VENDOR_LIBRARY_NAME").compare("nvidia",Qt::CaseInsensitive)==0)env.remove("__GLX_VENDOR_LIBRARY_NAME");
    return env;
}
void NativeAppSession::hostFailed(QString message){m_failed=true;m_status=std::move(message);if(!running() && !accountWindowOpen()){m_prepared=false;m_lock.reset();}emit changed();}
bool NativeAppSession::checkRenderer(QObject *object) {
    auto *window=qobject_cast<QQuickWindow *>(object);
    const auto api=window?window->rendererInterface()->graphicsApi():QQuickWindow::graphicsApi();
    if(m_options.checkGraphicsApi && api!=QSGRendererInterface::OpenGL){hostFailed("Embedding needs Qt Quick's OpenGL renderer. Restart Plasma with its default graphics renderer.");return false;}
    return true;
}
bool NativeAppSession::prepare(QObject *object) {
    if(accountWindowOpen()){m_status="Close the account browser normally to return to Island first.";emit changed();return false;}
    if(running())return true;
    if(!supported() || (isWebHost() && !validWebService(service()))){hostFailed(isWebHost()?"Embedded web is unavailable in this build. Use the default Web-enabled Nix build.":"Native "+applicationName()+" is unavailable in this build. Use the full Nix build.");return false;}
    if (!checkRenderer(object)) return false;
    if(isInstalled() && !m_options.desktopError.isEmpty()){hostFailed(m_options.desktopError);return false;}
    if(isInstalled() && !QFileInfo(m_options.desktopDirectory).isDir()){hostFailed("The desktop entry's working directory is unavailable.");return false;}
    const QFileInfo binary(executable());
    if(isInstalled() && !binary.isExecutable()){hostFailed("Install dbus-run-session to open this application inside Island.");return false;}
    if(!binary.isFile() || !binary.isExecutable()){hostFailed(isWebHost()?"The embedded web host executable is unavailable. Install this complete release.":isNotion()?"Flatpak was not found. Enable services.flatpak.enable and install Notion; see NATIVE_APPS_HY.md.":"Telegram Desktop was not found. Install the native telegram-desktop package and retry.");return false;}
    const auto path=profilePath();
    if(QFileInfo(path).isSymLink() || QFileInfo(m_options.profileRoot).isSymLink() || !QDir().mkpath(path)){
        hostFailed("Cannot create a private Island "+applicationName()+" profile.");return false;
    }
    const auto privateMode=QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner;
    if(!QFile::setPermissions(m_options.profileRoot,privateMode) || !QFile::setPermissions(path,privateMode)){
        hostFailed("Cannot make the Island "+applicationName()+" profile private.");return false;
    }
    if(!m_lock){m_lock=std::make_unique<QLockFile>(path+"/.island.lock");if(!m_lock->tryLock(0)){hostFailed("This Island "+applicationName()+" profile is already in use.");return false;}}
    prepareAppearance();
    QString resourceNote;
    if(browserHost()){
        const auto browserProfile=QDir(path).filePath("browser-"+m_options.browserKind);
        if(QFileInfo(browserProfile).isSymLink() || !QDir().mkpath(browserProfile) || !QFile::setPermissions(browserProfile,privateMode)){
            hostFailed("Cannot create a private Island browser profile.");return false;
        }
        if(m_options.browserKind=="firefox")resourceNote=configureOwnedFirefoxResources(browserProfile,m_memoryMode).note;
    }
    m_failed=false;m_prepared=true;m_status="Preparing the embedded Wayland display…";
    if(!resourceNote.isEmpty())m_status+=' '+resourceNote;
    emit changed();return true;
}
bool NativeAppSession::x11Supported() const {
#ifdef ISLAND_X11_APP_HOST
    return supported() && isInstalled() && QFileInfo(QStringLiteral(ISLAND_X11_APP_HOST)).isExecutable();
#else
    return false;
#endif
}
bool NativeAppSession::useX11(bool enabled){
    if(!isInstalled() || running() || (enabled && !x11Supported()))return false;
    if(m_x11!=enabled){m_x11=enabled;emit changed();}
    return true;
}
QStringList NativeAppSession::arguments() const {
    if(isInstalled()){
        QStringList args{"--"};
#ifdef ISLAND_X11_APP_HOST
        if(m_x11)args.append(QStringLiteral(ISLAND_X11_APP_HOST));
#endif
        args.append(m_options.executable);
        auto clientArguments=m_options.desktopArguments;
        if(QFileInfo(m_options.executable).fileName()=="flatpak" && clientArguments.value(0)=="run"){
            QStringList overrides{m_x11?"--socket=x11":"--socket=wayland",m_x11?"--nosocket=wayland":"--nosocket=x11",
                "--nosocket=fallback-x11","--filesystem="+profilePath(),"--env=XDG_CONFIG_HOME="+profilePath()+"/config",
                "--env=XDG_DATA_HOME="+profilePath()+"/data","--env=XDG_CACHE_HOME="+profilePath()+"/cache",
                "--env=XDG_STATE_HOME="+profilePath()+"/state","--die-with-parent"};
            if(m_appearance)overrides.append("--env=XDG_CONFIG_DIRS="+m_appearance->path()+":/app/etc/xdg:/etc/xdg");
            clientArguments.removeFirst();
            clientArguments=QStringList{"run"}+overrides+clientArguments;
        }
        args.append(clientArguments);
        return args;
    }
    if(browserHost()){
        const auto profile=QDir(profilePath()).filePath("browser-"+m_options.browserKind);
        const auto url=service()=="notion-web"?QString("https://www.notion.so/login"):QString("https://www.youtube.com/");
        if(m_options.browserKind=="firefox")return {"--no-remote","--new-instance","--profile",profile,"--kiosk",url};
        return {"--ozone-platform=wayland","--user-data-dir="+profile,"--app="+url,"--no-first-run","--no-default-browser-check"};
    }
    if(isWebHost())return {"--embedded-web-client",service()};
    if(!isNotion())return {"-workdir",profilePath(),"-noupdate"};
    // Flatpak binds only our private socket. A wayland-* basename preserves it
    // inside the sandbox; x11 fallback must not escape into another window.
    QStringList args{"run","--branch=stable","--command=electron-wrapper","--file-forwarding","--die-with-parent","--instance-id-fd=200","--socket=wayland","--nosocket=x11","--nosocket=fallback-x11",
        "--filesystem="+profilePath(),"--env=XDG_CONFIG_HOME="+profilePath()+"/config",
        "--env=XDG_CACHE_HOME="+profilePath()+"/cache","--env=XDG_DATA_HOME="+profilePath()+"/data","--env=ELECTRON_OZONE_PLATFORM_HINT=wayland"};
    if(m_appearance)args.append("--env=XDG_CONFIG_DIRS="+m_appearance->path()+":/app/etc/xdg:/etc/xdg");
    args.append({"com.notion.app.desktop.notion","--ozone-platform=wayland","--user-data-dir="+profilePath()+"/user-data"});
    return args;
}
QProcessEnvironment NativeAppSession::environment() const {
    auto env=applyGraphicsPreference(QProcessEnvironment::systemEnvironment(),m_graphicsMode);
    env.insert("DEV_ISLAND_WEB_MEMORY_MODE",m_memoryMode);
    env.insert("DEV_ISLAND_OWNER_PID",QString::number(QCoreApplication::applicationPid()));env.insert("DEV_ISLAND_SERVICE",service());
    // Installed external clients discover their own Qt. Our own web helper
    // retains its wrapper's WebEngine resource paths and Qt installation.
    for(const auto *key:{"DISPLAY","WAYLAND_SOCKET"})env.remove(key);
    if(!isWebHost() || browserHost())for(const auto *key:{"QT_PLUGIN_PATH","QT_QPA_PLATFORM_PLUGIN_PATH","QML_IMPORT_PATH","QML2_IMPORT_PATH","LD_LIBRARY_PATH","QTWEBENGINEPROCESS_PATH","QTWEBENGINE_RESOURCES_PATH","QTWEBENGINE_LOCALES_PATH"})env.remove(key);
    env.insert("XDG_RUNTIME_DIR",m_options.runtimeDirectory);env.insert("WAYLAND_DISPLAY",m_socket);
    env.insert("QT_QPA_PLATFORM","wayland");env.insert("QT_WAYLAND_SHELL_INTEGRATION","xdg-shell");
    env.insert("QT_WAYLAND_DISABLE_WINDOWDECORATION","1");
    if(m_appearance){
        const auto dirs=env.value("XDG_CONFIG_DIRS");
        env.insert("XDG_CONFIG_DIRS",m_appearance->path()+":"+(dirs.isEmpty()?"/etc/xdg":dirs));
    }
    if(isInstalled()){
        // Keep single-instance sockets, settings and cache separate from the ordinary desktop instance.
        if(QFileInfo(m_options.executable).fileName()=="flatpak" && !env.contains("FLATPAK_USER_DIR"))
            env.insert("FLATPAK_USER_DIR",QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/flatpak");
        env.insert("HOME",profilePath());env.insert("XDG_STATE_HOME",profilePath()+"/state");
        env.insert("GDK_BACKEND","wayland");env.insert("SDL_VIDEODRIVER","wayland");
        env.insert("ELECTRON_OZONE_PLATFORM_HINT","wayland");env.insert("MOZ_ENABLE_WAYLAND","1");env.insert("MOZ_DBUS_REMOTE","0");
        env.remove("DESKTOP_STARTUP_ID");env.remove("XDG_ACTIVATION_TOKEN");
    }
    if(isInstalled() || isWebHost()){
        env.insert("XDG_CONFIG_HOME",profilePath()+"/config");env.insert("XDG_CACHE_HOME",profilePath()+"/cache");env.insert("XDG_DATA_HOME",profilePath()+"/data");
    }
    if(browserHost()){
        env.insert("MOZ_ENABLE_WAYLAND","1");env.insert("MOZ_DBUS_REMOTE","0");env.insert("GDK_BACKEND","wayland");
    }
    return env;
}
QStringList NativeAppSession::accountArguments() const {
    if(!browserHost())return {};
    const auto profile=QDir(profilePath()).filePath("browser-"+m_options.browserKind);
    const auto url=service()=="notion-web"?QString("https://www.notion.so/login"):QString("https://www.youtube.com/");
    // A regular browser window exposes its own address bar for account entry.
    // Never dispatch this request to the user's unrelated browser profile.
    if(m_options.browserKind=="firefox")return {"--no-remote","--new-instance","--profile",profile,"--new-window",url};
    return {"--user-data-dir="+profile,"--new-window",url,"--no-first-run","--no-default-browser-check"};
}
QProcessEnvironment NativeAppSession::accountEnvironment() const {
    auto env=applyGraphicsPreference(QProcessEnvironment::systemEnvironment(),m_graphicsMode);
    for(const auto *key:{"WAYLAND_SOCKET","QT_PLUGIN_PATH","QT_QPA_PLATFORM_PLUGIN_PATH","QML_IMPORT_PATH","QML2_IMPORT_PATH","LD_LIBRARY_PATH","QTWEBENGINEPROCESS_PATH","QTWEBENGINE_RESOURCES_PATH","QTWEBENGINE_LOCALES_PATH"})env.remove(key);
    // Keep the original desktop displays and MIME/portal data directories.
    // The explicit --profile/--user-data-dir isolates account data; replacing
    // XDG_CONFIG_HOME/DATA_HOME would hide the user's Notion URI relay.
    env.insert("XDG_CACHE_HOME",profilePath()+"/cache");
    env.insert("MOZ_ENABLE_WAYLAND","1");env.insert("MOZ_DBUS_REMOTE","0");
    env.insert("DEV_ISLAND_OWNER_PID",QString::number(QCoreApplication::applicationPid()));env.insert("DEV_ISLAND_SERVICE",service());
    return env;
}
QVariantMap NativeAppSession::accountWindowPlan() const {
    const auto env=accountEnvironment();
    return {{"program",browserHost()?m_options.browserExecutable:QString()},{"arguments",accountArguments()},
        {"display",env.value("WAYLAND_DISPLAY")},{"outerDisplay",env.value("DISPLAY")},{"profile",profilePath()},
        {"configHome",env.value("XDG_CONFIG_HOME")},{"dataHome",env.value("XDG_DATA_HOME")},{"cacheHome",env.value("XDG_CACHE_HOME")},
        {"qtPluginPath",env.value("QT_PLUGIN_PATH")},{"ownerPid",env.value("DEV_ISLAND_OWNER_PID")},{"service",env.value("DEV_ISLAND_SERVICE")}};
}
bool NativeAppSession::openAccountWindow(){
    if(!accountWindowSupported()){m_status="Install Firefox or Chromium, then restart Island to sign in in a real browser window.";emit changed();return false;}
    if(accountWindowOpen())return true;
    if(!running() && !m_prepared && !prepare())return false;
    m_accountRequested=true;m_accountReturning=false;m_resumeAfterAccount=true;m_failed=false;
    m_startup.stop();m_status="Closing the Island browser before opening its account window…";emit changed();
    if(running()){terminateOwned();m_kill.start(5000);}else startAccountWindow();
    return true;
}
void NativeAppSession::startAccountWindow(){
    if(!m_accountRequested || m_accountProcess.state()!=QProcess::NotRunning)return;
    if(running())return;
    if(!m_lock || !m_lock->isLocked()){
        m_accountRequested=m_resumeAfterAccount=false;m_status="The private account profile is not locked. Retry opening the view.";emit changed();return;
    }
    m_accountProcess.setProgram(m_options.browserExecutable);m_accountProcess.setArguments(accountArguments());
    m_accountProcess.setProcessEnvironment(accountEnvironment());m_accountProcess.setWorkingDirectory(profilePath());m_accountProcess.start();emit changed();
}
bool NativeAppSession::returnToIsland(){
    if(m_accountProcess.state()!=QProcess::Running || m_accountReturning)return false;
    // SIGTERM can skip Firefox's final localStorage/cookie flush. Only the
    // browser's normal window close completes this sign-in handoff. Explicit
    // Stop/application shutdown still retain their bounded forced cleanup.
    m_accountReturning=true;m_resumeAfterAccount=true;
    m_status="Close the account browser with its normal close button. Island will return automatically after the profile is saved.";
    emit changed();return true;
}
QVariantMap NativeAppSession::launchPlan() const {
    const auto env=environment();
    return {{"program",executable()},{"arguments",arguments()},
        {"display",env.value("WAYLAND_DISPLAY")},{"platform",env.value("QT_QPA_PLATFORM")},{"profile",profilePath()},
        {"browser",browserHost()?m_options.browserKind:QString()},{"audioMuteSupported",audioMuteSupported()},
        {"waylandBrowser",env.value("MOZ_ENABLE_WAYLAND")},{"gtkBackend",env.value("GDK_BACKEND")},
        {"graphicsMode",m_graphicsMode},{"memoryMode",env.value("DEV_ISLAND_WEB_MEMORY_MODE")},
        {"driPrime",env.value("DRI_PRIME")},{"nvidiaOffload",env.value("__NV_PRIME_RENDER_OFFLOAD")},
        {"outerDisplay",env.value("DISPLAY")},{"qtPluginPath",env.value("QT_PLUGIN_PATH")}};
}
void NativeAppSession::cancelAudioProbe(){
    if(!m_audioProbe)return;
    auto *probe=m_audioProbe.data();
    m_audioProbe.clear();
    probe->kill();
}

bool NativeAppSession::probeTelegramAudio(){
    // Telegram enumerates OpenAL devices before creating its first window.
    // A live socket alone cannot tell us whether PipeWire answers clients.
    if(m_options.application!=NativeAppOptions::Telegram || qEnvironmentVariableIsSet("ALSOFT_DRIVERS"))return false;
    const auto runtime=qEnvironmentVariable("PIPEWIRE_RUNTIME_DIR",m_options.runtimeDirectory);
    if(!QFileInfo::exists(QDir(runtime).filePath(qEnvironmentVariable("PIPEWIRE_REMOTE","pipewire-0"))))return false;
    const auto program=QStandardPaths::findExecutable("pw-cli");
    if(program.isEmpty())return false;

    auto *probe=new QProcess(this);
    m_audioProbe=probe;
    probe->setStandardOutputFile(QProcess::nullDevice());
    probe->setStandardErrorFile(QProcess::nullDevice());
    auto env=m_process.processEnvironment();
    const auto finish=[this,probe](bool useAlsa){
        if(m_audioProbe!=probe)return;
        m_audioProbe.clear();
        if(useAlsa){
            auto fallback=m_process.processEnvironment();
            fallback.insert("ALSOFT_DRIVERS","alsa");
            m_process.setProcessEnvironment(fallback);
        }
        m_process.start();
        emit changed();
    };
    connect(probe,&QProcess::finished,this,[probe,finish](int code,QProcess::ExitStatus state) mutable {
        finish(state!=QProcess::NormalExit || code!=0);
        probe->deleteLater();
    });
    connect(probe,&QProcess::errorOccurred,this,[probe,finish](QProcess::ProcessError error) mutable {
        if(error==QProcess::FailedToStart){finish(false);probe->deleteLater();}
    });
    QTimer::singleShot(750,probe,[this,probe,finish]() mutable {
        if(m_audioProbe!=probe)return;
        probe->kill();
        finish(true);
    });
    probe->setProcessEnvironment(env);
    m_status="Checking Telegram audio…";
    probe->start(program,{"info","0"});
    emit changed();
    return true;
}

bool NativeAppSession::start() {
    if(accountWindowOpen()){m_status="Close the account browser normally to return to Island first.";emit changed();return false;}
    if(running())return true;
    if(!m_prepared || !supported()){hostFailed("Prepare the native host before starting "+applicationName()+".");return false;}
    const auto socket=QDir(m_options.runtimeDirectory).filePath(m_socket).toLocal8Bit();struct stat info{};
    if(::lstat(socket.constData(),&info)!=0 || !S_ISSOCK(info.st_mode) || info.st_uid!=::getuid()){
        hostFailed("The private Wayland socket is not ready. "+applicationName()+" was not launched.");return false;
    }
    m_x11WindowMapped=false;m_x11SurfaceReady=false;
    if(isNotion()) {
        m_instance=std::make_unique<QTemporaryFile>(profilePath()+"/.instance-XXXXXX");
        if(!m_instance->open()){hostFailed("Cannot track this Notion instance. Nothing was launched.");return false;}
        const int descriptor=m_instance->handle();
        m_process.setChildProcessModifier([descriptor]{if(::dup2(descriptor,200)<0 || ::fcntl(200,F_SETFD,0)<0)_exit(127);});
    }
    m_process.setProgram(executable());m_process.setArguments(arguments());
    m_process.setProcessEnvironment(environment());m_process.setWorkingDirectory(isInstalled()?m_options.desktopDirectory:profilePath());
    if(probeTelegramAudio())return true;
    m_process.start();
    if(isNotion() && !m_islandExecutable.isEmpty())activateLinks();
    return true;
}
bool NativeAppSession::activateLinks(){
    if(!isNotion() || !supported() || !running() || m_islandExecutable.isEmpty())return false;
    QString error;const bool ok=m_links.activate(m_islandExecutable,error);
    m_linkStatus=ok && error.isEmpty()?"Browser return links route to this Island profile.":error;emit changed();return ok;
}
bool NativeAppSession::openLink(const QUrl &url){
    if(!isNotion() || !running() || !NotionLinkBridge::validLink(url) || !m_pendingLink.isEmpty() || m_linkProcess.state()!=QProcess::NotRunning)return false;
    m_pendingLink=url;m_linkWait.start();
    m_linkStatus="Returning to the running Island Notion…";emit changed();
    sendNotionLink();return true;
}
QString NativeAppSession::notionInstance()const{
    if(!m_instance || !m_instance->seek(0))return {};
    const auto id=m_instance->read(64).trimmed();
    if(id.isEmpty() || id.size()>=32)return {};
    for(const auto ch:id)if(ch<'0' || ch>'9')return {};
    bool ok=false;const auto number=id.toULongLong(&ok);if(!ok || number==0)return {};
    return QString::fromLatin1(id);
}
void NativeAppSession::cancelNotionLink(){
    if(!m_pendingLink.isEmpty() || m_linkForwarding)m_linkStatus="The pending Notion return link was canceled with its owned session.";
    m_linkRetry.stop();m_pendingLink.clear();m_linkWait.invalidate();m_linkForwarding=false;
    if(m_linkProcess.state()!=QProcess::NotRunning)m_linkProcess.kill();
}
void NativeAppSession::sendNotionLink(){
    if(m_pendingLink.isEmpty())return;
    if(!running()){cancelNotionLink();return;}
    const auto instance=notionInstance();
    if(instance.isEmpty()){
        if(!m_linkWait.hasExpired(2000)){m_linkRetry.start();return;}
        cancelNotionLink();m_linkStatus="The running Notion instance is not ready for its return link. Retry sign-in there.";emit changed();return;
    }
    // A second `flatpak run` creates another sandbox and /tmp namespace.
    // Electron's single-instance socket may then be unreachable despite the
    // same profile, resulting in a new login window/profile takeover. Enter
    // only the exact sandbox captured from our original instance-id fd.
    const QStringList args{"enter",instance,"/app/bin/electron-wrapper","--ozone-platform=wayland","--user-data-dir="+profilePath()+"/user-data",m_pendingLink.toString(QUrl::FullyEncoded)};
    m_pendingLink.clear();m_linkRetry.stop();m_linkForwarding=true;
    const auto serial=++m_linkSerial;
    m_linkProcess.setProcessEnvironment(environment());m_linkProcess.setWorkingDirectory(profilePath());m_linkProcess.start(executable(),args);
    QTimer::singleShot(10000,this,[this,serial]{if(serial==m_linkSerial && m_linkProcess.state()!=QProcess::NotRunning)m_linkProcess.kill();});
}
void NativeAppSession::surfaceReady(){
    if(m_x11){m_x11SurfaceReady=true;if(!m_x11WindowMapped)return;}
    if(!running() || m_attached)return;
    if(isInstalled()){
        QFile preference(profilePath()+"/.use-x11");
        if(m_x11){if(!preference.exists())preference.open(QIODevice::WriteOnly|QIODevice::NewOnly);}
        else if(preference.exists())preference.remove();
    }
    m_startup.stop();m_attached=true;m_status="Installed "+applicationName()+" is embedded · click its view to type";emit changed();
}
void NativeAppSession::terminateOwned(){
    if(m_x11 && m_process.write("close\n")>=0)return;
#if ISLAND_NATIVE_TELEGRAM_ENABLED
    auto *server=qobject_cast<QWaylandCompositor *>(m_hostCompositor.data());
    if((browserHost() || isInstalled()) && server && server->isCreated()){
        bool requested=false;
        wl_client *client;
        wl_client_for_each(client,wl_display_get_client_list(server->display())){
            wl_client_for_each_resource(client,[](wl_resource *resource,void *result){
                if(std::strcmp(wl_resource_get_class(resource),"xdg_toplevel")==0){
                    if(auto *toplevel=QWaylandXdgToplevel::fromResource(resource)){
                        toplevel->sendClose();
                        *static_cast<bool *>(result)=true;
                    }
                }
                return WL_ITERATOR_CONTINUE;
            },&requested);
        }
        if(requested)return;
    }
#endif
    // Let our Qt web helper destroy its persistent WebEngineProfile cleanly
    // so session cookies reach disk. stop() retains the bounded kill fallback.
    if(isWebHost() && !browserHost()){
        if(m_process.write("DI_WEB {\"action\":\"close\"}\n")>=0)return;
    }
    // Never use `flatpak kill APP_ID`: it would also stop the user's normal app.
    if(isNotion()) {
        const auto id=notionInstance();
        if(!id.isEmpty() && m_stopper.state()==QProcess::NotRunning){m_stopper.setProcessEnvironment(environment());m_stopper.setProgram(executable());m_stopper.setArguments({"kill",id});m_stopper.start();return;}
    }
    if(isInstalled() && m_appGroup>0){::kill(-m_appGroup,SIGTERM);return;}
    m_process.terminate();
}
void NativeAppSession::stop(){
    cancelAudioProbe();
    cancelNotionLink();
    m_accountRequested=false;m_resumeAfterAccount=false;
    if(m_accountProcess.state()!=QProcess::NotRunning){m_accountReturning=true;m_accountProcess.terminate();m_accountKill.start();}
    m_links.release();if(m_linkProcess.state()!=QProcess::NotRunning)m_linkProcess.kill();m_startup.stop();
    if(running()){terminateOwned();m_kill.start(browserHost()?5000:1200);}else{m_prepared=false;if(!accountWindowOpen())m_lock.reset();emit changed();}
}
void NativeAppSession::configureToplevel(QObject *object,int width,int height){
#if ISLAND_NATIVE_TELEGRAM_ENABLED
    auto *t=qobject_cast<QWaylandXdgToplevel *>(object);if(!t || width<1 || height<1)return;
    // Fullscreen is inside the virtual output only. Modal dialogs keep their
    // own size, while desktop frame/minimize/maximize controls are unnecessary.
    if(!t->parentToplevel())t->sendConfigure(QSize(width,height),QList<QWaylandXdgToplevel::State>{QWaylandXdgToplevel::FullscreenState,QWaylandXdgToplevel::ActivatedState});
#else
    Q_UNUSED(object);Q_UNUSED(width);Q_UNUSED(height);
#endif
}
void NativeAppSession::configureOutput(QObject *object,int width,int height) {
#if ISLAND_NATIVE_TELEGRAM_ENABLED
    auto *output=qobject_cast<QWaylandOutput *>(object);if(!output || width<1 || height<1)return;
    // The virtual screen follows the embedded viewport, never the collapsed
    // 44-pixel Plasma window. Hidden clients retain their last useful size.
    const auto rate=output->window() && output->window()->screen()?qRound(output->window()->screen()->refreshRate()*1000):60000;
    const QWaylandOutputMode mode(QSize(width,height),rate);
    if(output->currentMode()==mode)return;
    output->addMode(mode,true);output->setCurrentMode(mode);
#else
    Q_UNUSED(object);Q_UNUSED(width);Q_UNUSED(height);
#endif
}

QRect NativeAppSession::constrainedPopupGeometry(const NativePopupPositioner &p,const QRect &available)
{
    if(!p.size.isValid() || p.size.isEmpty() || !available.isValid())return {};
    const auto coordinate=[](int start,int length,int extent,bool anchorBefore,bool anchorAfter,bool gravityBefore,bool gravityAfter,int offset){
        const int anchor=anchorBefore?start:anchorAfter?start+length:start+length/2;
        return anchor+(gravityBefore?-extent:gravityAfter?0:-extent/2)+offset;
    };
    const auto point=[&](Qt::Edges anchors,Qt::Edges gravity){
        return QPoint(coordinate(p.anchorRect.x(),p.anchorRect.width(),p.size.width(),anchors.testFlag(Qt::LeftEdge),anchors.testFlag(Qt::RightEdge),gravity.testFlag(Qt::LeftEdge),gravity.testFlag(Qt::RightEdge),p.offset.x()),
                      coordinate(p.anchorRect.y(),p.anchorRect.height(),p.size.height(),anchors.testFlag(Qt::TopEdge),anchors.testFlag(Qt::BottomEdge),gravity.testFlag(Qt::TopEdge),gravity.testFlag(Qt::BottomEdge),p.offset.y()));
    };
    const auto flipped=[](Qt::Edges edges,Qt::Edge before,Qt::Edge after){
        const bool first=edges.testFlag(before),last=edges.testFlag(after);
        edges.setFlag(before,last);edges.setFlag(after,first);return edges;
    };
    QPoint position=point(p.anchorEdges,p.gravityEdges);QSize size=p.size;
    const auto fitAxis=[&](int &start,int &extent,int minimum,int limit,Qt::Orientation axis,Qt::Edge before,Qt::Edge after){
        const auto fits=[&](int value,int length){return value>=minimum && qint64(value)+length<=limit;};
        if(fits(start,extent))return;
        if(p.flip.testFlag(axis)){
            const auto alternative=point(flipped(p.anchorEdges,before,after),flipped(p.gravityEdges,before,after));
            const int candidate=axis==Qt::Horizontal?alternative.x():alternative.y();
            if(fits(candidate,extent))start=candidate;
        }
        if(!fits(start,extent) && p.slide.testFlag(axis))
            start=std::clamp(start,minimum,std::max(minimum,limit-extent));
        if(!fits(start,extent) && p.resize.testFlag(axis)){
            const qint64 end=qint64(start)+extent;
            start=std::clamp(start,minimum,limit-1);
            extent=int(std::clamp(end,qint64(start)+1,qint64(limit))-start);
        }
    };
    int x=position.x(),y=position.y(),width=size.width(),height=size.height();
    fitAxis(x,width,available.x(),available.x()+available.width(),Qt::Horizontal,Qt::LeftEdge,Qt::RightEdge);
    fitAxis(y,height,available.y(),available.y()+available.height(),Qt::Vertical,Qt::TopEdge,Qt::BottomEdge);
    return {x,y,width,height};
}

void NativeAppSession::constrainPopups(QObject *object,qreal visibleTopInset)
{
#if ISLAND_NATIVE_TELEGRAM_ENABLED
    auto *scene=qobject_cast<QQuickItem *>(object);
    if(!scene || scene->width()<1 || scene->height()<=visibleTopInset)return;
    const QRectF viewport(0,std::max(0.0,visibleTopInset),scene->width(),scene->height()-std::max(0.0,visibleTopInset));
    std::function<void(QQuickItem *)> visit=[&](QQuickItem *item){
        auto *view=qobject_cast<QWaylandQuickShellSurfaceItem *>(item);
        auto *xdg=view?qobject_cast<QWaylandXdgSurface *>(view->shellSurface()):nullptr;
        auto *popup=xdg?xdg->popup():nullptr;
        auto *parentXdg=popup?popup->parentXdgSurface():nullptr;
        auto *parent=view?qobject_cast<QWaylandQuickShellSurfaceItem *>(view->parentItem()):nullptr;
        if(popup && parentXdg && parent && parent->shellSurface()==parentXdg && parent->surface()){
            const auto parentWindow=parentXdg->windowGeometry();
            const QRectF local=parent->mapRectFromItem(scene,viewport);
            const auto first=parent->mapToSurface(local.topLeft())-QPointF(parentWindow.topLeft());
            const auto last=parent->mapToSurface(local.bottomRight())-QPointF(parentWindow.topLeft());
            const int left=int(std::ceil(first.x())),top=int(std::ceil(first.y()));
            const QRect available(left,top,int(std::floor(last.x()))-left,int(std::floor(last.y()))-top);
            const NativePopupPositioner positioner{popup->anchorRect(),popup->positionerSize(),popup->offset(),popup->anchorEdges(),popup->gravityEdges(),popup->flipConstraints(),popup->slideConstraints(),popup->resizeConstraints()};
            const QRect geometry=constrainedPopupGeometry(positioner,available);
            if(geometry.isValid()){
                // Send the same parent-relative geometry to the client that we
                // display. In Qt 6.8 ShellSurfaceItem's popup integration still
                // positions auto popups at unconstrainedPosition(), so update
                // the view as well before submitting the nested frame.
                if(popup->property("islandPopupConfigure").toRect()!=geometry){
                    popup->setProperty("islandPopupConfigure",geometry);
                    if(popup->configuredGeometry()!=geometry)popup->sendConfigure(geometry);
                }
                const auto windowOrigin=QPointF(parentWindow.topLeft()+geometry.topLeft());
                const auto childOffset=view->mapFromSurface(QPointF(xdg->windowGeometry().topLeft()));
                view->moveItem()->setPosition(parent->mapFromSurface(windowOrigin)-childOffset);
            }
        }
        // A submenu is constrained after its parent has moved, using its own
        // parent geometry rather than assuming every popup belongs to toplevel.
        for(auto *child:item->childItems())visit(child);
    };
    visit(scene);
#else
    Q_UNUSED(object);Q_UNUSED(visibleTopInset);
#endif
}
