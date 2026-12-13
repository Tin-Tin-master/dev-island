#include "QuickControls.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QDir>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

namespace {
const QString powerService = QStringLiteral("org.kde.Solid.PowerManagement");
const QString brightnessPath = QStringLiteral("/org/kde/Solid/PowerManagement/Actions/BrightnessControl");
const QString brightnessInterface = QStringLiteral("org.kde.Solid.PowerManagement.Actions.BrightnessControl");
const QString networkService = QStringLiteral("org.freedesktop.NetworkManager");
const QString networkPath = QStringLiteral("/org/freedesktop/NetworkManager");
const QString properties = QStringLiteral("org.freedesktop.DBus.Properties");
const QString bluez = QStringLiteral("org.bluez");
const QString adapterInterface = QStringLiteral("org.bluez.Adapter1");
}

int QuickControls::brightness() const
{
    return m_brightness >= 0 && m_brightnessMax > 0
        ? qRound(100.0 * m_brightness / m_brightnessMax) : -1;
}

void QuickControls::dbus(bool system, const QString &service, const QString &path,
                         const QString &interface, const QString &method, const QVariantList &arguments,
                         Reply reply)
{
    auto message = QDBusMessage::createMethodCall(service, path, interface, method);
    message.setArguments(arguments);
    auto bus = system ? QDBusConnection::systemBus() : QDBusConnection::sessionBus();
    auto *watch = new QDBusPendingCallWatcher(bus.asyncCall(message, 3000), this);
    ++m_requests;
    emit changed();
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch, reply = std::move(reply)] {
        const auto result = watch->reply();
        auto value = result.arguments().value(0);
        if (value.canConvert<QDBusVariant>()) value = value.value<QDBusVariant>().variant();
        watch->deleteLater();
        reply(value, result.type() == QDBusMessage::ReplyMessage);
        finishRequest();
    });
}

void QuickControls::wirePlumber(const QStringList &arguments, Reply reply)
{
    auto *process = new QProcess(this);
    ++m_requests;
    emit changed();
    // A failed start has no finished signal, while a timed-out process may emit both.
    auto finish = [this, process, reply = std::move(reply)](bool ok) {
        if (process->property("completed").toBool()) return;
        process->setProperty("completed", true);
        const auto output = QString::fromUtf8(process->readAllStandardOutput());
        process->deleteLater();
        reply(output, ok);
        finishRequest();
    };
    connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(code == 0 && status == QProcess::NormalExit);
    });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish(false);
    });
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    process->setProcessEnvironment(env);
    process->start("wpctl", arguments);
    QTimer::singleShot(3000, process, [process] { if (process->state() != QProcess::NotRunning) process->kill(); });
}

void QuickControls::finishRequest()
{
    --m_requests;
    if (!busy() && m_refreshAfterChange) {
        m_refreshAfterChange = false;
        refresh();
    }
    emit changed();
}

void QuickControls::refresh()
{
    if (busy()) return;
    wirePlumber({"get-volume", "@DEFAULT_AUDIO_SINK@"}, [this](const QVariant &value, bool ok) {
        static const QRegularExpression level(QStringLiteral(R"(^Volume:\s+([0-9]+(?:\.[0-9]+)?))"));
        const auto output = value.toString();
        const auto match = level.match(output);
        m_volume = ok && match.hasMatch() ? qRound(match.captured(1).toDouble() * 100) : -1;
        m_muted = ok && output.contains("[MUTED]");
    });
    dbus(false, powerService, brightnessPath, brightnessInterface, "brightnessMax", {}, [this](const QVariant &v, bool ok) {
        m_brightnessMax = ok ? v.toInt() : 0;
    });
    dbus(false, powerService, brightnessPath, brightnessInterface, "brightness", {}, [this](const QVariant &v, bool ok) {
        m_brightness = ok ? v.toInt() : -1;
    });
    dbus(true, networkService, networkPath, properties, "Get", {networkService, "WirelessEnabled"},
         [this](const QVariant &v, bool ok) { m_wifi = ok ? int(v.toBool()) : -1; });

    // The kernel and BlueZ use the same controller names. Skip transient LE device directories.
    const auto controllers = QDir("/sys/class/bluetooth").entryList({"hci*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    static const QRegularExpression controller(QStringLiteral("^hci[0-9]+$"));
    m_adapter.clear();
    m_bluetooth = -1;
    for (const auto &name : controllers) {
        if (!controller.match(name).hasMatch()) continue;
        m_adapter = "/org/bluez/" + name;
        dbus(true, bluez, m_adapter, properties, "Get", {adapterInterface, "Powered"},
             [this](const QVariant &v, bool ok) { m_bluetooth = ok ? int(v.toBool()) : -1; });
        break;
    }
}

QuickControls::Reply QuickControls::afterChange(const QString &error)
{
    return [this, error](const QVariant &, bool ok) {
        statusMessage(ok ? QString{} : error);
        m_refreshAfterChange = true;
    };
}

void QuickControls::setVolume(int percent)
{
    if (m_volume < 0) return;
    wirePlumber({"set-volume", "-l", "1", "@DEFAULT_AUDIO_SINK@", QString::number(qBound(0, percent, 100)) + '%'},
                afterChange(tr("Could not change the output volume.")));
}

void QuickControls::toggleMute()
{
    if (m_volume < 0) return;
    wirePlumber({"set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"}, afterChange(tr("Could not change mute.")));
}

void QuickControls::setBrightness(int percent)
{
    if (brightness() < 0) return;
    const int value = qMax(1, qRound(m_brightnessMax * qBound(1, percent, 100) / 100.0));
    dbus(false, powerService, brightnessPath, brightnessInterface, "setBrightness", {value},
         afterChange(tr("PowerDevil could not change the brightness.")));
}

void QuickControls::setWifi(bool on)
{
    if (m_wifi < 0) return;
    dbus(true, networkService, networkPath, properties, "Set",
         {networkService, "WirelessEnabled", QVariant::fromValue(QDBusVariant(on))},
         afterChange(tr("NetworkManager could not change Wi-Fi.")));
}

void QuickControls::setBluetooth(bool on)
{
    if (m_bluetooth < 0) return;
    dbus(true, bluez, m_adapter, properties, "Set", {adapterInterface, "Powered", QVariant::fromValue(QDBusVariant(on))},
         afterChange(tr("BlueZ could not change Bluetooth.")));
}

void QuickControls::statusMessage(QString message)
{
    if (m_status == message) return;
    m_status = std::move(message);
    emit changed();
}

void QuickControls::showClipboard()
{
    dbus(false, "org.kde.klipper", "/klipper", "org.kde.klipper.klipper", "showKlipperPopupMenu", {},
         [this](const QVariant &, bool ok) { statusMessage(ok ? QString{} : tr("The Plasma clipboard service is unavailable.")); });
}

void QuickControls::showLauncher()
{
    statusMessage(QProcess::startDetached("krunner", {}) ? QString{} : tr("KRunner is unavailable."));
}

void QuickControls::showAgenda()
{
    const auto organizer = QStandardPaths::findExecutable("korganizer");
    if (!organizer.isEmpty() && QProcess::startDetached(organizer, {})) {
        statusMessage({});
        return;
    }
    const auto merkuro = QStandardPaths::findExecutable("merkuro-calendar");
    if (!merkuro.isEmpty() && QProcess::startDetached(merkuro, {})) { statusMessage({}); return; }
    if (QProcess::startDetached("plasmawindowed", {"org.kde.plasma.calendar"})) { statusMessage({}); return; }
    statusMessage(tr("Install KOrganizer or Merkuro Calendar to open your agenda."));
}
