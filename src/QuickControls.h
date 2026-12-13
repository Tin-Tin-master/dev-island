#pragma once

#include <QObject>
#include <QVariant>
#include <QStringList>
#include <functional>

class QuickControls final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int volume READ volume NOTIFY changed)
    Q_PROPERTY(bool muted READ muted NOTIFY changed)
    Q_PROPERTY(int brightness READ brightness NOTIFY changed)
    Q_PROPERTY(int wifi READ wifi NOTIFY changed)
    Q_PROPERTY(int bluetooth READ bluetooth NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
public:
    using QObject::QObject;
    int volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    int brightness() const;
    int wifi() const { return m_wifi; }
    int bluetooth() const { return m_bluetooth; }
    QString status() const { return m_status; }
    bool busy() const { return m_requests > 0; }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void setVolume(int percent);
    Q_INVOKABLE void toggleMute();
    Q_INVOKABLE void setBrightness(int percent);
    Q_INVOKABLE void setWifi(bool on);
    Q_INVOKABLE void setBluetooth(bool on);
    Q_INVOKABLE void showClipboard();
    Q_INVOKABLE void showLauncher();
    Q_INVOKABLE void showAgenda();

signals:
    void changed();

private:
    using Reply = std::function<void(const QVariant &, bool)>;
    void dbus(bool system, const QString &service, const QString &path, const QString &interface,
              const QString &method, const QVariantList &arguments, Reply reply);
    void wirePlumber(const QStringList &arguments, Reply reply);
    Reply afterChange(const QString &error);
    void statusMessage(QString message);
    void finishRequest();
    int m_requests = 0;
    int m_volume = -1, m_brightness = -1, m_brightnessMax = 0, m_wifi = -1, m_bluetooth = -1;
    bool m_muted = false, m_refreshAfterChange = false;
    QString m_adapter, m_status;
};
