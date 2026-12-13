#pragma once

#include <QObject>
#include <QDBusServiceWatcher>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QVariantMap>
#include <QVariantList>

// Plasma owns the job/notification models. Export their counts only, so the
// floating window can subscribe without becoming a second notification server.
class DesktopActivity : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.tigran.DevIsland.Activity1")
    Q_PROPERTY(QVariantList counts READ snapshot NOTIFY updated)
    Q_PROPERTY(int volume READ volume NOTIFY volumeChanged)
    Q_PROPERTY(bool powerMonitoring READ powerMonitoring WRITE setPowerMonitoring NOTIFY powerMonitoringChanged)
    Q_PROPERTY(bool headphoneMonitoring READ headphoneMonitoring WRITE setHeadphoneMonitoring NOTIFY headphoneMonitoringChanged)
public:
    explicit DesktopActivity(QObject *parent = nullptr, QDBusConnection sessionBus = QDBusConnection::sessionBus(),
                             QDBusConnection systemBus = QDBusConnection::systemBus());
    Q_INVOKABLE void publish(bool enabled);
    Q_INVOKABLE void subscribe();
    Q_INVOKABLE void update(int jobs, int progress, int notifications);
    Q_SCRIPTABLE Q_INVOKABLE QVariantList snapshot() const;
    int volume() const { return m_volume; }
    bool powerMonitoring() const { return m_powerWatcher != nullptr; }
    void setPowerMonitoring(bool enabled);
    bool headphoneMonitoring() const { return m_headphoneMonitoring; }
    void setHeadphoneMonitoring(bool enabled);
signals:
    Q_SCRIPTABLE void countsChanged(int jobs, int progress, int notifications);
    void volumeChanged();
    void powerMonitoringChanged();
    void headphoneMonitoringChanged();
    void hardwareEvent(QString group, QString label);
    void updated();
private slots:
    void receive(int jobs, int progress, int notifications);
    void osdProgress(const QString &icon, int value, int maximum, const QString &text);
    void osdText(const QString &icon, const QString &text);
    void powerChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);
    void bluetoothChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated,
                          const QDBusMessage &message);
    void samplePower();
    void applyPower(const QVariantMap &properties);
    void fetch();
private:
    QDBusConnection m_sessionBus;
    QDBusConnection m_systemBus;
    QVariantList m_counts{0, 0, 0};
    int m_volume = -1;
    bool m_publishing = false;
    QDBusServiceWatcher *m_watcher = nullptr;
    QDBusServiceWatcher *m_powerWatcher = nullptr;
    quint64 m_powerGeneration = 0;
    int m_powerState = 0;
    int m_lastPercent = -1;
    bool m_headphoneMonitoring = false;
    quint64 m_headphoneGeneration = 0;
};
