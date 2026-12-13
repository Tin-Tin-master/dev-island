#include "CoverPalette.h"
#include <QBuffer>
#include <QImage>
#include <QFile>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>
class CoverTests:public QObject {
    Q_OBJECT
    QByteArray png(QColor color){QImage image(90,90,QImage::Format_ARGB32);image.fill(color);QByteArray bytes;QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);image.save(&buffer,"PNG");return bytes;}
private slots:
    void hueSelectionAndInvalidInput(){
        const auto red=CoverPalette::sample(png(Qt::red)),blue=CoverPalette::sample(png(Qt::blue));
        QVERIFY(red.red()>red.blue());QVERIFY(blue.blue()>blue.red());
        const auto neutral=CoverPalette::sample(png(Qt::white));QVERIFY(neutral.isValid());QVERIFY(neutral.hsvSaturationF()<0.3);
        QVERIFY(!CoverPalette::sample("not an image").isValid());QVERIFY(!CoverPalette::sample(QByteArray(4*1024*1024+1,'x')).isValid());
    }
    void localWorkCoalescesTracksAndStopsWhenHidden(){
        QTemporaryDir dir;QVERIFY(dir.isValid());
        const auto red=dir.filePath("red.png"),blue=dir.filePath("blue.png");QFile r(red),b(blue);
        QVERIFY(r.open(QIODevice::WriteOnly));r.write(png(Qt::red));r.close();QVERIFY(b.open(QIODevice::WriteOnly));b.write(png(Qt::blue));b.close();
        CoverPalette palette;palette.setSource(QUrl::fromLocalFile(red));QVERIFY(!palette.busy());QVERIFY(!palette.ready());
        palette.setActive(true);palette.setSource(QUrl::fromLocalFile(blue));
        QTRY_VERIFY(palette.ready());QVERIFY(palette.accent().blue()>palette.accent().red());QVERIFY(!palette.busy());
        palette.setActive(false);palette.setSource(QUrl::fromLocalFile(red));QTest::qWait(30);QVERIFY(!palette.ready());QVERIFY(!palette.busy());
        palette.setActive(true);QTRY_VERIFY(palette.ready());QVERIFY(palette.accent().red()>palette.accent().blue());
        palette.setSource(QUrl("data:image/png;base64,xx"));QVERIFY(!palette.ready());QVERIFY(!palette.busy());
        palette.setSource({});QCOMPARE(palette.accent(),QColor("#356453"));
    }
    void networkCacheAndCancellation(){
        QTcpServer server;if(!server.listen(QHostAddress::LocalHost,0))QSKIP("Loopback sockets unavailable");
        int requests=0;QList<QTcpSocket*> delayed;const auto body=png(Qt::blue);
        connect(&server,&QTcpServer::newConnection,this,[&]{while(server.hasPendingConnections()){
            auto *socket=server.nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,this,[&,socket]{
                const auto data=socket->readAll();if(!data.contains("\r\n\r\n"))return;++requests;
                if(data.contains("/slow")){delayed.append(socket);return;}
                if(data.contains("/huge")){socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 4194305\r\n\r\n");return;}
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);socket->disconnectFromHost();
            });
        }});
        const auto prefix=QString("http://127.0.0.1:%1").arg(server.serverPort());CoverPalette palette;palette.setActive(true);
        palette.setSource(QUrl(prefix+"/blue"));QTRY_VERIFY(palette.ready());QCOMPARE(requests,1);
        palette.setSource({});palette.setSource(QUrl(prefix+"/blue"));QVERIFY(palette.ready());QCOMPARE(requests,1);
        palette.setSource(QUrl(prefix+"/slow"));QTRY_COMPARE(requests,2);
        palette.setSource(QUrl(prefix+"/blue"));QVERIFY(palette.ready());QVERIFY(palette.accent().blue()>palette.accent().red());
        palette.setSource(QUrl(prefix+"/huge"));QTRY_COMPARE(requests,3);QTRY_VERIFY_WITH_TIMEOUT(!palette.busy(),1200);QVERIFY(!palette.ready());
        auto pending=std::make_unique<CoverPalette>();pending->setActive(true);pending->setSource(QUrl(prefix+"/slow"));QTRY_COMPARE(requests,4);pending.reset();
        palette.setActive(false);QVERIFY(!palette.busy());
    }
};
QTEST_GUILESS_MAIN(CoverTests)
#include "test_cover_palette.moc"
