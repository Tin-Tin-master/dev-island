#pragma once
#include <QObject>
#include <QVariantList>
#include <QFileSystemWatcher>
#include <functional>

struct SessionOptions {
    QString executable;
    QString runtimePrefix;
    QString nixStore;
    QString configPath;
    QString autostartPath;
    QString runtimeRoots;
    bool panelContext = false;
    bool panelsAllowed = true;
    bool preview = false;
    bool webEnabled = false;
    QString modePath;
    int panelReadyTimeoutMs = 2500;
    int floatingReadyTimeoutMs = 8000;
};

class SessionControl final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool panelContext READ panelContext NOTIFY changed)
    Q_PROPERTY(bool panelsAllowed READ panelsAllowed CONSTANT)
    Q_PROPERTY(bool webSupported READ webSupported CONSTANT)
    Q_PROPERTY(QVariantList panels READ panels NOTIFY changed)
    Q_PROPERTY(bool autostartEnabled READ autostartEnabled NOTIFY changed)
    Q_PROPERTY(bool autostartEditable READ autostartEditable NOTIFY changed)
    Q_PROPERTY(QString autostartVersion READ autostartVersion NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool hasError READ hasError NOTIFY changed)
public:
    explicit SessionControl(SessionOptions options, QObject *parent = nullptr);
    static SessionOptions defaults(const QString &configPath, bool preview);
    static bool upgradeManagedStartup(const SessionOptions &options, QString &error);
    void configureRuntime(QString executable, QString prefix);
    void setPanelContext(bool value) { m_options.panelContext = value; emit changed(); }
    bool busy() const { return m_busy; }
    bool available() const;
    bool panelContext() const { return m_options.panelContext; }
    bool panelsAllowed() const { return m_options.panelsAllowed; }
    bool webSupported() const {return m_options.webEnabled && !m_options.preview;}
    QVariantList panels() const { return m_panels; }
    bool autostartEnabled() const { return m_startupEnabled; }
    bool autostartEditable() const { return m_startupEditable && !m_options.preview; }
    QString autostartVersion() const { return m_startupVersion; }
    QString status() const { return m_status; }
    bool hasError() const { return m_error; }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void openFloating();
    Q_INVOKABLE void closePresentation(bool quitFloating = false);
    Q_INVOKABLE void setPanelReady(int panelId, bool ready);
    Q_INVOKABLE bool activatePanel(int panelId);
    Q_INVOKABLE void openSpotifyWeb();
    Q_INVOKABLE void openWebPage(const QString &page);
    Q_INVOKABLE void openAssistant(const QString &id);
    Q_INVOKABLE void setAutostart(bool enabled);
    Q_INVOKABLE void changePanel(int panelId, bool enable);
    static QString requestToken(const QString &configPath);
    static bool requestExisting(const QString &configPath, QString &error, const QString &page = {}, const QString &nonce = {});
    void acknowledgeFloatingShown();
    static QString requestedPage(const QString &configPath);
    void listenForRequests(QString initialToken);
signals:
    void changed();
    void showRequested();
    void pageRequested(QString page);
    void dismissRequested();
    void quitRequested();
private:
    struct Result {
        bool ok = false; QString message; QVariantList panels; bool hasPanels = false;
        bool closeHandoff = false, quitFloating = false;
        int returnPanel = 0;
        QString expectedRevision;
    };
    void start(std::function<Result()> operation);
    void readStartup();
    void setStatus(QString message, bool error);
    void checkRequest();
    void acknowledgePanelRequest();
    SessionOptions m_options;
    bool m_busy = false;
    bool m_error = false;
    bool m_startupEnabled = false;
    bool m_startupEditable = true;
    QString m_startupVersion;
    QByteArray m_startupBytes;
    QString m_status;
    QVariantList m_panels;
    QFileSystemWatcher m_requests;
    QFileSystemWatcher m_panelRequests;
    int m_readyPanel = 0;
    QString m_lastRequest;
};
