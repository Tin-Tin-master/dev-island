#include "WebClipboardChannel.h"
#include <QGuiApplication>
#include <QClipboard>
#include <QProcess>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QTextStream>
#include <QtTest>

class ClipboardTests:public QObject {
    Q_OBJECT
private slots:
    void closeControlMessageReturnsThroughTheRendererEventLoop(){
        QProcess child;auto env=QProcessEnvironment::systemEnvironment();env.insert("QT_QPA_PLATFORM","offscreen");child.setProcessEnvironment(env);
        child.start(QCoreApplication::applicationFilePath(),{"--close-child"});QVERIFY(child.waitForStarted());
        QByteArray output;QTRY_VERIFY_WITH_TIMEOUT((output+=child.readAllStandardOutput()).contains("CLOSE_READY"),5000);
        child.write("noise\nDI_WEB not-json\nDI_WEB {\"action\":42}\nDI_WEB {\"action\":\"clo");QVERIFY(child.waitForBytesWritten());
        QTest::qWait(30);QCOMPARE(child.state(),QProcess::Running);
        child.write("se\"}\n");QTRY_VERIFY_WITH_TIMEOUT(child.state()==QProcess::NotRunning,5000);
        QCOMPARE(child.exitStatus(),QProcess::NormalExit);QCOMPARE(child.exitCode(),0);output+=child.readAllStandardOutput();
        QVERIFY(output.contains("CLOSED_GRACEFULLY"));
    }
    void ownedRendererExchangesOnlyRequestedTextThroughItsPipes(){
        QProcess child;auto env=QProcessEnvironment::systemEnvironment();env.insert("QT_QPA_PLATFORM","offscreen");child.setProcessEnvironment(env);
        child.start(QCoreApplication::applicationFilePath(),{"--clipboard-child"});QVERIFY(child.waitForStarted());
        QByteArray output;QTRY_VERIFY_WITH_TIMEOUT((output+=child.readAllStandardOutput()).contains("paste-request"),5000);
        // Noise, malformed JSON, and a fragmented UTF-8 text message exercise
        // the actual pipe receiver without accessing the desktop clipboard.
        child.write("noise\nDI_WEB not-json\nDI_WEB {\"action\":\"paste\",\"text\":42}\n");
        child.write("DI_WEB {\"action\":\"audio-mute\",\"muted\":\"false\"}\nDI_WEB {\"action\":\"audio-mute\",\"muted\":true}\nDI_WEB {\"action\":\"audio-mute\",\"muted\":true}\nDI_WEB {\"action\":\"audio-mute\",\"muted\":false}\n");
        const auto paste="DI_WEB "+QJsonDocument(QJsonObject{{"action","paste"},{"text",QString::fromUtf8("prompt · տեքստ\nnext line")}}).toJson(QJsonDocument::Compact)+'\n';
        child.write(paste.left(14));QVERIFY(child.waitForBytesWritten());QTest::qWait(15);child.write(paste.mid(14));
        QTRY_VERIFY_WITH_TIMEOUT(child.state()==QProcess::NotRunning,5000);QCOMPARE(child.exitCode(),0);output+=child.readAllStandardOutput();
        int copies=0,external=0;for(const auto &line:output.split('\n'))if(line.startsWith("DI_WEB ")){
            const auto object=QJsonDocument::fromJson(line.mid(7)).object();if(object["action"]=="copy"){++copies;QCOMPARE(object["text"].toString(),QString("selected text"));}else if(object["action"]=="open-external"){++external;QCOMPARE(object["url"].toString(),QString("https://example.org/fixture"));}
        }QCOMPARE(copies,1);QCOMPARE(external,1);
    }
};
int main(int argc,char **argv){
    QGuiApplication app(argc,argv);
    if(app.arguments().contains("--close-child")){
        WebClipboardChannel channel;QObject::connect(&channel,&WebClipboardChannel::quitRequested,&app,&QCoreApplication::quit);
        QTextStream(stdout)<<"CLOSE_READY\n"<<Qt::flush;
        QTimer::singleShot(4000,&app,[&]{app.exit(4);});const int result=app.exec();
        if(result==0)QTextStream(stdout)<<"CLOSED_GRACEFULLY\n"<<Qt::flush;
        return result;
    }
    if(app.arguments().contains("--clipboard-child")){
        WebClipboardChannel channel;int muteChanges=0;
        QObject::connect(&channel,&WebClipboardChannel::audioMutedChanged,&app,[&]{++muteChanges;});
        QGuiApplication::clipboard()->setText("unrequested value");
        QObject::connect(&channel,&WebClipboardChannel::pasteReady,&app,[&]{
            if(muteChanges!=2 || channel.audioMuted()){app.exit(5);return;}
            if(QGuiApplication::clipboard()->text()!=QString::fromUtf8("prompt · տեքստ\nnext line")){app.exit(3);return;}
            channel.armCopy();QGuiApplication::clipboard()->setText("selected text");channel.openExternal(QUrl("file:///not-a-browser-link"));channel.openExternal(QUrl("https://example.org/fixture"));QTimer::singleShot(0,&app,&QCoreApplication::quit);
        });
        channel.requestPaste();QTimer::singleShot(4000,&app,[&]{app.exit(4);});return app.exec();
    }
    ClipboardTests tests;return QTest::qExec(&tests,argc,argv);
}
#include "test_web_clipboard.moc"
