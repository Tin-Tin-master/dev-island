#include "DesktopActivity.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QSet>
#include <cmath>
#include <utility>

namespace {
constexpr auto upower = "org.freedesktop.UPower";
constexpr auto displayBattery = "/org/freedesktop/UPower/devices/DisplayDevice";
constexpr auto batteryInterface = "org.freedesktop.UPower.Device";
constexpr auto properties = "org.freedesktop.DBus.Properties";
constexpr auto bluez = "org.bluez";
constexpr auto service = "org.kde.plasmashell";
constexpr auto path = "/org/tigran/DevIsland/Activity1";
constexpr auto iface = "org.tigran.DevIsland.Activity1";
}

DesktopActivity::DesktopActivity(QObject *parent, QDBusConnection sessionBus, QDBusConnection systemBus)
    : QObject(parent), m_sessionBus(std::move(sessionBus)), m_systemBus(std::move(systemBus)) {
    m_sessionBus.connect(service, "/org/kde/osdService", "org.kde.osdService",
        "osdProgress", this, SLOT(osdProgress(QString,int,int,QString)));
    m_sessionBus.connect(service, "/org/kde/osdService", "org.kde.osdService",
        "osdText", this, SLOT(osdText(QString,QString)));
}

QVariantList DesktopActivity::snapshot() const { return m_counts; }

void DesktopActivity::publish(bool enabled) {
    if (enabled == m_publishing) return;
    auto bus = m_sessionBus;
    if (enabled) {
        m_publishing = bus.registerObject(path, this, QDBusConnection::ExportScriptableInvokables
                                                      | QDBusConnection::ExportScriptableSignals);
        if (m_publishing) emit countsChanged(m_counts[0].toInt(), m_counts[1].toInt(), m_counts[2].toInt());
    } else {
        emit countsChanged(0, 0, 0);
        bus.unregisterObject(path);
        m_publishing = false;
    }
}

void DesktopActivity::subscribe() {
    if (m_watcher) return;
    auto bus = m_sessionBus;
    bus.connect(service, path, iface, "countsChanged", this, SLOT(receive(int,int,int)));
    m_watcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, &DesktopActivity::fetch);
    fetch();
}

void DesktopActivity::fetch() {
    auto request = QDBusMessage::createMethodCall(service, path, iface, "snapshot");
    request.setAutoStartService(false);
    auto *call = new QDBusPendingCallWatcher(m_sessionBus.asyncCall(request), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call] {
        QDBusPendingReply<QVariantList> reply = *call;
        call->deleteLater();
        const auto values = reply.isValid() ? reply.value() : QVariantList{};
        if (values.size() == 3) receive(values[0].toInt(), values[1].toInt(), values[2].toInt());
        else receive(0, 0, 0);
    });
}

void DesktopActivity::update(int jobs, int progress, int notifications) {
    if (m_counts == QVariantList{jobs, progress, notifications}) return;
    receive(jobs, progress, notifications);
    if (m_publishing) emit countsChanged(jobs, progress, notifications);
}

void DesktopActivity::receive(int jobs, int progress, int notifications) {
    m_counts = {jobs, progress, notifications};
    emit updated();
}

void DesktopActivity::osdProgress(const QString &icon, int value, int maximum, const QString &) {
    if (maximum <= 0 || value < 0 || value > maximum) return;
    if (icon.startsWith("audio-volume-")) {
        if (m_volume != value) {
            m_volume = value;
            emit volumeChanged();
        }
    } else if (icon == "video-display-brightness") {
        emit hardwareEvent("brightness", tr("Էկրան · %1%").arg(value));
    } else if (icon == "input-keyboard-brightness") {
        emit hardwareEvent("brightness", tr("Ստեղնաշար · %1%").arg(value));
    } else if (icon.startsWith("microphone-sensitivity-")) {
        emit hardwareEvent("hardware", tr("Խոսափող · %1%").arg(value));
    }
}

void DesktopActivity::osdText(const QString &icon, const QString &text) {
    if (icon == "audio-volume-muted") {
        osdProgress(icon, 0, 100, {});
        return;
    }
    // Accept the shell's translated hardware readouts only. Other text OSDs
    // include virtual desktop names and application-defined messages.
    static const QSet<QString> hardwareIcons{
        "microphone-sensitivity-muted", "keyboard-layout", "input-touchpad-on", "input-touchpad-off",
        "network-wireless-on", "network-wireless-off", "network-mobile-on", "network-mobile-off",
        "preferences-system-bluetooth", "preferences-system-bluetooth-inactive",
        "system-suspend-inhibited", "system-suspend-uninhibited",
        "input-keyboard-virtual-on", "input-keyboard-virtual-off"
    };
    const auto label = text.simplified().left(160);
    if (label.isEmpty()) return;
    if (hardwareIcons.contains(icon)) emit hardwareEvent("hardware", label);
    else if (icon == "video-display-brightness") emit hardwareEvent("brightness", label);
    else if (icon == "battery-profile-powersave" || icon == "battery-profile-performance" || icon == "speedometer")
        emit hardwareEvent("power", label);
}

void DesktopActivity::setPowerMonitoring(bool enabled) {
    if (enabled == powerMonitoring()) return;
    auto bus = m_systemBus;
    ++m_powerGeneration;
    m_powerState = 0;
    m_lastPercent = -1;
    if (enabled) {
        m_powerWatcher = new QDBusServiceWatcher(upower, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(m_powerWatcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] {
            m_powerState = 0;
            m_lastPercent = -1;
            samplePower();
        });
        bus.connect(upower, displayBattery, properties, "PropertiesChanged", this,
                    SLOT(powerChanged(QString,QVariantMap,QStringList)));
        samplePower();
    } else {
        delete m_powerWatcher;
        m_powerWatcher = nullptr;
        bus.disconnect(upower, displayBattery, properties, "PropertiesChanged", this,
                       SLOT(powerChanged(QString,QVariantMap,QStringList)));
    }
    emit powerMonitoringChanged();
}

void DesktopActivity::powerChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated) {
    if (!powerMonitoring() || interface != batteryInterface) return;
    for (const auto *key : {"State", "Percentage", "IsPresent"}) {
        if (changed.contains(key) || invalidated.contains(key)) {
            samplePower();
            return;
        }
    }
}

void DesktopActivity::samplePower() {
    const auto generation = ++m_powerGeneration;
    auto request = QDBusMessage::createMethodCall(upower, displayBattery, properties, "GetAll");
    request.setAutoStartService(false);
    request << QString::fromLatin1(batteryInterface);
    auto *call = new QDBusPendingCallWatcher(m_systemBus.asyncCall(request, 2000), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call, generation] {
        QDBusPendingReply<QVariantMap> reply = *call;
        call->deleteLater();
        if (generation == m_powerGeneration && reply.isValid()) applyPower(reply.value());
    });
}

void DesktopActivity::applyPower(const QVariantMap &snapshot) {
    bool ok = false;
    const double percentage = snapshot.value("Percentage").toDouble(&ok);
    const int state = snapshot.value("State").toInt();
    if (!ok || !std::isfinite(percentage) || percentage < 0 || percentage > 100 || state <= 0 || state > 6
            || !snapshot.value("IsPresent").toBool()) {
        m_powerState = 0;
        m_lastPercent = -1;
        return;
    }
    const int percent = qRound(percentage);
    // UPower states 2, 3 and 6 mean discharging, empty and pending discharge.
    const auto onBattery = [](int value) { return value == 2 || value == 3 || value == 6; };
    QString label;
    if (m_powerState && m_powerState != state) {
        if (state == 4) label = tr("Լիցքավորված է · %1%");
        else if (state == 1) label = tr("Լիցքավորվում է · %1%");
        else if (onBattery(m_powerState) != onBattery(state))
            label = onBattery(state) ? tr("Մարտկոց · %1%") : tr("Սնուցումը միացված է · %1%");
    }
    if (onBattery(state) && ((m_lastPercent > 20 && percent <= 20) || (m_lastPercent > 10 && percent <= 10)))
        label = tr("Ցածր լիցք · %1%");
    m_powerState = state;
    m_lastPercent = percent;
    if (!label.isEmpty()) emit hardwareEvent("power", label.arg(percent));
}

void DesktopActivity::setHeadphoneMonitoring(bool enabled) {
    if (enabled == m_headphoneMonitoring) return;
    m_headphoneMonitoring = enabled;
    ++m_headphoneGeneration;
    auto bus = m_systemBus;
    const auto slot = SLOT(bluetoothChanged(QString,QVariantMap,QStringList,QDBusMessage));
    if (enabled) bus.connect(bluez, {}, properties, "PropertiesChanged", this, slot);
    else bus.disconnect(bluez, {}, properties, "PropertiesChanged", this, slot);
    emit headphoneMonitoringChanged();
}

void DesktopActivity::bluetoothChanged(const QString &interface, const QVariantMap &changed,
                                      const QStringList &, const QDBusMessage &message) {
    if (!m_headphoneMonitoring) return;
    const bool connection = interface == "org.bluez.Device1" && changed.contains("Connected");
    const int percent = changed.value("Percentage", -1).toInt();
    const bool lowBattery = interface == "org.bluez.Battery1" && (percent == 10 || percent == 20);
    if (!connection && !lowBattery) return;
    // No Bluetooth discovery. Resolve only a device whose connection changed
    // or whose published battery reading reached a warning level.
    const auto generation = m_headphoneGeneration;
    const bool connected = changed.value("Connected").toBool();
    auto request = QDBusMessage::createMethodCall(bluez, message.path(), properties, "GetAll");
    request.setAutoStartService(false);
    request << QStringLiteral("org.bluez.Device1");
    auto *call = new QDBusPendingCallWatcher(m_systemBus.asyncCall(request, 1500), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call, generation, connection, connected, percent] {
        QDBusPendingReply<QVariantMap> reply = *call;
        call->deleteLater();
        if (generation != m_headphoneGeneration || !reply.isValid()) return;
        const auto device = reply.value();
        const auto icon = device.value("Icon").toString();
        if (icon != "audio-headset" && icon != "audio-headphones") return;
        if (device.value("Connected").toBool() != (connection ? connected : true)) return;
        QString name = device.value("Alias").toString().simplified().left(60);
        if (name.isEmpty()) name = tr("Ականջակալ");
        const auto state = !connection ? tr("%1%").arg(percent) : connected ? tr("Միացված է") : tr("Անջատված է");
        emit hardwareEvent("headphones", name + " · " + state);
    });
}
