#pragma once
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <QLockFile>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QRect>
#include <QList>
#include <QPointer>
#include <QElapsedTimer>
#include <memory>
#include "NotionLinkBridge.h"

struct NativeAppOptions {
    enum Application { Telegram, Notion, Web, Installed } application=Telegram;
    QString webService;
    QString desktopId, desktopName, desktopDirectory, desktopError;
    QStringList desktopArguments;
    QString profileRoot;
    QString runtimeDirectory;
    QString executable;
    // Google account flows use a genuine browser for YouTube and Notion Web.
    // Explicit helper executables keep the Qt renderer; discovered browsers
    // receive a separate owned profile for each service/config/presentation.
    QString browserExecutable;
    QString browserKind;
    QString role="floating";
    bool supported=false;
    bool preview=false;
    bool checkGraphicsApi=true;
};

struct NativePopupPositioner {
    QRect anchorRect;
    QSize size;
    QPoint offset;
    Qt::Edges anchorEdges,gravityEdges;
    Qt::Orientations flip,slide,resize;
};

// Own only an instance started on our private Wayland display/profile.
class NativeAppSession final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool x11 READ x11 NOTIFY changed)
    Q_PROPERTY(bool x11Supported READ x11Supported CONSTANT)
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool attached READ attached NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString socketName READ socketName CONSTANT)
    Q_PROPERTY(QString profilePath READ profilePath NOTIFY changed)
    Q_PROPERTY(QString executable READ executable NOTIFY changed)
    Q_PROPERTY(QString applicationName READ applicationName NOTIFY applicationNameChanged)
    Q_PROPERTY(QString service READ service CONSTANT)
    Q_PROPERTY(QString linkStatus READ linkStatus NOTIFY changed)
    Q_PROPERTY(bool isWebHost READ isWebHost CONSTANT)
    Q_PROPERTY(bool browserHost READ browserHost CONSTANT)
    Q_PROPERTY(QString rendererName READ rendererName CONSTANT)
    Q_PROPERTY(bool accountWindowSupported READ accountWindowSupported CONSTANT)
    Q_PROPERTY(bool accountWindowOpen READ accountWindowOpen NOTIFY changed)
    Q_PROPERTY(bool accountWindowBusy READ accountWindowBusy NOTIFY changed)
    Q_PROPERTY(bool audioMuteSupported READ audioMuteSupported CONSTANT)
    Q_PROPERTY(bool viewActive MEMBER m_viewActive NOTIFY viewActiveChanged)
    Q_PROPERTY(bool audioMuted READ audioMuted WRITE setAudioMuted NOTIFY audioMutedChanged)
public:
    NativeAppSession(QString configPath,bool preview,QObject *parent=nullptr);
    NativeAppSession(QString configPath,NativeAppOptions::Application application,bool preview,QObject *parent=nullptr);
    NativeAppSession(QString configPath,NativeAppOptions options,QObject *parent=nullptr);
    static NativeAppOptions webOptions(QString service,bool preview,QString executable={});
    static NativeAppOptions installedOptions(QString id,QString name,bool preview);
    static QVariantMap youtubeBrowser(const QStringList &searchPaths);
    static bool validWebService(const QString &service);
    static bool embeddedWebSupported();
    static bool validateWebDisplay(const QString &runtime,const QString &display,QString &error);
    ~NativeAppSession() override;
    bool x11() const {return m_x11;}
    bool x11Supported() const;
    Q_INVOKABLE bool useX11(bool enabled);
    bool supported() const {return m_options.supported && !m_options.preview;}
    bool running() const {return m_audioProbe || m_process.state()!=QProcess::NotRunning;}
    bool attached() const {return m_attached;}
    QString status() const {return m_status;}
    QString socketName() const {return m_socket;}
    QString profilePath() const;
    QString executable() const;
    QString applicationName() const;
    void setDesktopName(const QString &name);
    QString service() const {return isInstalled()?m_options.desktopId:isWebHost()?m_options.webService:isNotion()?"notion":"telegram";}
    bool isWebHost()const{return m_options.application==NativeAppOptions::Web;}
    bool browserHost()const{return isWebHost() && (service()=="youtube" || service()=="notion-web") && !m_options.browserExecutable.isEmpty() && (m_options.browserKind=="firefox" || m_options.browserKind=="chromium");}
    QString rendererName()const{return browserHost()?(m_options.browserKind=="firefox"?QStringLiteral("Firefox"):QStringLiteral("Chromium")):isWebHost()?QStringLiteral("Qt WebEngine"):QStringLiteral("Installed application");}
    bool accountWindowSupported()const{return supported() && browserHost();}
    bool accountWindowOpen()const{return m_accountRequested || m_accountProcess.state()!=QProcess::NotRunning;}
    bool accountWindowBusy()const{return m_accountRequested || m_accountReturning;}
    bool audioMuteSupported()const{return isWebHost() && !browserHost();}
    bool audioMuted()const{return m_audioMuted;}
    void setAudioMuted(bool muted);
    QString linkStatus() const {return m_linkStatus;}
    void setIslandExecutable(QString executable){m_islandExecutable=std::move(executable);}
    void setRole(QString role);
    // Applied to this owned child on its next start; never changes Plasma's
    // process environment or disables hardware acceleration.
    Q_INVOKABLE bool configureResources(const QString &graphicsMode,const QString &memoryMode);
    Q_INVOKABLE void setAppearance(const QString &theme,bool dark);
    static QProcessEnvironment applyGraphicsPreference(QProcessEnvironment environment,const QString &graphicsMode);
    void setHostCompositor(QObject *compositor){m_hostCompositor=compositor;}
    Q_INVOKABLE bool checkRenderer(QObject *window);
    Q_INVOKABLE bool prepare(QObject *window=nullptr);
    Q_INVOKABLE bool start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void surfaceReady();
    Q_INVOKABLE void hostFailed(QString message);
    Q_INVOKABLE QVariantMap launchPlan() const;
    Q_INVOKABLE QVariantMap accountWindowPlan() const;
    Q_INVOKABLE bool openAccountWindow();
    Q_INVOKABLE bool returnToIsland();
    Q_INVOKABLE void configureOutput(QObject *output,int width,int height);
    Q_INVOKABLE bool activateLinks();
    Q_INVOKABLE bool openLink(const QUrl &url);
    Q_INVOKABLE void configureToplevel(QObject *toplevel,int width,int height);
    static QRect constrainedPopupGeometry(const NativePopupPositioner &positioner,const QRect &available);
    void constrainPopups(QObject *scene,qreal visibleTopInset=0);
signals:
    void applicationNameChanged();
    void changed();
    void viewActiveChanged();
    void audioMutedChanged();
    void linkActivated();
    void accountWindowFinished();
private:
    bool isInstalled() const {return m_options.application==NativeAppOptions::Installed;}
    bool isNotion() const {return m_options.application==NativeAppOptions::Notion;}
    void prepareAppearance();
    QStringList arguments() const;
    QString notionInstance() const;
    void sendNotionLink();
    void cancelNotionLink();
    void terminateOwned();
    bool probeTelegramAudio();
    void cancelAudioProbe();
    QProcessEnvironment environment() const;
    QProcessEnvironment accountEnvironment() const;
    QStringList accountArguments() const;
    void startAccountWindow();
    void readWebOutput();
    void sendAudioState();
    QString m_config,m_socket,m_status;
    NativeAppOptions m_options;
    QString m_theme;
    bool m_dark=false;
    std::unique_ptr<QTemporaryDir> m_appearance;
    QPointer<QProcess> m_audioProbe;
    NotionLinkBridge m_links;
    QString m_islandExecutable,m_linkStatus;
    std::unique_ptr<QTemporaryFile> m_instance;
    QTimer m_startup,m_kill;
    QTimer m_accountKill;
    QTimer m_linkRetry;
    QUrl m_pendingLink;
    QElapsedTimer m_linkWait;
    bool m_linkForwarding=false;
    std::unique_ptr<QLockFile> m_lock;
    bool m_prepared=false,m_attached=false,m_failed=false;
    quint64 m_linkSerial=0;
    QByteArray m_webOutput;
    bool m_viewActive=false;
    bool m_audioMuted=false;
    bool m_accountRequested=false,m_accountReturning=false,m_resumeAfterAccount=false;
    bool m_x11=false,m_x11WindowMapped=false,m_x11SurfaceReady=false;
    qint64 m_appGroup=0;
    QPointer<QObject> m_hostCompositor;
    QString m_graphicsMode="system",m_memoryMode="balanced";
    // QProcess destruction can finish reaping a slow child. Keep its profile
    // lease, private configuration and Flatpak instance alive until then.
    QProcess m_process;
    QProcess m_accountProcess;
    QProcess m_stopper;
    QProcess m_linkProcess;
};
