#pragma once
#include "AppModel.h"
#include "FileShelf.h"
#include "UtilityStore.h"
#include "AccountService.h"
#include "Preferences.h"
#include "SessionControl.h"
#include "ModeState.h"
#include "MediaController.h"
#include "CoverPalette.h"
#include "LyricsController.h"
#include "SpotifyClient.h"
#include "SpotifyWebPolicy.h"
#include "ServiceWebPolicy.h"
#include "NativeAppSession.h"
#include "TerminalSession.h"
#include "AssistantSections.h"
#include "JarvisController.h"
#include <QObject>
#include <QFileSystemWatcher>
#include <QVariantList>
#include <QHash>
#include <QUrl>
#include <functional>
#include <QtQml/qqmlregistration.h>

class Backend : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the application")
    Q_PROPERTY(QObject *utilities READ utilities CONSTANT)
    Q_PROPERTY(QObject *fileShelf READ fileShelf CONSTANT)
    Q_PROPERTY(QObject *accounts READ accounts CONSTANT)
    Q_PROPERTY(AppModel *items READ items CONSTANT)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QStringList groups READ groups NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool hasError READ hasError NOTIFY statusChanged)
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY statusChanged)
    Q_PROPERTY(QString configPath READ configPath CONSTANT)
    Q_PROPERTY(QVariantList applications READ applications NOTIFY applicationsChanged)
    Q_PROPERTY(bool applicationsLoading READ applicationsLoading NOTIFY applicationsChanged)
    Q_PROPERTY(QObject *preferences READ preferences CONSTANT)
    Q_PROPERTY(QObject *sessionControl READ sessionControl CONSTANT)
    Q_PROPERTY(QObject *modeState READ modeObject CONSTANT)
    Q_PROPERTY(QObject *media READ mediaObject CONSTANT)
    Q_PROPERTY(QObject *artwork READ artworkObject CONSTANT)
    Q_PROPERTY(QObject *lyrics READ lyricsObject CONSTANT)
    Q_PROPERTY(QObject *spotify READ spotifyObject CONSTANT)
    Q_PROPERTY(QObject *webPolicy READ webPolicyObject CONSTANT)
    Q_PROPERTY(QObject *telegramPolicy READ telegramPolicyObject CONSTANT)
    Q_PROPERTY(QObject *notionPolicy READ notionPolicyObject CONSTANT)
    Q_PROPERTY(QObject *nativeTelegram READ nativeTelegramObject CONSTANT)
    Q_PROPERTY(QObject *nativeNotion READ nativeNotionObject CONSTANT)
    Q_PROPERTY(QObject *assistants READ assistantsObject CONSTANT)
    Q_PROPERTY(bool webAvailable READ webAvailable CONSTANT)
    Q_PROPERTY(QObject *terminal READ terminalObject CONSTANT)
    Q_PROPERTY(QObject *jarvis READ jarvisObject CONSTANT)
    Q_PROPERTY(QString applicationsStatus READ applicationsStatus NOTIFY applicationsChanged)
public:
    Backend(QString configPath, bool dryRun, QObject *parent = nullptr, bool initialize = true);
    ~Backend() override;
    static QString defaultConfigPath();
    QObject *utilities() { return &m_utilities; }
    QObject *fileShelf() { return &m_fileShelf; }
    QObject *accounts() { return &m_accounts; }
    AppModel *items() { return &m_model; }
    int count() const { return m_model.rowCount(); }
    QVariantList entries() const;
    QStringList groups() const;
    QString status() const { return m_status; }
    bool hasError() const { return m_error; }
    bool canEdit() const { return !m_readOnly; }
    QString configPath() const { return m_path; }
    QObject *preferences() { return &m_preferences; }
    Preferences *preferencesStore() { return &m_preferences; }
    QObject *sessionControl() { return &m_sessionControl; }
    SessionControl *sessionManager() { return &m_sessionControl; }
    QObject *modeObject() {return &m_mode;}
    ModeState *modeState() {return &m_mode;}
    QObject *mediaObject() {return &m_media;}
    QObject *artworkObject() {return &m_artwork;}
    QObject *lyricsObject() {return &m_lyrics;}
    QObject *spotifyObject() {return &m_spotify;}
    QObject *webPolicyObject() {return &m_webPolicy;}
    QObject *telegramPolicyObject() {return &m_telegramPolicy;}
    QObject *notionPolicyObject() {return &m_notionPolicy;}
    QObject *nativeTelegramObject() {return &m_nativeTelegram;}
    NativeAppSession *nativeTelegramSession() {return &m_nativeTelegram;}
    QObject *nativeNotionObject() {return &m_nativeNotion;}
    NativeAppSession *nativeNotionSession() {return &m_nativeNotion;}
    QObject *assistantsObject(){return &m_assistants;}
    AssistantSections *assistantSections(){return &m_assistants;}
    bool webAvailable() const {return m_webAvailable;}
    void setWebAvailable(bool available){m_webAvailable=available && !m_dryRun;}
    QObject *jarvisObject(){return &m_jarvis;}
    void setPanelContext(bool panel);
    QObject *terminalObject() {return &m_terminal;}
    TerminalSession *terminalSession() {return &m_terminal;}
    QVariantList applications() const { return m_applications; }
    bool applicationsLoading() const { return m_applicationsLoading; }
    QString applicationsStatus() const { return m_applicationsStatus; }
    Q_INVOKABLE void refreshApplications();
    Q_INVOKABLE bool addItem(QString label, QString kind, QString target, QString arguments);
    Q_INVOKABLE bool saveItem(const QVariantMap &draft, const QVariantMap &original = {});
    Q_INVOKABLE bool removeItem(const QString &id, const QVariantMap &original = {});
    Q_INVOKABLE bool moveItem(const QString &id, int direction);
    Q_INVOKABLE bool moveItemInGroup(const QString &id, int direction, const QString &expectedGroup);
    Q_INVOKABLE bool renameGroup(const QString &name, QString replacement, const QStringList &expectedMembers);
    Q_INVOKABLE bool removeGroup(const QString &name, const QStringList &expectedMembers);
    Q_INVOKABLE QObject *embeddedAppFor(const QString &id);
    Q_INVOKABLE bool activate(const QString &id, bool dryRun = false);
    Q_INVOKABLE bool activateProject(const QString &id, const QString &action, bool dryRun = false);
    Q_INVOKABLE bool prepareProjectTerminal(const QString &id);
    Q_INVOKABLE QString folderPath(const QUrl &url) const { return url.isLocalFile() ? url.toLocalFile() : QString(); }
    Q_INVOKABLE QVariantMap outsidePlan(const QString &page);
    Q_INVOKABLE bool openSectionOutside(const QString &page);
    Q_INVOKABLE void acknowledgeJarvisPage(const QString &requestId,const QString &page,bool selected,bool accountView=false);
    Q_INVOKABLE QUrl localFileUrl(const QString &path)const {const QUrl url(path);return url.isLocalFile()?url:QUrl::fromLocalFile(path);}
    Q_INVOKABLE bool reload();
signals:
    void changed();
    void statusChanged();
    void applicationsChanged();
    void embeddedAppRequested(QString id);
    void activationFailed();
    void jarvisPageRequested(QString requestId,QString page);
private:
    void performJarvisAction(QString requestId,QString action,QString target,JarvisController::DesktopResult reply);
    void finishJarvisPage(bool ok,QString state,QString message);
    void checkJarvisPage();
    void cancelJarvisPage();
    bool read(QList<AppItem> &items);
    bool write(const QList<AppItem> &items);
    bool change(const std::function<bool(QList<AppItem> &)> &operation);
    void watch();
    void setStatus(QString message, bool error = false);
    bool changeGroup(const QString &name, const QString &replacement, const QStringList &expectedMembers);
    bool launchDesktop(const AppItem &item);
    void pruneEmbeddedApps();
    QHash<QString,NativeAppSession *> m_embeddedApps;
    AccountService m_accounts;
    AppModel m_model;
    QString m_path;
    FileShelf m_fileShelf;
    UtilityStore m_utilities;
    Preferences m_preferences;
    SessionControl m_sessionControl;
    ModeState m_mode;
    MediaController m_media;
    CoverPalette m_artwork;
    LyricsController m_lyrics;
    SpotifyClient m_spotify;
    SpotifyWebPolicy m_webPolicy;
    ServiceWebPolicy m_telegramPolicy;
    ServiceWebPolicy m_notionPolicy;
    NativeAppSession m_nativeTelegram;
    NativeAppSession m_nativeNotion;
    AssistantSections m_assistants;
    bool m_webAvailable=false;
    TerminalSession m_terminal;
    JarvisController m_jarvis;
    void configureJarvis();
    QString m_jarvisPageId,m_jarvisPageTarget;
    JarvisController::DesktopResult m_jarvisPageReply;
    QTimer m_jarvisPageTimer;
    QMetaObject::Connection m_jarvisNativeConnection;
    bool m_jarvisPageSelected=false;
    std::shared_ptr<bool> m_jarvisActionAllowed;
    QString m_status;
    bool m_dryRun = false;
    bool m_readOnly = false;
    bool m_error = false;
    QFileSystemWatcher m_watcher;
    QVariantList m_applications;
    QHash<QString, QVariantMap> m_applicationIcons;
    bool m_applicationsLoading = false;
    bool m_applicationsLoaded = false;
    QString m_applicationsStatus;
};
