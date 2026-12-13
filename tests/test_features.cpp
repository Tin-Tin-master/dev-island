#include "ModeState.h"
#include "SystemMonitor.h"
#include "LocalMusic.h"
#include "DesktopActivity.h"
#include <QBuffer>
#include <QImage>
#include "NativeAppSession.h"
#include <QMediaPlayer>
#include <QAudioBufferOutput>
#include <QAudioBuffer>
#include <QAudioFormat>
#include <QCoreApplication>
#include <QEvent>
#include <QDataStream>
#include <QDir>
#include "TerminalSession.h"
#include "TerminalView.h"
#include "MediaController.h"
#include "SpotifyWebPolicy.h"
#include "ServiceWebPolicy.h"
#include "TestBus.h"
#include <QDBusAbstractAdaptor>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSet>
#include <QQuickWindow>
#include <QtTest>
#include <cmath>
#include <thread>

class FakePlayer : public QObject {
    Q_OBJECT
public:
    QDBusConnection bus;
    bool playing=false,next=true,control=true;
    double rate=1., minimumRate=.5, maximumRate=2.; int rateWrites=0;
    int calls=0,playCalls=0,pauseCalls=0;double volume=0.4;qlonglong position=12000000;
    explicit FakePlayer(QDBusConnection connection):bus(connection){}
    QVariantMap metadata() const {return {{"xesam:title","Test song"},{"xesam:artist",QStringList{"Test artist"}},{"mpris:length",qlonglong(180000000)},{"mpris:trackid",QVariant::fromValue(QDBusObjectPath("/track/test"))}};}
    void notify(){auto signal=QDBusMessage::createSignal("/org/mpris/MediaPlayer2","org.freedesktop.DBus.Properties","PropertiesChanged");signal<<QString("org.mpris.MediaPlayer2.Player")<<QVariantMap{}<<QStringList{"PlaybackStatus","Metadata","CanGoNext","Volume","Position"};bus.send(signal);}
};
class FakePlayerAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ playback)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(bool CanControl READ control)
    Q_PROPERTY(bool CanPlay READ yes)
    Q_PROPERTY(bool CanPause READ yes)
    Q_PROPERTY(bool CanGoPrevious READ yes)
    Q_PROPERTY(bool CanGoNext READ next)
    Q_PROPERTY(bool CanSeek READ yes)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(double Volume READ volume WRITE setVolume)
    Q_PROPERTY(double Rate READ rate WRITE setRate)
    Q_PROPERTY(double MinimumRate READ minimumRate)
    Q_PROPERTY(double MaximumRate READ maximumRate)
    FakePlayer *p;
public:
    explicit FakePlayerAdaptor(FakePlayer *player):QDBusAbstractAdaptor(player),p(player){}
    QString playback()const{return p->playing?"Playing":"Paused";}QVariantMap metadata()const{return p->metadata();}
    bool control()const{return p->control;}bool yes()const{return true;}bool next()const{return p->next;}
    qlonglong position()const{return p->position;}double volume()const{return p->volume;}
    double rate() const { return p->rate; }
    double minimumRate() const { return p->minimumRate; }
    double maximumRate() const { return p->maximumRate; }
    void setRate(double rate) { p->rate=rate; ++p->rateWrites; p->notify(); }
    void setVolume(double v){p->volume=v;++p->calls;p->notify();}
public slots:
    void PlayPause(){p->playing=!p->playing;++p->calls;p->notify();}
    void Play(){p->playing=true;++p->calls;++p->playCalls;p->notify();}
    void Pause(){p->playing=false;++p->calls;++p->pauseCalls;p->notify();}
    void Next(){++p->calls;}void Previous(){++p->calls;}
    void SetPosition(const QDBusObjectPath &id,qlonglong position){if(id.path()=="/track/test"){p->position=position;++p->calls;p->notify();auto signal=QDBusMessage::createSignal("/org/mpris/MediaPlayer2","org.mpris.MediaPlayer2.Player","Seeked");signal<<position;p->bus.send(signal);}}
};

class FakeHeadset : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.bluez.Device1")
    Q_PROPERTY(QString Icon MEMBER icon)
    Q_PROPERTY(QString Alias MEMBER alias)
    Q_PROPERTY(bool Connected MEMBER connected)
public:
    QString icon = "audio-headset", alias = "Fixture";
    bool connected = true;
};

class FeatureTests final : public QObject {
    Q_OBJECT
    static bool write(const QString &path,const QByteArray &data){QFile f(path);return f.open(QIODevice::WriteOnly) && f.write(data)==data.size();}
    static void captureAudioFrames(QAudioBufferOutput &output,QObject &scope,int &frames){
        // Buffer signals can arrive from the decoder worker. A per-decode
        // receiver removes pending deliveries before its counter leaves scope.
        QObject::connect(&output,&QAudioBufferOutput::audioBufferReceived,&scope,[&frames](const QAudioBuffer &buffer){frames+=buffer.frameCount();});
    }
private slots:
    void pendingAudioBuffersCannotOutliveTheirDecodeScope(){
        int frames=0;
        QAudioFormat format;format.setSampleRate(48000);format.setChannelCount(1);format.setSampleFormat(QAudioFormat::Int16);
        const QAudioBuffer buffer(17,format);
        QVERIFY(buffer.isValid());
        {
            QAudioBufferOutput output;QObject decodeScope;
            captureAudioFrames(output,decodeScope,frames);
            std::thread producer([&]{output.audioBufferReceived(buffer);});producer.join();
            QCOMPARE(frames,0); // AutoConnection queued the worker's delivery.
        }
        QCoreApplication::sendPostedEvents(nullptr,QEvent::MetaCall);
        QCOMPARE(frames,0); // Closing the decode scope canceled the late buffer.
        {
            QAudioBufferOutput output;QObject decodeScope;
            captureAudioFrames(output,decodeScope,frames);
            std::thread producer([&]{output.audioBufferReceived(buffer);});producer.join();
            QCOMPARE(frames,0);
            QCoreApplication::sendPostedEvents(&decodeScope,QEvent::MetaCall);
            QCOMPARE(frames,17); // Buffers still count normally in a live scope.
        }
    }
    void plasmaHardwareEventsUseRealVolumeAndAllowlistedReadouts() {
        DesktopActivity activity;
        QSignalSpy events(&activity, &DesktopActivity::hardwareEvent);
        QSignalSpy levels(&activity, &DesktopActivity::volumeChanged);
        auto progress = [&](QString icon, int value, int maximum) {
            QVERIFY(QMetaObject::invokeMethod(&activity, "osdProgress", Qt::DirectConnection,
                    Q_ARG(QString, icon), Q_ARG(int, value), Q_ARG(int, maximum), Q_ARG(QString, QString())));
        };
        auto text = [&](QString icon, QString value) {
            QVERIFY(QMetaObject::invokeMethod(&activity, "osdText", Qt::DirectConnection,
                    Q_ARG(QString, icon), Q_ARG(QString, value)));
        };
        progress("audio-volume-high", 124, 150);
        QCOMPARE(activity.volume(), 124);
        text("audio-volume-muted", "Audio Muted");
        QCOMPARE(activity.volume(), 0);
        QCOMPARE(levels.size(), 2);
        progress("video-display-brightness", 63, 100);
        QCOMPARE(events.last(), QVariantList({"brightness", "Էկրան · 63%"}));
        progress("input-keyboard-brightness", 27, 100);
        QCOMPARE(events.last(), QVariantList({"brightness", "Ստեղնաշար · 27%"}));
        text("microphone-sensitivity-muted", "Microphone muted");
        QCOMPARE(events.last(), QVariantList({"hardware", "Microphone muted"}));
        text("battery-profile-performance", "Performance");
        QCOMPARE(events.last(), QVariantList({"power", "Performance"}));
        progress("video-display-brightness", 102, 100);
        text("user-desktop", "Other OSD");
        QCOMPARE(events.size(), 4);
    }
    void aggregateBatteryPeeksOnTransitionsWithoutRepeatingEverySample() {
        DesktopActivity activity;
        QSignalSpy events(&activity, &DesktopActivity::hardwareEvent);
        auto sample = [&](int state, int percentage, bool present=true) {
            const QVariantMap snapshot{{"IsPresent", present}, {"State", state}, {"Percentage", percentage}};
            QVERIFY(QMetaObject::invokeMethod(&activity, "applyPower", Qt::DirectConnection, Q_ARG(QVariantMap, snapshot)));
        };
        sample(2, 65);
        sample(2, 64);
        QVERIFY(events.isEmpty());
        sample(1, 64);
        QCOMPARE(events.last(), QVariantList({"power", "Լիցքավորվում է · 64%"}));
        sample(4, 100);
        QCOMPARE(events.last(), QVariantList({"power", "Լիցքավորված է · 100%"}));
        sample(2, 99);
        QCOMPARE(events.last(), QVariantList({"power", "Մարտկոց · 99%"}));
        sample(2, 19);
        QCOMPARE(events.last(), QVariantList({"power", "Ցածր լիցք · 19%"}));
        sample(2, 18);
        sample(2, 10);
        QCOMPARE(events.last(), QVariantList({"power", "Ցածր լիցք · 10%"}));
        sample(2, 9, false);
        sample(2, 9);
        QCOMPARE(events.size(), 5);
    }
    void bluetoothDeviceSignalsAreScopedToHeadphonesAndCanBeDisabled() {
        TestBus bus;
        if (!bus.start()) {
            if (bus.denied) QSKIP("Private D-Bus sockets unavailable in this sandbox.");
            QFAIL(qPrintable(bus.error));
        }
        auto server = QDBusConnection::connectToBus(bus.address, "island-headset-server");
        auto client = QDBusConnection::connectToBus(bus.address, "island-headset-client");
        FakeHeadset headset;
        const QString path = "/org/bluez/hci0/dev_test";
        QVERIFY(server.registerService("org.bluez"));
        QVERIFY(server.registerObject(path, &headset, QDBusConnection::ExportAllProperties));
        DesktopActivity activity(nullptr, client, client);
        QSignalSpy events(&activity, &DesktopActivity::hardwareEvent);
        activity.setHeadphoneMonitoring(true);
        auto send = [&](QString interface, QVariantMap changes) {
            auto signal = QDBusMessage::createSignal(path, "org.freedesktop.DBus.Properties", "PropertiesChanged");
            signal << interface << changes << QStringList{};
            QVERIFY(server.send(signal));
        };
        send("org.bluez.Device1", {{"Connected", true}});
        QTRY_COMPARE(events.size(), 1);
        QCOMPARE(events.last(), QVariantList({"headphones", "Fixture · Միացված է"}));
        send("org.bluez.Battery1", {{"Percentage", 10}});
        QTRY_COMPARE(events.size(), 2);
        QCOMPARE(events.last(), QVariantList({"headphones", "Fixture · 10%"}));
        headset.connected = false;
        send("org.bluez.Device1", {{"Connected", false}});
        QTRY_COMPARE(events.size(), 3);
        QCOMPARE(events.last(), QVariantList({"headphones", "Fixture · Անջատված է"}));
        headset.icon = "input-mouse";
        headset.connected = true;
        send("org.bluez.Device1", {{"Connected", true}});
        QTest::qWait(100);
        QCOMPARE(events.size(), 3);
        activity.setHeadphoneMonitoring(false);
        headset.icon = "audio-headphones";
        send("org.bluez.Device1", {{"Connected", true}});
        QTest::qWait(100);
        QCOMPARE(events.size(), 3);
        server.unregisterService("org.bluez");
    }
    void localLevelMeterFollowsDecodedAudioAndStopsWhenHidden() {
        QTemporaryDir dir;
        const auto path = dir.filePath("Waveform.wav");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QDataStream wav(&file);
        wav.setByteOrder(QDataStream::LittleEndian);
        wav.writeRawData("RIFF", 4);
        wav << quint32(32036);
        wav.writeRawData("WAVEfmt ", 8);
        wav << quint32(16) << quint16(1) << quint16(1) << quint32(8000) << quint32(16000) << quint16(2) << quint16(16);
        wav.writeRawData("data", 4);
        wav << quint32(32000);
        for (int i = 0; i < 16000; ++i) wav << qint16(i % 16 < 8 ? 8192 : -8192);
        file.close();
        LocalMusic local;
        QVERIFY(local.add({path}));
        QVERIFY(local.play(0));
        local.setVolume(0);
        QVERIFY(local.track().value("canSetRate").toBool());
        local.setPlaybackRate(1.5);
        QTRY_COMPARE(local.track().value("rate").toDouble(), 1.5);
        local.setPlaybackRate(3.);
        QCOMPARE(local.track().value("rate").toDouble(), 1.5);
        local.setPlaybackRate(1.);
        QCOMPARE(local.audioLevel(), 0.);
        local.setMeterActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(local.audioLevel() >= .24 && local.audioLevel() < .26, 5000);
        local.setMeterActive(false);
        QCOMPARE(local.audioLevel(), 0.);
        QSignalSpy updates(&local, &LocalMusic::audioLevelChanged);
        QTest::qWait(180);
        QVERIFY(updates.isEmpty());
        local.clear();
    }
    void localEmbeddedMp3CoverFollowsTrackAndIsReleasedWithQueue() {
        const auto fixture = QFINDTESTDATA("fixtures/silence.mp3");
        QFile audio(fixture);
        QVERIFY(audio.open(QIODevice::ReadOnly));
        QImage artwork(500, 350, QImage::Format_RGB32);
        artwork.fill(Qt::green);
        QBuffer png;
        QVERIFY(png.open(QIODevice::WriteOnly));
        QVERIFY(artwork.save(&png, "PNG"));
        // ID3v2.3 APIC, PNG front cover with a Latin-1 empty description.
        QByteArray apic(1, '\0');
        apic += QByteArrayLiteral("image/png\0\x03\0") + png.data();
        QByteArray frame("APIC");
        QDataStream frameHeader(&frame, QIODevice::Append);
        frameHeader << quint32(apic.size()) << quint16(0);
        frame += apic;
        QByteArray tag = QByteArrayLiteral("ID3\x03\0\0");
        for (int shift : {21, 14, 7, 0}) tag.append(char((frame.size() >> shift) & 127));
        QTemporaryDir directory;
        const auto embedded = directory.filePath("Embedded.mp3");
        QVERIFY(write(embedded, tag + frame + audio.readAll()));
        LocalMusic local;
        QVERIFY(local.add({embedded}));
        QVERIFY(local.play(0));
        QTRY_VERIFY_WITH_TIMEOUT(!local.track()["artUrl"].toString().isEmpty(), 5000);
        const auto file = QUrl(local.track()["artUrl"].toString()).toLocalFile();
        const QImage result(file);
        QCOMPARE(result.size(), QSize(320, 224));
        QCOMPARE(result.pixelColor(80, 80), QColor(Qt::green));
        QVERIFY(local.add({fixture}));
        QVERIFY(local.play(1));
        QTRY_VERIFY(local.track()["artUrl"].toString().isEmpty());
        QVERIFY(!QFileInfo::exists(file));
    }
    void systemGraphsUseRealSnapshotsAndKeepBoundedHistory(){
        QTemporaryDir dir;QVERIFY(QDir().mkpath(dir.filePath("proc/net")));QVERIFY(QDir().mkpath(dir.filePath("sys/class/power_supply/BAT0")));
        QVERIFY(write(dir.filePath("proc/meminfo"),"MemTotal: 1000 kB\nMemAvailable: 250 kB\n"));
        QVERIFY(write(dir.filePath("proc/net/dev"),"eth0: 1000 0 0 0 0 0 0 0 1000 0 0 0 0 0 0 0\n"));
        QVERIFY(write(dir.filePath("proc/diskstats"),"259 0 nvme0n1 0 0 1000 0 0 0 1000 0 0\n"));
        QVERIFY(write(dir.filePath("sys/class/power_supply/BAT0/type"),"Battery\n"));QVERIFY(write(dir.filePath("sys/class/power_supply/BAT0/capacity"),"80\n"));QVERIFY(write(dir.filePath("sys/class/power_supply/BAT0/status"),"Charging\n"));
        SystemMonitor monitor;monitor.setSourceRoot(dir.path());monitor.sampleAt(0);QCOMPARE(monitor.metrics().size(),4);QCOMPARE(monitor.metrics()[0].toMap()["value"].toDouble(),.75);QVERIFY(monitor.metrics()[3].toMap()["text"].toString().contains("80%"));
        QVERIFY(write(dir.filePath("proc/net/dev"),"eth0: 2024 0 0 0 0 0 0 0 1512 0 0 0 0 0 0 0\n"));monitor.sampleAt(1000);QCOMPARE(monitor.metrics()[2].toMap()["value"].toDouble(),1536.);
        for(int i=2;i<80;++i)monitor.sampleAt(i*1000);QCOMPARE(monitor.metrics()[0].toMap()["history"].toList().size(),60);
        monitor.setActive(true);QVERIFY(monitor.active());monitor.setActive(false);QVERIFY(!monitor.active());QSignalSpy idle(&monitor,&SystemMonitor::changed);QTest::qWait(100);QCOMPARE(idle.size(),0);
    }
    void optionalCpuGpuAndTemperatureSampleOnlyTheirVisibleSources() {
        QTemporaryDir directory;
        for (const auto path : {"proc", "sys/class/thermal/thermal_zone0", "sys/class/drm/card0/device/power"}) {
            QVERIFY(QDir().mkpath(directory.filePath(path)));
        }
        QVERIFY(write(directory.filePath("proc/stat"), "cpu 100 0 20 800 80 0 0 0 20 0\n"));
        QVERIFY(write(directory.filePath("sys/class/thermal/thermal_zone0/type"), "x86_pkg_temp\n"));
        QVERIFY(write(directory.filePath("sys/class/thermal/thermal_zone0/temp"), "43500\n"));
        QVERIFY(write(directory.filePath("sys/class/drm/card0/device/gpu_busy_percent"), "28\n"));
        SystemMonitor monitor;
        monitor.setSourceRoot(directory.path());
        monitor.setEnabledMetrics({"cpu", "gpu", "temperature"});
        monitor.sampleAt(0);
        QVERIFY(write(directory.filePath("proc/stat"), "cpu 135 0 25 850 90 0 0 0 30 0\n"));
        monitor.sampleAt(1000);
        QCOMPARE(monitor.metrics().size(), 3);
        QCOMPARE(monitor.metrics()[0].toMap()["text"].toString(), "40%");
        QCOMPARE(monitor.metrics()[1].toMap()["text"].toString(), QString::fromUtf8("44 °C"));
        QCOMPARE(monitor.metrics()[2].toMap()["text"].toString(), "28%");
        QVERIFY(write(directory.filePath("sys/class/drm/card0/device/power/runtime_status"), "suspended\n"));
        monitor.setEnabledMetrics({"gpu"});
        monitor.sampleAt(2000);
        QCOMPARE(monitor.metrics().size(), 1);
        QCOMPARE(monitor.metrics().first().toMap()["text"].toString(), "Asleep");
    }
    void localQueueRejectsRemoteSourcesAndPreservesValidTracks(){
        QTemporaryDir dir;const auto one=dir.filePath("One.wav"),two=dir.filePath("Two.mp3");QVERIFY(write(one,"RIFF fixture"));QVERIFY(write(two,"ID3 fixture"));
        LocalMusic local(true);QVERIFY(local.add({one,two}));QVERIFY(local.play(0));QCOMPARE(local.queue().size(),2);QCOMPARE(local.track()["title"].toString(),QString("One"));
        QVERIFY(!local.add({one,"https://example.com/private.mp3"}));QCOMPARE(local.queue().size(),2);QVERIFY(!local.add({"file://other-host/file.mp3"}));QCOMPARE(local.file(),one);
        local.remove(0);QVERIFY(!local.hasTrack());QCOMPARE(local.queue().size(),1);QVERIFY(local.play(0));QCOMPARE(local.track()["title"].toString(),QString("Two"));local.clear();QVERIFY(local.queue().isEmpty());
    }
    void localAudioRemainsUsableWithoutSessionDBus(){
        QTemporaryDir dir;const auto file=dir.filePath("Solo.wav");QVERIFY(write(file,"RIFF fixture"));
        MediaController media(true,nullptr,QDBusConnection("no-session-fixture"));QVERIFY(media.addLocalFiles({file}));QCOMPARE(media.selected(),QString("local"));media.refresh();QVERIFY(media.connected());QCOMPARE(media.track()["title"].toString(),QString("Solo"));QCOMPARE(media.localQueue().size(),1);QCOMPARE(media.players().first().toMap()["service"].toString(),QString("local"));media.clearLocal();QVERIFY(!media.connected());
    }
    void localNextReportsADeletedQueuedTrackWithoutFalseCompletion(){
        QTemporaryDir dir;const auto fixture=QFINDTESTDATA("fixtures/silence.mp3");QVERIFY(!fixture.isEmpty());
        const auto one=dir.filePath("One.mp3"),two=dir.filePath("Two.mp3");QVERIFY(QFile::copy(fixture,one));QVERIFY(QFile::copy(fixture,two));
        MediaController media(false,nullptr,QDBusConnection("no-session-next-fixture"));QVERIFY(media.addLocalFiles({one,two}));QCOMPARE(media.localFile(),one);
        QVERIFY(QFile::remove(two));bool accepted=true;QString detail;int replies=0;
        media.requestAction("next",[&](bool ok,QString message){accepted=ok;detail=message;++replies;});
        QCOMPARE(replies,1);QVERIFY(!accepted);QVERIFY(detail.contains("no longer available"));QCOMPARE(media.localFile(),one);
        QVERIFY(QFile::copy(fixture,two));QVERIFY(media.playLocal(1));QCOMPARE(media.localFile(),two);QVERIFY(QFile::remove(one));
        media.requestAction("previous",[&](bool ok,QString message){accepted=ok;detail=message;++replies;});
        QCOMPARE(replies,2);QVERIFY(!accepted);QVERIFY(detail.contains("no longer available"));QCOMPARE(media.localFile(),two);media.clearLocal();
    }
    void multimediaDecodesLocalAudioWithoutOpeningAnExternalPlayer(){
        QTemporaryDir dir;const auto path=dir.filePath("silent.wav");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QDataStream wav(&file);wav.setByteOrder(QDataStream::LittleEndian);
        wav.writeRawData("RIFF",4);wav<<quint32(96036);wav.writeRawData("WAVEfmt ",8);wav<<quint32(16)<<quint16(1)<<quint16(1)<<quint32(48000)<<quint32(96000)<<quint16(2)<<quint16(16);wav.writeRawData("data",4);wav<<quint32(96000);const QByteArray pcm(96000,0);wav.writeRawData(pcm.constData(),pcm.size());file.close();
        // Destroy the player before its attached output; keep the counter
        // alive until the local callback receiver and output have been retired.
        int frames=0;QAudioBufferOutput output;QObject decodeScope;QMediaPlayer player;
        player.setAudioBufferOutput(&output);captureAudioFrames(output,decodeScope,frames);
        player.setSource(QUrl::fromLocalFile(path));player.play();QTRY_VERIFY_WITH_TIMEOUT(player.error()!=QMediaPlayer::NoError || frames>0,5000);QVERIFY2(player.error()==QMediaPlayer::NoError,qPrintable(player.errorString()));QVERIFY(frames>0);QCOMPARE(player.duration(),qint64(1000));player.stop();player.setAudioBufferOutput(nullptr);
    }
    void multimediaDecodesAnActualMp3Fixture(){
        const auto path=QFINDTESTDATA("fixtures/silence.mp3");QVERIFY(!path.isEmpty());
        int frames=0;QAudioBufferOutput output;QObject decodeScope;QMediaPlayer player;
        player.setAudioBufferOutput(&output);captureAudioFrames(output,decodeScope,frames);
        player.setSource(QUrl::fromLocalFile(path));player.play();QTRY_VERIFY_WITH_TIMEOUT(player.error()!=QMediaPlayer::NoError || frames>0,5000);QVERIFY2(player.error()==QMediaPlayer::NoError,qPrintable(player.errorString()));QVERIFY(frames>0);QVERIFY(player.duration()>0);player.stop();player.setAudioBufferOutput(nullptr);
    }
    void streamingServicesUseExplicitSecureOrigins(){
        for(const auto &service:{QString("youtube"),QString("youtube-music"),QString("soundcloud"),QString("bandcamp")}){
            ServiceWebPolicy policy(service);QVERIFY(policy.home().isValid());QVERIFY(policy.allowedNavigation(policy.home()));QVERIFY(NativeAppSession::validWebService(service));
            for(const auto *bad:{"http://www.youtube.com/","https://www.youtube.com.evil.invalid/","https://user@www.youtube.com/","https://www.youtube.com:8443/","file:///tmp/video.mp4","javascript:alert(1)"})QVERIFY(!policy.allowedNavigation(QUrl(bad)));
        }
        ServiceWebPolicy youtube("youtube");QVERIFY(youtube.allowedNavigation(QUrl("https://www.youtube.com/watch?v=fixture")));QVERIFY(youtube.allowedNavigation(QUrl("https://youtu.be/fixture")));
    }
    void youtubeAccountFlowUsesPreciseOriginsAndAnOwnedPersistentProfile() {
        ServiceWebPolicy youtube("youtube"),music("youtube-music"),telegram("telegram"),preview("youtube",true);
        for(auto *policy:{&youtube,&music}){
            for(const auto *url:{"https://accounts.google.com/ServiceLogin?service=youtube","https://accounts.google.com/v3/signin/identifier","https://consent.google.com/m","https://www.google.com/accounts/CheckCookie?continue=https://www.youtube.com/"}){
                QVERIFY2(policy->allowedNavigation(QUrl(url)),url);QVERIFY(policy->isAccountNavigation(QUrl(url)));
            }
            for(const auto *url:{"http://accounts.google.com/","https://accounts.google.com.evil.invalid/","https://evil.accounts.google.com/","https://name@accounts.google.com/","https://accounts.google.com:8443/","https://www.google.com/search?q=fixture","https://drive.google.com/"}){
                QVERIFY2(!policy->allowedNavigation(QUrl(url)),url);QVERIFY(!policy->isAccountNavigation(QUrl(url)));
            }
            QVERIFY(policy->persistentProfile());QVERIFY(!policy->profileStorageName().isEmpty());
            QVERIFY(QDir::isAbsolutePath(policy->profileStoragePath()));
            QVERIFY(policy->profileStoragePath().endsWith("/web-profiles/"+policy->service()));
            QSignalSpy browser(policy,&ServiceWebPolicy::externalLinkRequested);
            policy->openInBrowser();QCOMPARE(browser.size(),1);QCOMPARE(browser.first().first().toUrl(),policy->home());
        }
        QVERIFY(youtube.profileStoragePath()!=music.profileStoragePath());
        QVERIFY(!telegram.allowedNavigation(QUrl("https://accounts.google.com/ServiceLogin")));
        QVERIFY(telegram.persistentProfile());
        QVERIFY(!preview.persistentProfile());QVERIFY(preview.profileStorageName().isEmpty());QVERIFY(preview.profileStoragePath().isEmpty());
    }
    void recognizedServiceAccountsPersistWithoutSharingProfilesOrPersistingPreview() {
        QSet<QString> paths,names;
        for(const auto *service:{"youtube","youtube-music","soundcloud","bandcamp","telegram","notion","chatgpt","openrouter","codex-web","claude-code-web"}){
            ServiceWebPolicy policy(service),reopened(service),preview(service,true);
            QVERIFY2(policy.persistentProfile(),service);QVERIFY(policy.allowedNavigation(policy.home()));
            const auto path=policy.profileStoragePath(),name=policy.profileStorageName();
            QVERIFY(QDir::isAbsolutePath(path));QVERIFY(path.endsWith("/web-profiles/"+QString(service)));
            QVERIFY(!paths.contains(path));QVERIFY(!names.contains(name));paths.insert(path);names.insert(name);
            QCOMPARE(reopened.profileStoragePath(),path);QCOMPARE(reopened.profileStorageName(),name);
            QVERIFY(!preview.persistentProfile());QVERIFY(preview.profileStoragePath().isEmpty());QVERIFY(preview.profileStorageName().isEmpty());
        }
        for(const auto *service:{"","unknown","../notion","youtube/../../foreign"}){
            ServiceWebPolicy invalid(service);QVERIFY(!invalid.persistentProfile());QVERIFY(invalid.profileStoragePath().isEmpty());QVERIFY(invalid.profileStorageName().isEmpty());
        }
    }
    void lastPanelSurvivesRestartWithoutChangingLegacyModeSchema() {
        QTemporaryDir dir;const auto path=dir.filePath("mode.json");ModeState first(path);
        QCOMPARE(first.lastPanelId(),0);QVERIFY(first.select("panel",49));QVERIFY(first.select("floating"));
        ModeState loaded(path);QCOMPARE(loaded.mode(),QString("floating"));QCOMPARE(loaded.panelId(),0);QCOMPARE(loaded.lastPanelId(),49);
        QFile current(path);QVERIFY(current.open(QIODevice::ReadOnly));const auto object=QJsonDocument::fromJson(current.readAll()).object();QCOMPARE(object.size(),4);QVERIFY(!object.contains("lastPanelId"));
        QVERIFY(loaded.select("panel",61));QVERIFY(loaded.select("floating"));ModeState changed(path);QCOMPARE(changed.lastPanelId(),61);
        const auto remembered=path+".last-panel.json";QVERIFY(write(remembered,"broken-history"));QVERIFY(changed.select("panel",49));QVERIFY(changed.select("floating"));QFile broken(remembered);QVERIFY(broken.open(QIODevice::ReadOnly));QCOMPARE(broken.readAll(),QByteArray("broken-history"));
        broken.close();QVERIFY(QFile::remove(remembered));const auto foreign=dir.filePath("foreign");QVERIFY(write(foreign,"preserved"));QVERIFY(QFile::link(foreign,remembered));QVERIFY(changed.select("panel",49));QVERIFY(QFileInfo(remembered).isSymLink());QFile target(foreign);QVERIFY(target.open(QIODevice::ReadOnly));QCOMPARE(target.readAll(),QByteArray("preserved"));
    }
    void spotifyWebNavigationStaysOnSpotifyAndNeverForwardsSessionUrls() {
        SpotifyWebPolicy policy;
        for(const auto *url:{"about:blank","https://open.spotify.com/track/fixture","https://accounts.spotify.com/en/login?redirect=fixture","https://www.spotify.com/signup/","https://challenge.spotify.com/"})QVERIFY2(policy.allowedNavigation(QUrl(url)),url);
        for(const auto *url:{"http://open.spotify.com/","https://spotify.com.evil.invalid/","https://evilspotify.com/","https://user@open.spotify.com/","https://open.spotify.com:8443/","file:///etc/passwd","javascript:alert(1)","data:text/html,test","spotify:track:fixture","https://accounts.google.com/"})QVERIFY2(!policy.allowedNavigation(QUrl(url)),url);
        QCOMPARE(policy.origin(QUrl("https://accounts.spotify.com/login?code=private#token")),QString("https://accounts.spotify.com"));
        QSignalSpy external(&policy,&SpotifyWebPolicy::externalLinkRequested);policy.openInBrowser();QCOMPARE(external.size(),1);QCOMPARE(external.first().first().toUrl(),QUrl("https://open.spotify.com/"));
        SpotifyWebPolicy preview(true);QSignalSpy refused(&preview,&SpotifyWebPolicy::externalLinkRequested);preview.openInBrowser();QCOMPARE(refused.size(),0);
        QVERIFY(policy.persistentProfile());QVERIFY(QDir::isAbsolutePath(policy.profileStoragePath()));QVERIFY(policy.profileStoragePath().endsWith("/web-profiles/spotify-web"));
        QCOMPARE(policy.profileStorageName(),QString("island-spotify-web"));
        SpotifyWebPolicy reopened;QCOMPARE(reopened.profileStoragePath(),policy.profileStoragePath());QCOMPARE(reopened.profileStorageName(),policy.profileStorageName());
        ServiceWebPolicy youtube("youtube"),notion("notion");QVERIFY(policy.profileStoragePath()!=youtube.profileStoragePath());QVERIFY(policy.profileStoragePath()!=notion.profileStoragePath());
        QVERIFY(!preview.persistentProfile());QVERIFY(preview.profileStoragePath().isEmpty());QVERIFY(preview.profileStorageName().isEmpty());
    }
    void embeddedServicesKeepTheirOwnOriginsAndExplicitExternalLinks() {
        ServiceWebPolicy telegram("telegram"),notion("notion");
        QCOMPARE(telegram.home(),QUrl("https://web.telegram.org/a/"));
        QCOMPARE(notion.home(),QUrl("https://www.notion.so/login"));
        QVERIFY(telegram.allowedNavigation(QUrl("https://web.telegram.org/k/")));
        for(const auto *url:{"https://www.notion.so/workspace","https://app.notion.com/login","https://example.notion.site/page"})QVERIFY(notion.allowedNavigation(QUrl(url)));
        for(auto *policy:{&telegram,&notion}) {
            for(const auto *url:{"https://eviltelegram.org/","https://notion.so.evil.invalid/","http://web.telegram.org/","file:///etc/passwd","javascript:alert(1)","https://user@www.notion.so/","https://www.notion.so:8080/"})QVERIFY(!policy->allowedNavigation(QUrl(url)));
            QSignalSpy external(policy,&ServiceWebPolicy::externalLinkRequested);
            policy->openExternal(QUrl("javascript:alert(1)"));QCOMPARE(external.size(),0);
            policy->openExternal(QUrl("https://example.org/page"));QCOMPARE(external.size(),1);
        }
        QVERIFY(!telegram.allowedNavigation(notion.home()));QVERIFY(!notion.allowedNavigation(telegram.home()));
        QCOMPARE(notion.origin(QUrl("https://app.notion.com/login?code=private#token")),QString("https://app.notion.com"));
        ServiceWebPolicy preview("telegram",true);QSignalSpy denied(&preview,&ServiceWebPolicy::externalLinkRequested);preview.openInBrowser();preview.openExternal(QUrl("https://example.org/"));QCOMPARE(denied.size(),0);
    }
    void modeSelectionIsExclusiveLiveAndGuarded() {
        QTemporaryDir dir;const auto path=dir.filePath("mode.json");ModeState first(path),second(path);
        QCOMPARE(first.mode(),"floating");QVERIFY(!QFileInfo::exists(path));const auto initial=first.revision();
        QVERIFY(second.select("floating"));QVERIFY(!first.select("panel",49,initial,true));
        QVERIFY(first.select("panel",49));QTRY_COMPARE(second.mode(),"panel");QCOMPARE(second.panelId(),49);
        QVERIFY(second.select("floating"));QTRY_COMPARE(first.mode(),"floating");
        QVERIFY(!first.select("panel",49,initial,true));QCOMPARE(first.mode(),"floating");
        QVERIFY(!first.select("panel",0));QVERIFY(!first.select("both",49));
        QLockFile lock(path+".lock");QVERIFY(lock.tryLock(0));QVERIFY(!first.select("panel",49));lock.unlock();
        QVERIFY(first.select("panel",49));QVERIFY(write(path,"broken-mode"));QVERIFY(!first.reload());QCOMPARE(first.mode(),"panel");QVERIFY(!first.select("floating"));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),QByteArray("broken-mode"));
    }
    void terminalParsesUnicodeAnsiCursorAndAlternateScreen() {
        TerminalSession terminal(true);terminal.resize(6,40);
        const auto bytes=QString::fromUtf8("hello \x1b[31mRED\x1b[0m\r\nՀայերեն").toUtf8();
        for(char byte:bytes)terminal.feed(QByteArray(1,byte));
        QVERIFY(terminal.plainText().contains("hello RED"));QVERIFY(terminal.plainText().contains(QString::fromUtf8("Հայերեն")));
        const auto red=terminal.color(terminal.cell(0,6).fg);QVERIFY(red.red()>red.green());
        terminal.feed("\x1b[?1049hALT\x1b[?1049l");QVERIFY(terminal.plainText().contains("hello RED"));QVERIFY(!terminal.plainText().contains("ALT"));
        terminal.feed("\x1b[2J\x1b[HNEW");QVERIFY(terminal.plainText().startsWith("NEW"));
        QSignalSpy updates(&terminal,&TerminalSession::screenChanged);
        terminal.feed(QByteArray("line\r\n").repeated(2200));QVERIFY(terminal.historySize()<=2000);QVERIFY(terminal.historySize()>1000);QVERIFY(updates.size()<=4);
        terminal.feed("\x1b[3J");QCOMPARE(terminal.historySize(),0);
    }
    void embeddedPtyHasRealTtyPersistentCwdResizeAndInterrupt() {
        QTemporaryDir dir;const auto folder=dir.filePath("project folder");QVERIFY(QDir().mkdir(folder));
        TerminalSession terminal;terminal.setHelperExecutable(QStringLiteral(ISLAND_TEST_PTY));terminal.resize(12,80);
        QVERIFY(terminal.start(folder,"/bin/sh"));QTRY_VERIFY(terminal.running());
        terminal.paste("test -t 0 && test -t 1 && printf 'REAL_TTY_OK\\n'; pwd\n");
        QTRY_VERIFY_WITH_TIMEOUT(terminal.plainText().contains("REAL_TTY_OK\n"),5000);QTRY_VERIFY(terminal.plainText().contains(folder));
        terminal.paste("mkdir sub; cd sub\npwd\n");QTRY_VERIFY(terminal.plainText().contains(folder+"/sub"));
        terminal.resize(14,77);terminal.paste("stty size\n");QTRY_VERIFY(terminal.plainText().contains("14 77"));
        terminal.paste("sleep 10\n");QTest::qWait(100);terminal.key(Qt::Key_C,{},Qt::ControlModifier);
        terminal.paste("printf 'AFTER_INTERRUPT\\n'\n");QTRY_VERIFY(terminal.plainText().contains("AFTER_INTERRUPT\n"));
        terminal.paste("stty -echo; cat >/dev/null\n");QTest::qWait(80);terminal.paste(QString(60000,'x')+"\n");QTest::qWait(50);
        terminal.key(Qt::Key_C,{},Qt::ControlModifier);QTest::qWait(40);terminal.paste("stty echo; printf 'PASTE_RECOVERED\\n'\n");
        QTRY_VERIFY_WITH_TIMEOUT(terminal.plainText().contains("PASTE_RECOVERED\n"),4000);
        terminal.stop();QTRY_VERIFY_WITH_TIMEOUT(!terminal.running(),2500);
    }
    void terminalViewRoutesKeyboardAndSurvivesViewRecreation() {
        QTemporaryDir dir;TerminalSession terminal;terminal.setHelperExecutable(QStringLiteral(ISLAND_TEST_PTY));
        QQuickWindow window;window.resize(640,280);auto *view=new TerminalView(window.contentItem());view->setWidth(630);view->setHeight(260);view->setSession(&terminal);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));view->forceActiveFocus();QVERIFY(terminal.start(dir.path(),"/bin/sh"));
        QTRY_VERIFY(terminal.running());terminal.paste("printf 'KEY_ROUTE_OK\\n'");QTest::keyClick(&window,Qt::Key_Return);
        QTRY_VERIFY(terminal.plainText().contains("KEY_ROUTE_OK\n"));delete view;QVERIFY(terminal.running());
        auto *again=new TerminalView(window.contentItem());again->setWidth(630);again->setHeight(260);again->setSession(&terminal);QVERIFY(terminal.plainText().contains("KEY_ROUTE_OK"));
        QQuickItem other(window.contentItem());other.setActiveFocusOnTab(true);other.forceActiveFocus();QVERIFY(!again->hasActiveFocus());
        QSignalSpy activation(again,&TerminalView::activationRequested);QTest::mouseClick(&window,Qt::LeftButton,Qt::NoModifier,QPoint(45,45));QCOMPARE(activation.size(),1);QTRY_VERIFY(again->hasActiveFocus());
        terminal.paste("printf 'REFOCUSED_TTY\\n'");QTest::keyClick(&window,Qt::Key_Return);QTRY_VERIFY(terminal.plainText().contains("REFOCUSED_TTY\n"));
        terminal.stop();QTRY_VERIFY(!terminal.running());
        TerminalSession preview(true);preview.setHelperExecutable(QStringLiteral(ISLAND_TEST_PTY));QVERIFY(!preview.start(dir.path(),"/bin/sh"));QVERIFY(!preview.running());
    }
    void metadataCapabilitiesAndUnitsAreRespected() {
        QVariantMap properties{{"Metadata",QVariantMap{{"xesam:title","Song"},{"xesam:artist",QStringList{"Artist"}},{"mpris:length",qlonglong(180000000)},{"mpris:trackid",QVariant::fromValue(QDBusObjectPath("/track/1"))}}},
            {"PlaybackStatus","Playing"},{"Position",qlonglong(12000000)},{"Volume",1.4},{"CanControl",true},{"CanPause",true},{"CanPlay",true},{"CanSeek",true},{"CanGoNext",true}};
        auto metadata=properties["Metadata"].toMap();metadata["mpris:artUrl"]="https://example.org/art.png";metadata["xesam:asText"]="Our original player lyric fixture";properties["Metadata"]=metadata;
        auto track=MediaController::decode(properties);QCOMPARE(track["title"].toString(),"Song");QCOMPARE(track["artist"].toString(),"Artist");
        QCOMPARE(track["primaryArtist"].toString(),"Artist");QCOMPARE(track["artUrl"].toString(),"https://example.org/art.png");QCOMPARE(track["lyrics"].toString(),"Our original player lyric fixture");
        QCOMPARE(track["duration"].toDouble(),180.0);QCOMPARE(track["position"].toDouble(),12.0);QCOMPARE(track["volume"].toDouble(),1.0);QVERIFY(track["canSeek"].toBool());
        metadata["mpris:artUrl"]="javascript:invalid()";properties["Metadata"]=metadata;
        properties["CanControl"]=false;track=MediaController::decode(properties);QVERIFY(track["artUrl"].toString().isEmpty());QVERIFY(!track["canSeek"].toBool());QVERIFY(!track["canToggle"].toBool());QVERIFY(!track["hasVolume"].toBool());
    }
    void playbackSpeedFollowsSelectedPlayerAndCurrentCapabilities() {
        TestBus bus;
        if (!bus.start()) {
            if (bus.denied) QSKIP("Private D-Bus sockets unavailable in this sandbox.");
            QFAIL(qPrintable(bus.error));
        }
        auto server=QDBusConnection::connectToBus(bus.address, "island-speed-server");
        auto client=QDBusConnection::connectToBus(bus.address, "island-speed-client");
        FakePlayer player(server);
        new FakePlayerAdaptor(&player);
        const QString service="org.mpris.MediaPlayer2.speedtest";
        QVERIFY(server.registerService(service));
        QVERIFY(server.registerObject("/org/mpris/MediaPlayer2", &player, QDBusConnection::ExportAdaptors));
        MediaController media(false, nullptr, client);
        media.setActive(true);
        QTRY_VERIFY(media.track().value("canSetRate").toBool());
        QCOMPARE(media.track().value("minimumRate").toDouble(), .5);
        QCOMPARE(media.track().value("maximumRate").toDouble(), 2.);
        media.setPlaybackRate(service, 1.5);
        QTRY_COMPARE(player.rateWrites, 1);
        QTRY_COMPARE(media.track().value("rate").toDouble(), 1.5);
        // The selected stream becomes fixed-rate without a property signal.
        player.minimumRate=player.maximumRate=player.rate=1.;
        media.setPlaybackRate(service, 1.25);
        QTRY_VERIFY(!media.track().value("canSetRate").toBool());
        QCOMPARE(player.rateWrites, 1);
        player.minimumRate=.5; player.maximumRate=2.; player.notify();
        QTRY_VERIFY(media.track().value("canSetRate").toBool());
        media.setPlaybackRate(service, 0.);
        media.setPlaybackRate(service, 3.);
        media.setPlaybackRate(service, 1.25);
        media.selectPlayer("local");
        media.setPlaybackRate(service, 1.75);
        QTest::qWait(140);
        QCOMPARE(player.rateWrites, 1);
    }
    void mprisRealBusControlsAndPlayerExit() {
        TestBus bus;if(!bus.start()){if(bus.denied)QSKIP("Private D-Bus sockets denied here; MPRIS integration remains enabled on NixOS.");QFAIL(qPrintable(bus.error));}
        auto server=QDBusConnection::connectToBus(bus.address,"island-media-server");auto client=QDBusConnection::connectToBus(bus.address,"island-media-client");
        QVERIFY(server.isConnected());QVERIFY(client.isConnected());FakePlayer player(server);new FakePlayerAdaptor(&player);
        const QString name="org.mpris.MediaPlayer2.spotify.devislandtest";QVERIFY(server.registerService(name));QVERIFY(server.registerObject("/org/mpris/MediaPlayer2",&player,QDBusConnection::ExportAdaptors));
        MediaController media(false,nullptr,client);media.setActive(true);QTRY_VERIFY(media.connected());QCOMPARE(media.selected(),name);QCOMPARE(media.track()["title"].toString(),"Test song");
        media.command("PlayPause");QTRY_VERIFY(player.playing);QTRY_VERIFY(media.track()["playing"].toBool());
        const double started=media.position();QSignalSpy positionTicks(&media,&MediaController::positionChanged);QTRY_VERIFY_WITH_TIMEOUT(media.position()>started+0.08,800);QTRY_VERIFY(positionTicks.size()>0);
        media.command("PlayPause");QTRY_VERIFY(!media.track()["playing"].toBool());const auto paused=media.position();QTest::qWait(180);QVERIFY(std::abs(media.position()-paused)<0.02);
        int replies=0;bool accepted=false;
        auto receipt=[&](bool ok,QString){accepted=ok;++replies;};
        media.requestAction("play",receipt);QTRY_COMPARE(replies,1);QVERIFY(accepted);QVERIFY(player.playing);QCOMPARE(player.playCalls,1);
        QTRY_VERIFY(media.track()["playing"].toBool());media.setActive(false);
        // While the Music page is idle its cached flag may be stale. An
        // explicit voice Play must use fresh player properties, not toggle.
        player.playing=false;media.requestAction("play",receipt);QTRY_COMPARE(replies,2);QVERIFY(accepted);QVERIFY(player.playing);QCOMPARE(player.playCalls,2);
        media.requestAction("pause",receipt);QTRY_COMPARE(replies,3);QVERIFY(accepted);QVERIFY(!player.playing);QCOMPARE(player.pauseCalls,1);
        media.requestAction("pause",receipt);QTRY_COMPARE(replies,4);QVERIFY(accepted);QVERIFY(!player.playing);QCOMPARE(player.pauseCalls,1);
        media.requestAction("arbitrary-method",receipt);QCOMPARE(replies,5);QVERIFY(!accepted);
        bool allowed=true;const auto playCount=player.playCalls;
        media.requestAction("play",receipt,[&]{return allowed;});allowed=false;
        QTRY_COMPARE(replies,6);QVERIFY(!accepted);QCOMPARE(player.playCalls,playCount);QVERIFY(!player.playing);
        media.setActive(true);
        media.seek(55);QTRY_COMPARE(player.position,qlonglong(55000000));media.setVolume(0.6);QTRY_COMPARE(player.volume,0.6);
        QTRY_VERIFY(std::abs(media.position()-55)<0.05);media.seekBy(-10);QTRY_COMPARE(player.position,qlonglong(45000000));
        player.next=false;player.notify();QTRY_VERIFY(!media.track()["canNext"].toBool());const auto before=player.calls;media.command("Next");QTest::qWait(40);QCOMPARE(player.calls,before);
        media.requestAction("next",receipt);QTRY_COMPARE(replies,7);QVERIFY(!accepted);QCOMPARE(player.calls,before);
        media.setActive(false);
        media.setCompactMonitoring(true);
        player.playing = true;
        player.notify();
        QTRY_VERIFY(media.track()["playing"].toBool());
        positionTicks.clear();
        QTest::qWait(250);
        QCOMPARE(positionTicks.size(), 0);
        player.playing = false;
        player.notify();
        QTRY_VERIFY(!media.track()["playing"].toBool());
        QVERIFY(server.unregisterService(name));QTRY_VERIFY(!media.connected());media.setActive(false);
    }
};
QTEST_MAIN(FeatureTests)
#include "test_features.moc"
