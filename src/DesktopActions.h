#pragma once
#include <QObject>
#include <QString>
#include <QVariantList>
#include <functional>

// Small injectable transport boundary: tests never contact the user's session
// or invoke a real lock, logout, or sleep operation.
struct DesktopActionRequest {
    enum Bus { SessionBus, SystemBus } bus=SessionBus;
    QString service,path,interface,method;
    QVariantList arguments;
    int timeoutMs=15000;
};
struct DesktopActionReply {
    bool ok=false;
    QVariant value;
    QString error;
};

class DesktopActions final:public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool canHibernate READ canHibernate NOTIFY changed)
    Q_PROPERTY(bool capabilitiesReady READ capabilitiesReady NOTIFY changed)
    Q_PROPERTY(QString hibernateReason READ hibernateReason NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool hasError READ hasError NOTIFY changed)
public:
    using Completion=std::function<void(DesktopActionReply)>;
    using Transport=std::function<void(const DesktopActionRequest &,Completion)>;
    explicit DesktopActions(QObject *parent=nullptr,Transport transport={});
    bool busy()const{return m_busy;}
    bool canHibernate()const{return m_canHibernate;}
    bool capabilitiesReady()const{return m_capabilitiesReady;}
    QString hibernateReason()const{return m_hibernateReason;}
    QString status()const{return m_status;}
    bool hasError()const{return m_error;}
    Q_INVOKABLE void refresh();
    Q_INVOKABLE bool requestLock();
    Q_INVOKABLE bool requestLogout();
    Q_INVOKABLE bool requestHibernate();
signals:
    void changed();
    void actionAccepted(QString action);
private:
    static DesktopActionRequest hibernateQuery();
    void send(const DesktopActionRequest &,Completion);
    void sendOnBus(const DesktopActionRequest &,Completion);
    bool begin(QString message);
    void finish(QString action,const DesktopActionReply &reply,QString success);
    void updateHibernate(const DesktopActionReply &reply);
    Transport m_transport;
    bool m_busy=false,m_error=false,m_canHibernate=false,m_capabilitiesReady=false,m_capabilityPending=false;
    quint64 m_capabilityGeneration=0;
    QString m_status,m_hibernateReason="Checking hibernate support…";
};
