#pragma once
#include <QObject>
#include <QDeadlineTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QTcpServer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <functional>
#include "SpotifyCredentialStore.h"
class QLockFile;

struct SpotifyOptions {
    QString configPath;
    bool preview=false;
    quint16 callbackPort=43821;
    QUrl authorizeUrl=QUrl("https://accounts.spotify.com/authorize");
    QUrl tokenUrl=QUrl("https://accounts.spotify.com/api/token");
    QUrl apiBase=QUrl("https://api.spotify.com/v1/");
    std::shared_ptr<SpotifyCredentialStore> credentialStore;
};

class SpotifyClient final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString clientId READ clientId NOTIFY changed)
    Q_PROPERTY(QString redirectUri READ redirectUri CONSTANT)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(bool authorizing READ authorizing NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool canPlay READ canPlay NOTIFY changed)
    Q_PROPERTY(QString accountName READ accountName NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString viewTitle READ viewTitle NOTIFY changed)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(QString deviceId READ deviceId NOTIFY changed)
    Q_PROPERTY(bool canNext READ canNext NOTIFY changed)
    Q_PROPERTY(bool canPrevious READ canPrevious NOTIFY changed)
    Q_PROPERTY(bool inPlaylist READ inPlaylist NOTIFY changed)
    Q_PROPERTY(bool remembered READ remembered NOTIFY changed)
    Q_PROPERTY(QString storageStatus READ storageStatus NOTIFY changed)
public:
    explicit SpotifyClient(SpotifyOptions options,QObject *parent=nullptr);
    ~SpotifyClient() override;
    bool available() const{return !m_options.preview && m_endpointsValid;}
    QString clientId() const{return m_clientId;}
    QString redirectUri() const;
    bool connected() const{return m_connected;}
    bool authorizing() const{return m_authorizing;}
    bool busy() const{return m_restoreBusy || m_authorizing || m_tokenBusy || m_profileBusy || m_catalogBusy || m_devicesBusy || m_playBusy;}
    bool canPlay() const{return m_connected && !m_deviceId.isEmpty() && m_scopes.contains("user-modify-playback-state") && !m_playBusy;}
    QString accountName() const{return m_accountName;}
    QString status() const{return m_status;}
    QString viewTitle() const;
    QVariantList entries() const{return m_entries;}
    QVariantList devices() const{return m_devices;}
    QString deviceId() const{return m_deviceId;}
    bool canNext() const{return m_hasNext && !m_catalogBusy;}
    bool canPrevious() const{return m_offset>0 && !m_catalogBusy;}
    bool inPlaylist() const{return m_view=="tracks";}
    bool remembered() const{return m_remembered;}
    QString storageStatus() const{return m_storageStatus;}
    Q_INVOKABLE bool reloadConfiguration();
    Q_INVOKABLE bool configureClient(QString clientId);
    Q_INVOKABLE void connectAccount();
    Q_INVOKABLE void cancelConnect();
    Q_INVOKABLE void disconnectAccount();
    Q_INVOKABLE void restoreAccount();
    Q_INVOKABLE void rememberAccount();
    Q_INVOKABLE void search(QString query);
    Q_INVOKABLE void showPlaylists();
    Q_INVOKABLE void openPlaylist(QString id,QString name);
    Q_INVOKABLE void backToPlaylists();
    Q_INVOKABLE void nextPage();
    Q_INVOKABLE void previousPage();
    Q_INVOKABLE void refreshDevices();
    Q_INVOKABLE void selectDevice(QString id);
    Q_INVOKABLE void play(QString uri);
    Q_INVOKABLE void openInSpotify(QString uri);
signals:
    void changed();
    void authorizationRequested(QUrl url);
    void externalLinkRequested(QUrl url);
    void playbackRequested();
private:
    struct Response {int status=0;QJsonDocument json;QString error;QByteArray retryAfter;};
    using Done=std::function<void(Response)>;
    using Guard=std::function<bool()>;
    void request(QByteArray method,QUrl url,QByteArray body,QByteArray contentType,QString bearer,qsizetype limit,Done done);
    void api(QByteArray method,QString path,QByteArray body,Done done,Guard guard={},bool retried=false);
    void withToken(std::function<void(bool)> done);
    void tokenRequest(QByteArray form,bool refresh);
    void loadProfile();
    void loadCurrentPage();
    void acceptCallbacks();
    void clearSession(QString message);
    QString credentialKey() const;
    using CredentialLease=std::shared_ptr<QLockFile>;
    void acquireCredentialLease(std::function<void(CredentialLease)> done);
    void forgetCredential(QString key,bool report=false,CredentialLease lease={},QString rejectedRefresh={});
    void refreshSavedSession();
    void setStatus(QString status);
    void setBackoff(const Response &response);
    QString apiError(const Response &response) const;
    bool readConfiguration(QByteArray &bytes,QString &id,QString &error) const;
    static QVariantMap trackEntry(const QJsonObject &object);
    static QVariantMap playlistEntry(const QJsonObject &object);
    SpotifyOptions m_options;
    std::shared_ptr<SpotifyCredentialStore> m_credentials;
    CredentialLease m_credentialLease;
    QNetworkAccessManager m_network;
    QTcpServer m_listener;
    QTimer m_authTimeout;
    QList<QPointer<QNetworkReply>> m_replies;
    QList<std::function<void(bool)>> m_waiters;
    QDeadlineTimer m_expiry{0};
    QString m_clientId,m_access,m_refresh,m_state,m_verifier,m_callback;
    QStringList m_scopes;
    QByteArray m_configBytes;
    QString m_accountName,m_status="Connect your Spotify account to search and browse playlists.";
    QString m_storageStatus;
    QString m_view="playlists",m_query,m_playlistId,m_playlistName,m_deviceId;
    QVariantList m_entries,m_devices;
    bool m_endpointsValid=false,m_connected=false,m_authorizing=false,m_tokenBusy=false,m_profileBusy=false;
    bool m_catalogBusy=false,m_devicesBusy=false,m_playBusy=false,m_hasNext=false;
    bool m_restoreBusy=false,m_restoring=false,m_remembered=false;
    int m_offset=0,m_parentOffset=0;
    quint64 m_authGeneration=0,m_catalogGeneration=0,m_deviceGeneration=0;
    quint64 m_credentialGeneration=0;
    qint64 m_retryAt=0;
};
