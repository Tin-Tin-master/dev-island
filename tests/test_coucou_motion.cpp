#include "CoucouAnimation.h"
#include "CoucouMotion.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QQuickWindow>
#include <QtTest>
class CoucouTests:public QObject {
    Q_OBJECT
private slots:
    void exactMathMatchesUnmodifiedUpstreamAtDifferentRefreshRates(){
        QFile file(QStringLiteral(ISLAND_COUCOU_REFERENCE));QVERIFY(file.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(file.readAll()).object();
        for(const auto &v:data["easing"].toArray()){const auto o=v.toObject();double t=o["t"].toDouble();QVERIFY(std::abs(Coucou::out(t)-o["out"].toDouble())<1e-12);QVERIFY(std::abs(Coucou::inOut(t)-o["inOut"].toDouble())<1e-12);QVERIFY(std::abs(Coucou::back(t)-o["back"].toDouble())<1e-12);QVERIFY(std::abs(Coucou::closeCurve(t)-o["close"].toDouble())<1e-12);}
        for(int fps:{30,60,120}){Coucou::Spring s(184);s.target=640;for(int frame=1;frame<=fps*2;frame++){s.step(1./fps);for(const auto &v:data["springs"].toArray()){auto o=v.toObject();if(o["fps"]!=fps||o["frame"]!=frame)continue;QVERIFY(std::abs(s.value-o["value"].toDouble())<1e-9);QVERIFY(std::abs(s.velocity-o["velocity"].toDouble())<1e-9);}}}
        Coucou::Tracked t(184);t.springTo(640);double now=0;for(int i=0;i<55;i++){if(i==7)t.curveTowards(184,340,now);if(i==14)t.springTo(640);if(i==32)t.curveTowards(184,340,now);now+=17;t.step(.017,now);const auto o=data["tracked"].toArray()[i].toObject();QVERIFY(std::abs(t.value()-o["value"].toDouble())<.001);QCOMPARE(t.animating(),o["animating"].toBool());}
    }
    void reversalStartsAtTheCurrentPositionAndCloseReleasesExactly(){
        QQuickWindow window;window.resize(320,160);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));CoucouMotion motion;motion.setWindow(&window);motion.setTarget(1);QTRY_VERIFY(motion.value()>.05);QVERIFY(motion.value()<1.2);const auto before=motion.value();motion.setTarget(0);QCOMPARE(motion.value(),before);QTRY_VERIFY_WITH_TIMEOUT(!motion.running(),1600);QCOMPARE(motion.value(),0.);QSignalSpy idle(&motion,&CoucouMotion::valueChanged);QTest::qWait(100);QCOMPARE(idle.size(),0);
    }
    void hidingAndDisablingStopFrameRequests(){
        QQuickWindow window;window.resize(320,160);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));CoucouMotion motion;motion.setWindow(&window);motion.setTarget(1);QTRY_VERIFY(motion.running());window.hide();QTRY_VERIFY(!motion.running());QCOMPARE(motion.value(),1.);window.show();motion.setTarget(0);motion.setEnabled(false);QVERIFY(!motion.running());QCOMPARE(motion.value(),0.);
    }
    void contentDelayIsCancelledWithoutShowingAStalePage(){
        QQuickWindow window;window.resize(320,160);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));CoucouMotion motion;motion.setWindow(&window);motion.setProperty("delay",160);motion.setTarget(1);QTest::qWait(60);QCOMPARE(motion.value(),0.);motion.setTarget(0);QTRY_VERIFY(!motion.running());QTest::qWait(180);QCOMPARE(motion.value(),0.);
    }
};
QTEST_MAIN(CoucouTests)
#include "test_coucou_motion.moc"
