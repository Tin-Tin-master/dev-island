#include "QuickControls.h"
#include "TestBus.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <QtTest>
#include <cstdio>

class ClipboardFixture : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.klipper.klipper")
public:
    int opens = 0;
public slots:
    void showKlipperPopupMenu() { ++opens; }
};

class PowerFixture : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.Solid.PowerManagement.Actions.BrightnessControl")
public:
    int value = 14;
public slots:
    int brightness() const { return value; }
    int brightnessMax() const { return 20; }
    void setBrightness(int value) { this->value = value; }
};

class WifiFixture : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.NetworkManager")
    Q_PROPERTY(bool WirelessEnabled MEMBER enabled)
public:
    bool enabled = true;
};

class QuickControlsTests : public QObject {
    Q_OBJECT
private slots:
    void readsAndWritesThroughTheDesktopAndOnlyOpensClipboardOnRequest() {
        TestBus bus;
        if (!bus.start() && bus.denied) QSKIP("Runner denies private D-Bus sockets.");
        QVERIFY2(!bus.address.isEmpty(), qPrintable(bus.error));
        qputenv("DBUS_SESSION_BUS_ADDRESS", bus.address.toUtf8());
        qputenv("DBUS_SYSTEM_BUS_ADDRESS", bus.address.toUtf8());
        auto desktop = QDBusConnection::connectToBus(bus.address, "private-quick-fixtures");
        ClipboardFixture clip;
        PowerFixture power;
        WifiFixture wifi;
        QVERIFY(desktop.registerService("org.kde.klipper"));
        QVERIFY(desktop.registerService("org.kde.Solid.PowerManagement"));
        QVERIFY(desktop.registerService("org.freedesktop.NetworkManager"));
        QVERIFY(desktop.registerObject("/klipper", &clip, QDBusConnection::ExportAllSlots));
        QVERIFY(desktop.registerObject("/org/kde/Solid/PowerManagement/Actions/BrightnessControl", &power, QDBusConnection::ExportAllSlots));
        QVERIFY(desktop.registerObject("/org/freedesktop/NetworkManager", &wifi, QDBusConnection::ExportAllProperties));

        QVERIFY(QFile::link(QCoreApplication::applicationFilePath(), bus.directory.filePath("wpctl")));
        qputenv("PATH", bus.directory.path().toUtf8());
        qputenv("ISLAND_TEST_AUDIO", bus.directory.filePath("volume").toUtf8());
        QuickControls controls;
        QCOMPARE(controls.volume(), -1);
        controls.refresh();
        QTRY_VERIFY(!controls.busy());
        QCOMPARE(controls.volume(), 56);
        QCOMPARE(controls.brightness(), 70);
        QCOMPARE(controls.wifi(), 1);
        QCOMPARE(clip.opens, 0);
        controls.setVolume(125);
        QTRY_VERIFY(!controls.busy());
        QCOMPARE(controls.volume(), 100);
        controls.toggleMute();
        QTRY_VERIFY(!controls.busy());
        QVERIFY(controls.muted());
        controls.setBrightness(55);
        QTRY_VERIFY(!controls.busy());
        QCOMPARE(power.value, 11);
        QCOMPARE(controls.brightness(), 55);
        controls.setWifi(false);
        QTRY_VERIFY(!controls.busy());
        QVERIFY(!wifi.enabled);
        QCOMPARE(controls.wifi(), 0);
        controls.showClipboard();
        QTRY_VERIFY(!controls.busy());
        QCOMPARE(clip.opens, 1);
        QVERIFY(controls.status().isEmpty());
        QVERIFY(desktop.unregisterService("org.kde.klipper"));
        controls.showClipboard();
        QTRY_VERIFY(!controls.busy());
        QVERIFY(!controls.status().isEmpty());
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments().mid(1);
    if (!qEnvironmentVariableIsEmpty("ISLAND_TEST_AUDIO") && !args.isEmpty()) {
        QFile state(qEnvironmentVariable("ISLAND_TEST_AUDIO"));
        if (args == QStringList{"get-volume", "@DEFAULT_AUDIO_SINK@"}) {
            const auto text = state.open(QIODevice::ReadOnly) ? state.readAll() : QByteArray("Volume: 0.56");
            std::fwrite(text.constData(), 1, text.size(), stdout);
            return 0;
        }
        if (args == QStringList{"set-volume", "-l", "1", "@DEFAULT_AUDIO_SINK@", "100%"} && state.open(QIODevice::WriteOnly)) {
            state.write("Volume: 1.00");
            return 0;
        }
        if (args == QStringList{"set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"} && state.open(QIODevice::WriteOnly)) {
            state.write("Volume: 1.00 [MUTED]");
            return 0;
        }
        return 1;
    }
    QuickControlsTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "test_quick_controls.moc"
