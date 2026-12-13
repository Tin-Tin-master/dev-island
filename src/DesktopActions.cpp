#include "DesktopActions.h"
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QPointer>

DesktopActions::DesktopActions(QObject *parent,Transport transport)
    :QObject(parent),m_transport(std::move(transport)){}

DesktopActionRequest DesktopActions::hibernateQuery(){
    return {DesktopActionRequest::SystemBus,"org.freedesktop.login1","/org/freedesktop/login1",
        "org.freedesktop.login1.Manager","CanHibernate",{},15000};
}
void DesktopActions::send(const DesktopActionRequest &request,Completion completion){
    const QPointer<DesktopActions> guard(this);
    Completion guarded=[guard,completion=std::move(completion)](DesktopActionReply reply){
        if(guard)completion(std::move(reply));
    };
    if(m_transport)m_transport(request,std::move(guarded));
    else sendOnBus(request,std::move(guarded));
}
void DesktopActions::sendOnBus(const DesktopActionRequest &request,Completion completion){
    auto message=QDBusMessage::createMethodCall(request.service,request.path,request.interface,request.method);
    message.setArguments(request.arguments);
    const auto bus=request.bus==DesktopActionRequest::SystemBus?QDBusConnection::systemBus():QDBusConnection::sessionBus();
    auto *watcher=new QDBusPendingCallWatcher(bus.asyncCall(message,request.timeoutMs),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[watcher,completion=std::move(completion)]{
        const auto reply=watcher->reply();
        const bool ok=reply.type()!=QDBusMessage::ErrorMessage;
        completion({ok,reply.arguments().isEmpty()?QVariant():reply.arguments().first(),
            ok?QString():reply.errorMessage().left(512)});
        watcher->deleteLater();
    });
}
void DesktopActions::updateHibernate(const DesktopActionReply &reply){
    m_capabilitiesReady=true;
    const auto capability=reply.ok?reply.value.toString():QString();
    m_canHibernate=capability=="yes" || capability=="challenge";
    if(!reply.ok)m_hibernateReason="Hibernate support could not be checked: "+reply.error;
    else if(capability=="yes")m_hibernateReason="Save this session to disk and hibernate.";
    else if(capability=="challenge")m_hibernateReason="Authentication may be required to hibernate.";
    else if(capability=="no")m_hibernateReason="Your session is not authorized to hibernate.";
    else if(capability=="inhibited" || capability=="inhibitor-blocked" || capability=="challenge-inhibitor-blocked")m_hibernateReason="Hibernate is blocked by an application or system inhibitor.";
    else if(capability=="na")m_hibernateReason="Hibernate is not available in the current system configuration.";
    else m_hibernateReason="The system did not report usable hibernate support.";
    emit changed();
}
void DesktopActions::refresh(){
    if(m_busy || m_capabilityPending)return;
    m_capabilityPending=true;
    const auto generation=++m_capabilityGeneration;
    send(hibernateQuery(),[this,generation](DesktopActionReply reply){
        if(generation!=m_capabilityGeneration)return;
        m_capabilityPending=false;
        updateHibernate(reply);
    });
}
bool DesktopActions::begin(QString message){
    if(m_busy)return false;
    m_busy=true;m_error=false;m_status=std::move(message);emit changed();return true;
}
void DesktopActions::finish(QString action,const DesktopActionReply &reply,QString success){
    m_busy=false;m_error=!reply.ok;
    m_status=reply.ok?std::move(success):"Could not "+action+": "+reply.error;
    emit changed();
    if(reply.ok)emit actionAccepted(std::move(action));
}
bool DesktopActions::requestLock(){
    if(!begin("Requesting screen lock…"))return false;
    send({DesktopActionRequest::SessionBus,"org.freedesktop.ScreenSaver","/ScreenSaver",
        "org.freedesktop.ScreenSaver","Lock",{},15000},[this](DesktopActionReply reply){
        finish("lock",reply,"Screen lock requested.");
    });
    return true;
}
bool DesktopActions::requestLogout(){
    if(!begin("Opening the logout confirmation…"))return false;
    // Use Plasma's prompt API, rather than the old ksmserver logout method
    // or any unconfirmed session-termination call.
    send({DesktopActionRequest::SessionBus,"org.kde.LogoutPrompt","/LogoutPrompt",
        "org.kde.LogoutPrompt","promptLogout",{},60000},[this](DesktopActionReply reply){
        finish("logout",reply,"Logout confirmation requested.");
    });
    return true;
}
bool DesktopActions::requestHibernate(){
    if(!begin("Checking hibernate support…"))return false;
    m_capabilityPending=true;
    const auto generation=++m_capabilityGeneration;
    // Recheck immediately before the action: policy and inhibitors may have
    // changed since the dashboard became visible.
    send(hibernateQuery(),[this,generation](DesktopActionReply reply){
        if(generation!=m_capabilityGeneration)return;
        m_capabilityPending=false;updateHibernate(reply);
        if(!m_canHibernate){m_busy=false;m_error=true;m_status=m_hibernateReason;emit changed();return;}
        m_status="Requesting hibernate…";emit changed();
        send({DesktopActionRequest::SystemBus,"org.freedesktop.login1","/org/freedesktop/login1",
            "org.freedesktop.login1.Manager","Hibernate",{true},60000},[this](DesktopActionReply result){
            finish("hibernate",result,"Hibernate requested.");
        });
    });
    return true;
}
