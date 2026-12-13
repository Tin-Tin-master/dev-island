#pragma once
#include <QObject>
#include "LocalMusic.h"
#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QVariantList>
#include <QTimer>
#include <QElapsedTimer>
#include <functional>

class MediaController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList players READ players NOTIFY changed)
    Q_PROPERTY(QString selected READ selected NOTIFY changed)
    Q_PROPERTY(QVariantMap track READ track NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(QVariantList localQueue READ localQueue NOTIFY changed)
    Q_PROPERTY(bool compactMonitoring READ compactMonitoring WRITE setCompactMonitoring NOTIFY compactMonitoringChanged)
    Q_PROPERTY(double audioLevel READ audioLevel NOTIFY audioLevelChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
public:
    explicit MediaController(bool preview=false,QObject *parent=nullptr,QDBusConnection bus=QDBusConnection::sessionBus());
    QVariantList players() const { auto p=m_players;p.prepend(QVariantMap{{"service","local"},{"name","Local files"}});return p; }
    QVariantList localQueue()const{return m_local.queue();}
    QString selected() const { return m_selected; }
    QVariantMap track() const { return m_selected=="local"?m_local.track():m_track; }
    QString status() const { return m_selected=="local"?m_local.status():m_status; }
    bool connected() const { return m_selected=="local"?m_local.hasTrack():m_connected; }
    double position() const;
    double audioLevel() const { return m_local.audioLevel(); }
    Q_INVOKABLE void setMeterActive(bool active) { m_local.setMeterActive(active && m_selected == "local"); }
    bool compactMonitoring() const { return m_compactMonitoring; }
    void setCompactMonitoring(bool enabled);
    static QVariantMap decode(const QVariantMap &properties);
    Q_INVOKABLE bool addLocalFiles(const QStringList &paths);
    Q_INVOKABLE bool playLocal(int index){selectPlayer("local");return m_local.play(index);}
    Q_INVOKABLE void removeLocal(int index){m_local.remove(index);}
    Q_INVOKABLE void clearLocal(){m_local.clear();}
    Q_INVOKABLE void raisePlayer();
    Q_INVOKABLE void pauseForService();
    QString localFile()const{return m_local.file();}
    Q_INVOKABLE void setActive(bool active);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void selectPlayer(const QString &service);
    Q_INVOKABLE void command(const QString &action);
    Q_INVOKABLE void seek(double seconds);
    Q_INVOKABLE void seekBy(double seconds);
    Q_INVOKABLE void setVolume(double value);
    Q_INVOKABLE void setPlaybackRate(const QString &player, double rate);
    void requestAction(const QString &action,std::function<void(bool,QString)> reply,std::function<bool()> permitted={});
signals:
    void changed();
    void positionChanged();
    void compactMonitoringChanged();
    void audioLevelChanged();
private slots:
    void propertiesChanged(const QString &,const QVariantMap &,const QStringList &);
    void seeked(qlonglong);
private:
    void poll();
    void resetClock();
    void send(const QString &interface,const QString &method,const QVariantList &arguments);
    LocalMusic m_local;
    QDBusConnection m_bus;
    QDBusServiceWatcher m_watcher;
    QTimer m_eventPoll;
    QTimer m_timer;
    QTimer m_clock;
    QElapsedTimer m_elapsed;
    double m_anchorPosition=0;
    QVariantList m_players;
    QVariantMap m_track;
    QString m_selected,m_status;
    bool m_compactMonitoring=false;
    bool m_active=false,m_preview=false,m_connected=false,m_pollPending=false,m_pollAgain=false;
    quint64 m_generation=0;
    quint64 m_scanGeneration=0;
};
