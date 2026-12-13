#include "MediaController.h"
#include <QDBusArgument>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QUrl>
#include <cmath>
#include <algorithm>

static constexpr auto playerInterface="org.mpris.MediaPlayer2.Player";
static constexpr auto playerPath="/org/mpris/MediaPlayer2";
MediaController::MediaController(bool preview,QObject *parent,QDBusConnection bus)
    :QObject(parent),m_local(preview,this),m_bus(bus),m_watcher(this),m_preview(preview) {
    m_watcher.setConnection(m_bus);m_watcher.setWatchMode(QDBusServiceWatcher::WatchForOwnerChange);m_watcher.addWatchedService("org.mpris.MediaPlayer2*");
    connect(&m_watcher,&QDBusServiceWatcher::serviceOwnerChanged,this,[this](const QString &service,const QString &,const QString &) {
        if(service==m_selected){++m_generation;m_pollPending=false;m_connected=false;m_track.clear();resetClock();emit changed();}if(m_active || m_compactMonitoring)refresh();
    });
    m_eventPoll.setSingleShot(true);m_eventPoll.setInterval(40);connect(&m_eventPoll,&QTimer::timeout,this,&MediaController::poll);
    // Signals carry changes; this slower poll only repairs missed signals / clock drift.
    m_timer.setInterval(15000);connect(&m_timer,&QTimer::timeout,this,[this]{if(m_selected.isEmpty())refresh();else poll();});
    m_clock.setInterval(100);connect(&m_clock,&QTimer::timeout,this,&MediaController::positionChanged);
    m_status="Choose local audio or start any MPRIS-compatible player.";
    connect(&m_local, &LocalMusic::audioLevelChanged, this, &MediaController::audioLevelChanged);
    connect(&m_local,&LocalMusic::changed,this,[this]{emit changed();});
    connect(&m_local,&LocalMusic::positionChanged,this,[this]{if(m_active && m_selected=="local")emit positionChanged();});
}
QVariantMap MediaController::decode(const QVariantMap &p) {
    const auto meta=qdbus_cast<QVariantMap>(p.value("Metadata"));
    const auto artists=qdbus_cast<QStringList>(meta.value("xesam:artist"));
    QString id; const auto raw=meta.value("mpris:trackid");
    if(raw.canConvert<QDBusObjectPath>())id=raw.value<QDBusObjectPath>().path();else id=raw.toString();
    const bool control=p.value("CanControl").toBool(),playing=p.value("PlaybackStatus").toString()=="Playing";
    const double duration=std::max(0.0,meta.value("mpris:length").toLongLong()/1000000.0);
    const double rawVolume=p.value("Volume").toDouble();const double volume=std::isfinite(rawVolume)?std::clamp(rawVolume,0.0,1.0):0.0;
    const auto rate=p.value("Rate", 1.).toDouble();
    bool minOk=false, maxOk=false;
    const auto minimum=p.value("MinimumRate").toDouble(&minOk);
    const auto maximum=p.value("MaximumRate").toDouble(&maxOk);
    const bool canSetRate=control && p.contains("Rate") && std::isfinite(rate) && minOk && maxOk
        && std::isfinite(minimum) && std::isfinite(maximum) && minimum <= 1. && maximum >= 1. && minimum < maximum;
    const auto rawArt=QUrl(meta.value("mpris:artUrl").toString().left(4096));
    const bool safeArt=rawArt.scheme()=="https" || rawArt.scheme()=="http" || (rawArt.isLocalFile() && rawArt.host().isEmpty());
    return {{"title",meta.value("xesam:title").toString().left(512)},{"artist",artists.join(", ").left(512)},
        {"primaryArtist",artists.value(0).left(512)},{"artUrl",safeArt?rawArt.toString():QString()},{"lyrics",meta.value("xesam:asText").toString().left(262144)},
        {"album",meta.value("xesam:album").toString().left(512)},{"trackId",id},{"playing",playing},
        {"rate",std::isfinite(rate)?rate:1.0},{"canSetRate",canSetRate},{"minimumRate",minimum},{"maximumRate",maximum},
        {"duration",duration},{"position",std::clamp(p.value("Position").toLongLong()/1000000.0,0.0,std::max(duration,0.0))},
        {"canToggle",control && p.value(playing?"CanPause":"CanPlay").toBool()},
        {"canNext",control && p.value("CanGoNext").toBool()},{"canPrevious",control && p.value("CanGoPrevious").toBool()},
        {"canSeek",control && p.value("CanSeek").toBool() && duration>0 && id.startsWith('/') && id!="/org/mpris/MediaPlayer2/TrackList/NoTrack"},
        {"hasVolume",control && p.contains("Volume")},{"volume",volume}};
}
double MediaController::position() const {
    if(m_selected=="local")return m_local.position();
    double value=m_anchorPosition;
    if(m_connected && m_track.value("playing").toBool() && m_elapsed.isValid())value+=m_elapsed.elapsed()/1000.0*m_track.value("rate",1.0).toDouble();
    const auto duration=m_track.value("duration").toDouble();return duration>0?std::clamp(value,0.0,duration):std::max(0.0,value);
}
void MediaController::resetClock(){
    m_anchorPosition=m_track.value("position").toDouble();m_elapsed.restart();
    if(m_active && m_connected && m_track.value("playing").toBool() && m_track.value("rate",1.0).toDouble()!=0)m_clock.start();else m_clock.stop();
    // A late metadata reply can arrive after the Music page closes.
    // The compact view consumes track changes and has no position indicator.
    if (m_active) emit positionChanged();
}
void MediaController::pauseForService(){
    if(m_selected=="local")m_local.pause();
    else if(m_track.value("playing").toBool() && m_track.value("canToggle").toBool())command("PlayPause");
}
void MediaController::setActive(bool active) {
    if(m_active==active)return;m_active=active;
    if (!active) m_local.setMeterActive(false);
    if(active) {refresh();m_timer.start();if(m_connected && m_track.value("playing").toBool())m_clock.start();}else {m_timer.stop();if(!m_compactMonitoring)m_eventPoll.stop();m_clock.stop();}
}
void MediaController::setCompactMonitoring(bool enabled) {
    if (m_compactMonitoring == enabled) return;
    m_compactMonitoring = enabled;
    if (!m_active) {
        if (enabled) refresh();
        else m_eventPoll.stop();
    }
    emit compactMonitoringChanged();
}
void MediaController::refresh() {
    const auto scan=++m_scanGeneration;
    if(!m_bus.isConnected()) {m_connected=false;m_track.clear();m_players.clear();resetClock();m_status="Session D-Bus is unavailable.";emit changed();return;}
    auto request=QDBusMessage::createMethodCall("org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus","ListNames");
    auto *watcher=new QDBusPendingCallWatcher(m_bus.asyncCall(request,2000),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher,scan] {
        QDBusPendingReply<QStringList> reply=*watcher;watcher->deleteLater();
        if(scan!=m_scanGeneration)return;
        if(reply.isError()) {m_status=reply.error().message();emit changed();return;}
        QStringList names;for(const auto &name:reply.value())if(name.startsWith("org.mpris.MediaPlayer2."))names.append(name);
        std::sort(names.begin(),names.end(),[](const auto &a,const auto &b) {const bool as=a.contains("spotify",Qt::CaseInsensitive),bs=b.contains("spotify",Qt::CaseInsensitive);return as!=bs?as:a<b;});
        m_players.clear();for(const auto &name:names)m_players.append(QVariantMap{{"service",name},{"name",name.mid(23)}});
        if(m_selected!="local" && !names.contains(m_selected))selectPlayer(names.value(0));else poll();
        if(names.isEmpty() && m_selected!="local") {m_connected=false;m_track.clear();resetClock();m_status="Start Spotify or play media in an MPRIS-enabled browser.";}
        emit changed();
    });
}
void MediaController::selectPlayer(const QString &service) {
    bool exists=service.isEmpty() || service=="local";for(const auto &p:m_players)if(p.toMap()["service"]==service)exists=true;if(!exists)return;
    if(!m_selected.isEmpty() && m_selected!="local") {
        m_bus.disconnect(m_selected,playerPath,"org.freedesktop.DBus.Properties","PropertiesChanged",this,SLOT(propertiesChanged(QString,QVariantMap,QStringList)));
        m_bus.disconnect(m_selected,playerPath,playerInterface,"Seeked",this,SLOT(seeked(qlonglong)));
    }
    if(m_selected=="local" && service!="local"){m_local.setMeterActive(false);m_local.pause();}
    ++m_generation;m_pollPending=false;m_pollAgain=false;m_selected=service;m_track.clear();m_connected=false;resetClock();
    if(!service.isEmpty() && service!="local") {
        m_bus.connect(service,playerPath,"org.freedesktop.DBus.Properties","PropertiesChanged",this,SLOT(propertiesChanged(QString,QVariantMap,QStringList)));
        m_bus.connect(service,playerPath,playerInterface,"Seeked",this,SLOT(seeked(qlonglong)));poll();
    }emit changed();
}
void MediaController::poll() {
    if(m_selected=="local" || m_selected.isEmpty() || m_pollPending)return;
    auto request=QDBusMessage::createMethodCall(m_selected,playerPath,"org.freedesktop.DBus.Properties","GetAll");request<<QString::fromLatin1(playerInterface);
    const auto generation=m_generation;m_pollPending=true;
    auto *watcher=new QDBusPendingCallWatcher(m_bus.asyncCall(request,2000),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher,generation] {
        QDBusPendingReply<QVariantMap> reply=*watcher;watcher->deleteLater();if(generation!=m_generation)return;m_pollPending=false;
        if(reply.isError()) {m_connected=false;m_track.clear();m_status=reply.error().message();}
        else {m_connected=true;m_track=decode(reply.value());m_status=m_preview?"Preview: media commands are disabled.":"Connected";}
        resetClock();
        emit changed();
        if(m_pollAgain && (m_active || m_compactMonitoring)){m_pollAgain=false;m_eventPoll.start();}
    });
}
void MediaController::propertiesChanged(const QString &interface,const QVariantMap &,const QStringList &) {if(interface==QLatin1String(playerInterface) && (m_active || m_compactMonitoring)){if(m_pollPending)m_pollAgain=true;else m_eventPoll.start();}}
void MediaController::seeked(qlonglong microseconds) {if(m_connected){++m_generation;m_pollPending=false;m_track["position"]=std::max(0.0,microseconds/1000000.0);resetClock();}poll();}
void MediaController::send(const QString &interface,const QString &method,const QVariantList &args) {
    if(m_preview || !m_connected || m_selected.isEmpty())return;
    auto request=QDBusMessage::createMethodCall(m_selected,playerPath,interface,method);request.setArguments(args);
    const auto generation=m_generation;auto *watcher=new QDBusPendingCallWatcher(m_bus.asyncCall(request,2000),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher,generation] {
        QDBusPendingReply<> reply=*watcher;watcher->deleteLater();if(generation!=m_generation)return;
        if(reply.isError()) {m_status=reply.error().message();emit changed();}else poll();
    });
}
void MediaController::command(const QString &action) {
    if(m_selected=="local"){m_local.command(action);return;}
    const auto key=action=="PlayPause"?"canToggle":action=="Next"?"canNext":action=="Previous"?"canPrevious":"";
    if(!*key || !m_track.value(key).toBool())return;send(playerInterface,action,{});
}
void MediaController::requestAction(const QString &action,std::function<void(bool,QString)> reply,std::function<bool()> permitted){
    if(permitted && !permitted()){reply(false,"The media request was cancelled.");return;}
    if(!QStringList{"play","pause","next","previous"}.contains(action)){reply(false,"Unsupported media action.");return;}
    if(m_preview){reply(false,"Media actions are disabled in preview mode.");return;}
    if(m_selected=="local"){
        const auto properties=m_local.track();
        if(!m_local.hasTrack()){reply(false,"Choose local audio first.");return;}
        const bool playing=properties.value("playing").toBool();
        if((action=="pause" && !playing) || (action=="play" && playing)){
            reply(true,action=="pause"?"The local player is already paused.":"The local player is already playing.");return;
        }
        const auto key=action=="next"?"canNext":action=="previous"?"canPrevious":"canToggle";
        if(!properties.value(key).toBool()){reply(false,"The local player does not support that action.");return;}
        if(action=="pause")m_local.pause();
        else {
            int current=-1;for(const auto &entry:m_local.queue())if(entry.toMap().value("current").toBool())current=entry.toMap().value("index").toInt();
            const int next=action=="next"?current+1:action=="previous"?current-1:current;
            if(!m_local.play(next)){reply(false,m_local.status());return;}
        }
        reply(true,"The local player accepted the "+action+" request.");return;
    }
    if(m_selected.isEmpty() || !m_bus.isConnected()){reply(false,"Choose local audio or start an MPRIS-compatible player first.");return;}
    // Read current capabilities even while Music is not visible. The normal
    // page poll may intentionally be idle; an old playback flag cannot turn
    // an explicit Pause request into PlayPause or incorrectly skip Play.
    const auto selected=m_selected;const auto generation=m_generation;
    auto query=QDBusMessage::createMethodCall(selected,playerPath,"org.freedesktop.DBus.Properties","GetAll");query<<QString::fromLatin1(playerInterface);
    auto *probe=new QDBusPendingCallWatcher(m_bus.asyncCall(query,2000),this);
    connect(probe,&QDBusPendingCallWatcher::finished,this,[this,probe,generation,selected,action,permitted,reply=std::move(reply)]{
        QDBusPendingReply<QVariantMap> properties=*probe;probe->deleteLater();
        if(permitted && !permitted()){reply(false,"The media request was cancelled.");return;}
        if(generation!=m_generation || selected!=m_selected){reply(false,"The selected player changed before the action could be sent.");return;}
        if(properties.isError()){reply(false,"The selected player is unavailable: "+properties.error().message());return;}
        const auto values=properties.value();const bool playing=values.value("PlaybackStatus").toString()=="Playing";
        if((action=="pause" && !playing) || (action=="play" && playing)){
            reply(true,action=="pause"?"The selected player is already paused.":"The selected player is already playing.");return;
        }
        const auto capability=action=="play"?"CanPlay":action=="pause"?"CanPause":action=="next"?"CanGoNext":"CanGoPrevious";
        if(!values.value("CanControl").toBool() || !values.value(capability).toBool()){
            reply(false,"The selected player does not support that action.");return;
        }
        const auto method=action=="play"?"Play":action=="pause"?"Pause":action=="next"?"Next":"Previous";
        auto request=QDBusMessage::createMethodCall(selected,playerPath,playerInterface,method);
        auto *watcher=new QDBusPendingCallWatcher(m_bus.asyncCall(request,2000),this);
        connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher,generation,selected,action,permitted,reply]{
            QDBusPendingReply<> result=*watcher;watcher->deleteLater();
            if(permitted && !permitted()){reply(false,"The media request was cancelled; a previously sent action may already have been applied.");return;}
            if(generation!=m_generation || selected!=m_selected){reply(false,"The selected player changed before the action was confirmed.");return;}
            if(result.isError()){reply(false,"The player rejected the request: "+result.error().message());return;}
            poll();reply(true,"The selected player accepted the "+action+" request.");
        });
    });
}
void MediaController::seek(double seconds) {
    if(m_selected=="local"){m_local.seek(seconds);return;}
    if(!m_track.value("canSeek").toBool() || !std::isfinite(seconds))return;
    const auto value=qlonglong(std::clamp(seconds,0.0,m_track["duration"].toDouble())*1000000);
    send(playerInterface,"SetPosition",{QVariant::fromValue(QDBusObjectPath(m_track["trackId"].toString())),QVariant::fromValue(value)});
}
void MediaController::setVolume(double value) {
    if(m_selected=="local"){m_local.setVolume(value);return;}
    if(!m_track.value("hasVolume").toBool() || !std::isfinite(value))return;
    send("org.freedesktop.DBus.Properties","Set",{QString::fromLatin1(playerInterface),"Volume",QVariant::fromValue(QDBusVariant(std::clamp(value,0.0,1.0)))});
}
void MediaController::setPlaybackRate(const QString &player, double rate) {
    if (player != m_selected || m_preview || !std::isfinite(rate) || rate == 0.) return;
    if (player == "local") { m_local.setPlaybackRate(rate); return; }
    const auto supported = [rate](const QVariantMap &track) {
        return track.value("canSetRate").toBool() && rate >= track.value("minimumRate").toDouble()
            && rate <= track.value("maximumRate").toDouble();
    };
    if (!m_connected || !supported(m_track)) return;
    // A podcast may have switched to a fixed-speed stream since the menu
    // opened. Re-read the selected player's bounds before issuing the write.
    const auto generation = m_generation;
    auto request = QDBusMessage::createMethodCall(player, playerPath, "org.freedesktop.DBus.Properties", "GetAll");
    request << QString::fromLatin1(playerInterface);
    auto *watch = new QDBusPendingCallWatcher(m_bus.asyncCall(request, 2000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch, player, rate, generation, supported] {
        QDBusPendingReply<QVariantMap> reply = *watch;
        watch->deleteLater();
        if (generation != m_generation || m_selected != player) return;
        if (!reply.isValid() || !supported(decode(reply.value()))) { poll(); return; }
        send("org.freedesktop.DBus.Properties", "Set", {QString::fromLatin1(playerInterface), "Rate",
                                                       QVariant::fromValue(QDBusVariant(rate))});
    });
}
void MediaController::seekBy(double seconds){if(std::isfinite(seconds))seek(position()+seconds);}

bool MediaController::addLocalFiles(const QStringList &paths){
    const auto before=m_local.queue().size();if(!m_local.add(paths)){m_status=m_local.status();emit changed();return false;}
    if(m_selected!="local" && m_connected && m_track.value("playing").toBool() && m_track.value("canToggle").toBool())command("PlayPause");
    selectPlayer("local");return m_local.play(before<m_local.queue().size()?before:0);
}
void MediaController::raisePlayer(){if(m_selected!="local")send("org.mpris.MediaPlayer2","Raise",{});}
