#pragma once
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QUrl>

struct TestBus {
    QTemporaryDir directory{QDir::tempPath()+"/di-media-XXXXXX"};
    QProcess daemon;
    QString address,error;
    bool denied=false;
    bool start() {
        if(!directory.isValid()){error="No private bus directory";return false;}
        for(int attempt=0;attempt<2;++attempt) {
            const QByteArray listen=attempt==0?"unix:path="+QUrl::toPercentEncoding(directory.filePath("bus"),"/"):QByteArray("tcp:host=127.0.0.1,port=0,family=ipv4");
            QFile config(directory.filePath("bus.conf"));
            if(!config.open(QIODevice::WriteOnly)){error=config.errorString();return false;}
            const QByteArray auth=attempt==0?"<auth>EXTERNAL</auth>":"<auth>ANONYMOUS</auth><allow_anonymous/>";
            // Loopback-only fallback is a private fake-player test bus, never
            // the user's session bus. It works in Unix-socket-denied runners.
            config.write("<busconfig><type>session</type>"+auth+"<listen>"+listen+"</listen><policy context=\"default\"><allow own=\"*\"/><allow send_destination=\"*\"/><allow receive_sender=\"*\"/></policy></busconfig>");config.close();
            daemon.start("dbus-daemon",{"--config-file="+config.fileName(),"--nofork","--print-address=1"});
            if(!daemon.waitForStarted(2000)){error=daemon.errorString();return false;}
            if(daemon.waitForReadyRead(3000)){address=QString::fromUtf8(daemon.readLine().trimmed());denied=false;return !address.isEmpty();}
            error=QString::fromUtf8(daemon.readAllStandardError());
            denied=(error.contains("Failed to open socket") || error.contains("Failed to bind socket")) && (error.contains("Operation not permitted") || error.contains("Permission denied"));
            if(!denied)return false;if(daemon.state()!=QProcess::NotRunning){daemon.kill();daemon.waitForFinished(1000);}
        }
        return false;
    }
    ~TestBus(){if(daemon.state()!=QProcess::NotRunning){daemon.terminate();if(!daemon.waitForFinished(1000)){daemon.kill();daemon.waitForFinished(1000);}}}
};
