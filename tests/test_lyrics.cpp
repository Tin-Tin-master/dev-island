#include "LyricsController.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest>

class LyricsHttpFixture : public QObject {
public:
    QTcpServer server;
    QList<QByteArray> requests;
    std::function<QByteArray(const QUrl &,int &)> respond;
    LyricsHttpFixture(){
        connect(&server,&QTcpServer::newConnection,this,[this]{while(server.hasPendingConnections()){
            auto *socket=server.nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,this,[this,socket]{
                auto bytes=socket->property("request").toByteArray()+socket->readAll();socket->setProperty("request",bytes);
                if(!bytes.contains("\r\n\r\n") || socket->property("answered").toBool())return;socket->setProperty("answered",true);
                const auto target=bytes.split(' ').value(1);requests.append(target);int status=200;const auto body=respond(QUrl::fromEncoded(target),status);
                socket->write("HTTP/1.1 "+QByteArray::number(status)+" Test\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);socket->disconnectFromHost();
            });
        }});
    }
    QUrl url(const QString &path) const{return QUrl("http://127.0.0.1:"+QString::number(server.serverPort())+path);}
};

class LyricsTests final : public QObject {
    Q_OBJECT
    static QVariantMap song(QString title="Our test song",double position=0){return {{"title",title},{"artist","Our fixture artist"},{"primaryArtist","Our fixture artist"},{"album","Fixture"},{"trackId","/track/fixture"},{"duration",30},{"position",position}};}
private slots:
    void playerLyricsLocalFilesAndTimeline(){
        LyricsController lyrics(true);auto track=song();track["lyrics"]="[00:02.50]Fixture second line\n[00:01.00][00:03.00]Fixture first line";lyrics.setTrack(track);
        QCOMPARE(lyrics.source(),"Player");QCOMPARE(lyrics.lines().size(),3);QCOMPARE(lyrics.currentLine(),-1);
        track["position"]=2.6;lyrics.setTrack(track);QCOMPARE(lyrics.currentLine(),1);
        track["position"]=1.2;lyrics.setTrack(track);QCOMPARE(lyrics.currentLine(),0);
        QTemporaryDir dir;const auto path=dir.filePath("lyrics.lrc");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("[offset:500]\n[00:01.25]Original test line\n[00:02.00]Another test line");file.close();
        lyrics.setTrack(song("Local song",1.8));QVERIFY(lyrics.importFile(QUrl::fromLocalFile(path)));QCOMPARE(lyrics.source(),"Local file");QCOMPARE(lyrics.lines().size(),2);QCOMPARE(lyrics.lines().first().toMap()["time"].toDouble(),1.75);QCOMPARE(lyrics.currentLine(),0);
        QVERIFY(!lyrics.importFile(QUrl("https://example.org/lyrics.lrc")));QCOMPARE(lyrics.source(),"Local file");
        QVERIFY(file.open(QIODevice::WriteOnly));file.write("\xff");file.close();QVERIFY(!lyrics.importFile(QUrl::fromLocalFile(path)));
        lyrics.setTrack(song("Other track"));QVERIFY(lyrics.plainText().isEmpty());lyrics.setTrack(song("Local song"));QVERIFY(lyrics.plainText().contains("Original test line"));
        lyrics.setTrack({});QVERIFY(lyrics.plainText().isEmpty());QCOMPARE(lyrics.currentLine(),-1);
        const auto malformed=LyricsController::parseLrc("[00:70]bad\n[01:02.003]valid\n[ar:metadata]");QCOMPARE(malformed.size(),1);QCOMPARE(malformed.first().toMap()["time"].toDouble(),62.003);
    }
    void onlineLookupIsOptInEncodedCachedAndBounded(){
        QTcpServer server;
        if(!server.listen(QHostAddress::LocalHost)){if(server.serverError()==QAbstractSocket::SocketAccessError)QSKIP("Loopback sockets denied; real HTTP test remains enabled on target.");QFAIL(qPrintable(server.errorString()));}
        int requests=0,status=200;QByteArray response=QJsonDocument(QJsonObject{{"lyrics","Original HTTP fixture line\nA second original line"}}).toJson();QList<QByteArray> targets;
        connect(&server,&QTcpServer::newConnection,this,[&]{while(server.hasPendingConnections()){
            auto *socket=server.nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,this,[&,socket]{auto data=socket->property("request").toByteArray()+socket->readAll();socket->setProperty("request",data);if(!data.contains("\r\n\r\n") || socket->property("answered").toBool())return;socket->setProperty("answered",true);++requests;targets.append(data.split('\n').first());
                const auto packet=QByteArray("HTTP/1.1 ")+QByteArray::number(status)+" Test\r\nContent-Type: application/json\r\nConnection: close\r\nRetry-After: 2\r\nContent-Length: "+QByteArray::number(response.size())+"\r\n\r\n"+response;socket->write(packet);socket->disconnectFromHost();});
        }});
        LyricsController lyrics(false,nullptr,QUrl("http://127.0.0.1:"+QString::number(server.serverPort())+"/v1"),LyricsController::Provider::Plain,QUrl());
        auto first=song("Title / ? & Հայերեն");lyrics.setTrack(first);lyrics.setActive(true);QTest::qWait(450);QCOMPARE(requests,0);
        lyrics.requestLyrics();QTRY_COMPARE(lyrics.source(),"lyrics.ovh");QCOMPARE(requests,1);QVERIFY(targets.first().contains("Title%20%2F%20%3F%20%26%20"));QVERIFY(lyrics.plainText().contains("Original HTTP fixture"));
        lyrics.setTrack(song("Temporary"));lyrics.setTrack(first);QTest::qWait(550);QCOMPARE(requests,1);QCOMPARE(lyrics.source(),"lyrics.ovh");
        lyrics.setTrack(song("Cancelled before request"));lyrics.setActive(false);QTest::qWait(550);QCOMPARE(requests,1);
        status=404;response="{}";lyrics.setActive(true);QTRY_COMPARE(requests,2);QTRY_VERIFY(!lyrics.busy());QVERIFY(lyrics.status().contains("No lyrics"));
        lyrics.setTrack(first);lyrics.setTrack(song("Cancelled before request"));QTest::qWait(550);QCOMPARE(requests,2);
        status=429;lyrics.setTrack(song("Rate limited"));QTRY_COMPARE(requests,3);QTRY_VERIFY(!lyrics.busy());QVERIFY(lyrics.status().contains("Retry after"));
        lyrics.requestLyrics();lyrics.setTrack(song("Backoff must span tracks"));QTest::qWait(550);QCOMPARE(requests,3);
        lyrics.setOnlineEnabled(false);
        LyricsController preview(true,nullptr,QUrl("http://127.0.0.1:"+QString::number(server.serverPort())+"/v1"),LyricsController::Provider::Plain,QUrl());preview.setTrack(first);preview.setActive(true);preview.requestLyrics();QTest::qWait(550);QCOMPARE(requests,3);
    }
    void badNetworkResponsesCannotBecomeLyrics(){
        QTcpServer server;if(!server.listen(QHostAddress::LocalHost)){if(server.serverError()==QAbstractSocket::SocketAccessError)QSKIP("Loopback sockets denied");QFAIL(qPrintable(server.errorString()));}
        QByteArray response="not json";int requests=0;
        connect(&server,&QTcpServer::newConnection,this,[&]{auto *socket=server.nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);connect(socket,&QTcpSocket::readyRead,this,[&,socket]{if(!socket->readAll().contains("\r\n\r\n"))return;++requests;socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+QByteArray::number(response.size())+"\r\n\r\n"+response);socket->disconnectFromHost();});});
        LyricsController lyrics(false,nullptr,QUrl("http://127.0.0.1:"+QString::number(server.serverPort())+"/v1"),LyricsController::Provider::Plain,QUrl());lyrics.setTrack(song());lyrics.setActive(true);lyrics.requestLyrics();QTRY_COMPARE(requests,1);QTRY_VERIFY(!lyrics.busy());QVERIFY(lyrics.status().contains("invalid response"));QVERIFY(lyrics.plainText().isEmpty());
        response=QByteArray(270000,'x');lyrics.setTrack(song("Oversized"));QTRY_COMPARE(requests,2);QTRY_VERIFY(!lyrics.busy());QVERIFY(lyrics.status().contains("size limit"));QVERIFY(lyrics.plainText().isEmpty());
    }
    void changedTrackAndLocalImportCancelPendingLookups(){
        QTcpServer server;if(!server.listen(QHostAddress::LocalHost)){if(server.serverError()==QAbstractSocket::SocketAccessError)QSKIP("Loopback sockets denied");QFAIL(qPrintable(server.errorString()));}
        int requests=0;
        connect(&server,&QTcpServer::newConnection,this,[&]{auto *socket=server.nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);connect(socket,&QTcpSocket::readyRead,this,[&,socket]{if(!socket->readAll().contains("\r\n\r\n"))return;++requests;QTimer::singleShot(150,socket,[socket]{const QByteArray body="{\"lyrics\":\"Late fixture result\"}";socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);socket->disconnectFromHost();});});});
        LyricsController lyrics(false,nullptr,QUrl("http://127.0.0.1:"+QString::number(server.serverPort())+"/v1"),LyricsController::Provider::Plain,QUrl());lyrics.setTrack(song("Old track"));lyrics.setActive(true);lyrics.requestLyrics();QTRY_COMPARE(requests,1);
        lyrics.setTrack(song("New track"));QVERIFY(lyrics.plainText().isEmpty());QTRY_COMPARE(requests,2);
        QTemporaryDir dir;QFile file(dir.filePath("local.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("Our imported fixture wins");file.close();QVERIFY(lyrics.importFile(QUrl::fromLocalFile(file.fileName())));
        QTest::qWait(250);QCOMPARE(lyrics.source(),"Local file");QCOMPARE(lyrics.plainText(),"Our imported fixture wins");QVERIFY(!lyrics.busy());
    }
    void timedProviderQueriesAndPositionUpdatesKeepModelStable(){
        LyricsHttpFixture http;if(!http.server.listen(QHostAddress::LocalHost)){if(http.server.serverError()==QAbstractSocket::SocketAccessError)QSKIP("Loopback sockets denied");QFAIL(qPrintable(http.server.errorString()));}
        http.respond=[](const QUrl &,int &){return QJsonDocument(QJsonObject{{"plainLyrics","Our first line\nOur next line"},{"syncedLyrics","[00:01.00]Our first line\n[00:02.00]Our next line"},{"duration",30},{"instrumental",false}}).toJson();};
        LyricsController lyrics(false,nullptr,http.url("/sync"),LyricsController::Provider::LrcLib,QUrl());lyrics.setTrack(song("One & two Հայերեն"));lyrics.setActive(true);lyrics.enableAutomaticLookup();
        QTRY_COMPARE(lyrics.source(),"LRCLIB");QCOMPARE(lyrics.lines().size(),2);QCOMPARE(lyrics.currentLine(),-1);QCOMPARE(http.requests.size(),1);
        const QUrlQuery query(QUrl::fromEncoded(http.requests.first()));QCOMPARE(query.queryItemValue("track_name",QUrl::FullyDecoded),QString("One & two Հայերեն"));QCOMPARE(query.queryItemValue("artist_name",QUrl::FullyDecoded),QString("Our fixture artist"));QCOMPARE(query.queryItemValue("duration"),QString("30.000"));
        lyrics.setPosition(1.1);QCOMPARE(lyrics.currentLine(),0);QSignalSpy content(&lyrics,&LyricsController::changed),line(&lyrics,&LyricsController::currentLineChanged);
        lyrics.setPosition(1.3);lyrics.setPosition(1.8);QCOMPARE(content.size(),0);QCOMPARE(line.size(),0);
        lyrics.setPosition(2.2);QCOMPARE(lyrics.currentLine(),1);QCOMPARE(line.size(),1);lyrics.setPosition(0.2);QCOMPARE(lyrics.currentLine(),-1);QCOMPARE(content.size(),0);
        lyrics.setOnlineEnabled(false);lyrics.enableAutomaticLookup();QVERIFY(!lyrics.onlineEnabled());
    }
    void timedMissFallsBackAndHiddenPageCancelsTheFallback(){
        LyricsHttpFixture http;if(!http.server.listen(QHostAddress::LocalHost)){if(http.server.serverError()==QAbstractSocket::SocketAccessError)QSKIP("Loopback sockets denied");QFAIL(qPrintable(http.server.errorString()));}
        http.respond=[](const QUrl &url,int &status){if(url.path()=="/sync"){status=404;return QByteArray("{}");}return QByteArray("{\"lyrics\":\"Our untimed fallback fixture\"}");};
        LyricsController lyrics(false,nullptr,http.url("/sync"),LyricsController::Provider::LrcLib,http.url("/plain"));lyrics.setTrack(song());lyrics.setActive(true);lyrics.requestLyrics();QTRY_COMPARE(http.requests.size(),1);
        lyrics.setActive(false);QTest::qWait(650);QCOMPARE(http.requests.size(),1);lyrics.setActive(true);
        QTRY_COMPARE(lyrics.source(),"lyrics.ovh");QCOMPARE(http.requests.size(),3);QVERIFY(lyrics.lines().isEmpty());QVERIFY(lyrics.status().contains("Timing unavailable"));
        lyrics.setTrack(song("Temporary"));lyrics.setTrack(song());QTest::qWait(650);QCOMPARE(http.requests.size(),3);
    }
    void instrumentalAndWrongVersionNeverReceiveInventedTiming(){
        LyricsHttpFixture http;if(!http.server.listen(QHostAddress::LocalHost)){if(http.server.serverError()==QAbstractSocket::SocketAccessError)QSKIP("Loopback sockets denied");QFAIL(qPrintable(http.server.errorString()));}
        QJsonObject object{{"instrumental",true},{"plainLyrics",QJsonValue()},{"syncedLyrics",QJsonValue()},{"duration",30}};
        http.respond=[&object](const QUrl &,int &){return QJsonDocument(object).toJson();};
        LyricsController lyrics(false,nullptr,http.url("/sync"),LyricsController::Provider::LrcLib,QUrl());lyrics.setTrack(song());lyrics.setActive(true);lyrics.requestLyrics();QTRY_COMPARE(lyrics.source(),"LRCLIB");QVERIFY(lyrics.status().contains("Instrumental"));QVERIFY(lyrics.lines().isEmpty());
        object={{"syncedLyrics","[00:01.00]Wrong version fixture"},{"plainLyrics","Wrong version fixture"},{"duration",90}};lyrics.setTrack(song("Other version"));QTRY_COMPARE(http.requests.size(),2);QTRY_VERIFY(!lyrics.busy());QVERIFY(lyrics.status().contains("did not match"));QVERIFY(lyrics.lines().isEmpty());QVERIFY(lyrics.plainText().isEmpty());
    }
};
QTEST_GUILESS_MAIN(LyricsTests)
#include "test_lyrics.moc"
