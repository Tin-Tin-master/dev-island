#pragma once
#include <QObject>
#include <QTimer>
#include <QElapsedTimer>
#include <QVariantList>
#include <QHash>
#include <memory>

class NvidiaSensor;

// Small, bounded Linux snapshots, only while the dashboard is visible.
class SystemMonitor:public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QStringList enabledMetrics READ enabledMetrics WRITE setEnabledMetrics NOTIFY enabledMetricsChanged)
    Q_PROPERTY(QVariantList metrics READ metrics NOTIFY changed)
public:
    explicit SystemMonitor(QObject *parent=nullptr);
    ~SystemMonitor() override;
    bool active()const{return m_timer.isActive();}
    void setActive(bool);
    QStringList enabledMetrics() const { return m_enabledMetrics; }
    void setEnabledMetrics(const QStringList &metrics);
    QVariantList metrics()const{return m_metrics;}
    void setSourceRoot(QString root){m_root=std::move(root);m_lastMs=-1;m_clock.restart();}
    void sampleAt(qint64 milliseconds);
    Q_INVOKABLE void refresh(){sampleAt(m_clock.elapsed());}
signals:
    void changed();
    void activeChanged();
    void enabledMetricsChanged();
private:
    QByteArray read(const QString &)const;
    void metric(QString id,QString name,QString text,double value,bool available);
    void sampleMemory();
    void sampleStorage(double seconds);
    void sampleNetwork(double seconds);
    void sampleBattery();
    void sampleCpu(bool previous);
    void sampleTemperature();
    void sampleGpu();
    std::unique_ptr<NvidiaSensor> m_nvidia;
    quint64 m_cpuTotal = 0, m_cpuIdle = 0;
    QStringList m_enabledMetrics{"memory", "storage", "network", "battery"};
    QString m_root;
    QTimer m_timer;
    QElapsedTimer m_clock;
    QVariantList m_metrics;
    QHash<QString,QVariantList> m_history;
    qint64 m_lastMs=-1;
    quint64 m_rx=0,m_tx=0,m_disk=0;
};
