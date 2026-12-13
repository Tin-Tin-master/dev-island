#include "NativeHostView.h"
#include "NativeAppSession.h"
#include <QGuiApplication>
#include <QQuickWindow>
#include <QOpenGLContext>
#include <QOffscreenSurface>
#include <QTemporaryDir>
#include <QFile>
#include <QThread>

#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>
class NativeRendererTests:public QObject {
    Q_OBJECT
private slots:
    void inputDiagnosticsContainOnlyCountsAndFocusFlags(){
        NativeHostView view;
        auto state=view.inputDiagnostics();QCOMPARE(state["receivedKeyPresses"].toULongLong(),qulonglong(0));QCOMPARE(state["forwardedKeyPresses"].toULongLong(),qulonglong(0));
        const QString privateText=QStringLiteral("fixture-private-text-that-must-not-be-retained");
        QKeyEvent press(QEvent::KeyPress,Qt::Key_A,Qt::NoModifier,38,0x61,0,privateText);QCoreApplication::sendEvent(&view,&press);
        QKeyEvent release(QEvent::KeyRelease,Qt::Key_A,Qt::NoModifier,38,0x61,0,privateText);QCoreApplication::sendEvent(&view,&release);
        state=view.inputDiagnostics();QCOMPARE(state["receivedKeyPresses"].toULongLong(),qulonglong(1));QCOMPARE(state["receivedKeyReleases"].toULongLong(),qulonglong(1));
        QCOMPARE(state["forwardedKeyPresses"].toULongLong(),qulonglong(0));QVERIFY(state["lastHadNativeScanCode"].toBool());QVERIFY(!state["hasMousePressSnapshot"].toBool());
        for(const auto &value:state)QVERIFY(value.metaType().id()==QMetaType::Bool || value.metaType().id()==QMetaType::ULongLong);
        QVERIFY(!QJsonDocument(QJsonObject::fromVariantMap(state)).toJson().contains(privateText.toUtf8()));
        QVERIFY(!state.contains("text"));QVERIFY(!state.contains("key"));QVERIFY(!state.contains("scanCode"));
    }
    void dormantViewNeverCreatesANativeSurfaceInTheDesktopScene(){
        QQuickWindow outer;outer.resize(700,500);NativeHostView view(outer.contentItem());view.setSize({600,400});
        QVERIFY(!view.initialized());QVERIFY(!view.start());QVERIFY(view.frameSize().isEmpty());
        for(int i=0;i<8;++i){view.setVisible(false);view.setSize({620.0+i,420.0});view.setVisible(true);}
        QVERIFY(!view.initialized());QCOMPARE(outer.contentItem()->childItems().size(),1);
    }
    void dynamicallyFocusedNativeContentReceivesKeysFromTheOuterWindow(){
#if !defined(QT_WAYLANDCOMPOSITOR_LIB)
        QSKIP("Native Wayland composition is not enabled in this build.");
#else
        QOpenGLContext probe;if(!probe.create())QSKIP("No OpenGL context; run native keyboard integration on the target desktop.");QOffscreenSurface surface;surface.setFormat(probe.format());surface.create();if(!surface.isValid() || !probe.makeCurrent(&surface))QSKIP("No usable OpenGL surface.");probe.doneCurrent();
        QTemporaryDir dir;QFile fixture(dir.filePath("subsurface-input.qml"));QVERIFY(fixture.open(QIODevice::WriteOnly));
        // Native browser fields acquire focus on click, after the real outer
        // window activates. An initially focused TextInput masks this path.
        QFile scene(QFINDTESTDATA("native_subsurface_input_scene.qml"));QVERIFY(scene.open(QIODevice::ReadOnly));fixture.write(scene.readAll());fixture.close();
        NativeAppOptions options;options.supported=true;options.checkGraphicsApi=false;options.runtimeDirectory=dir.path();options.profileRoot=dir.filePath("profile");NativeAppSession session(dir.filePath("items.json"),options);
        QQuickWindow outer;outer.resize(400,300);outer.show();outer.requestActivate();QVERIFY(QTest::qWaitForWindowExposed(&outer));QTRY_COMPARE(QGuiApplication::focusWindow(),&outer);NativeHostView view(outer.contentItem());view.setSize({300,200});view.setSession(&session);view.setProperty("sceneSource",QUrl::fromLocalFile(fixture.fileName()));view.start();QVERIFY(view.initialized());QTRY_COMPARE(view.frameSize(),QSize(300,200));
        QTest::mouseClick(&outer,Qt::LeftButton,Qt::NoModifier,{100,50});QVERIFY(view.hasActiveFocus());
        QKeyEvent latin(QEvent::KeyPress,Qt::Key_A,Qt::NoModifier,38,0x61,0,"a");QCoreApplication::sendEvent(&outer,&latin);QCOMPARE(session.status(),QString("Shell:65:0:a"));
        QKeyEvent unicode(QEvent::KeyPress,Qt::Key_unknown,Qt::NoModifier,0,0,0,QString::fromUtf8("Հայ"));QCoreApplication::sendEvent(&outer,&unicode);QCOMPARE(session.status(),QString("Shell:%1:0:Հայ").arg(int(Qt::Key_unknown)));
        QKeyEvent selectAll(QEvent::KeyPress,Qt::Key_A,Qt::ControlModifier,38,0x61,4,"a");QCoreApplication::sendEvent(&outer,&selectAll);QCOMPARE(session.status(),QString("Shell:65:%1:a").arg(int(Qt::ControlModifier)));
        // A second content click must retain a working nested focus chain.
        QTest::mouseClick(&outer,Qt::LeftButton,Qt::NoModifier,{140,70});QTest::keyClick(&outer,Qt::Key_Backspace);QCOMPARE(session.status(),QString("Shell:%1:0:%2").arg(int(Qt::Key_Backspace)).arg(QChar(8)));
#endif
    }
    void trimmingTheClientHeaderAlsoMapsPointerCoordinates(){
        QOpenGLContext probe;if(!probe.create())QSKIP("No OpenGL context; exercise the trim/input test on the target desktop.");QOffscreenSurface surface;surface.setFormat(probe.format());surface.create();if(!surface.isValid() || !probe.makeCurrent(&surface))QSKIP("No usable OpenGL surface.");probe.doneCurrent();
        QTemporaryDir dir;QFile fixture(dir.filePath("trim.qml"));QVERIFY(fixture.open(QIODevice::WriteOnly));QFile scene(QFileInfo(QStringLiteral(ISLAND_NATIVE_RENDERER_FIXTURE)).dir().filePath("native_header_scene.qml"));QVERIFY(scene.open(QIODevice::ReadOnly));fixture.write(scene.readAll());fixture.close();
        NativeAppOptions options;options.supported=true;options.checkGraphicsApi=false;options.runtimeDirectory=dir.path();options.profileRoot=dir.filePath("profile");NativeAppSession session(dir.filePath("items.json"),options);
        QQuickWindow outer;outer.resize(400,300);outer.show();QVERIFY(QTest::qWaitForWindowExposed(&outer));NativeHostView view(outer.contentItem());view.setSize({300,200});view.setTopInset(32);view.setSession(&session);view.setProperty("sceneSource",QUrl::fromLocalFile(fixture.fileName()));view.start();QVERIFY(view.initialized());QTRY_COMPARE(view.frameSize(),QSize(300,232));
        QTRY_COMPARE(outer.grabWindow().pixelColor(10,10),QColor("#245b32"));
        QTest::mouseClick(&outer,Qt::LeftButton,Qt::NoModifier,{100,50});QCOMPARE(session.status(),QString("Pointer:82"));
        QTest::mouseClick(&outer,Qt::RightButton,Qt::NoModifier,{100,50});QCOMPARE(session.status(),QString("Context:82"));
        QTest::mouseDClick(&outer,Qt::LeftButton,Qt::NoModifier,{120,60});QCOMPARE(session.status(),QString("Double:92"));
        view.setTopInset(0);QTRY_COMPARE(view.frameSize(),QSize(300,200));QTRY_COMPARE(outer.grabWindow().pixelColor(10,10),QColor("#dd3322"));
    }
    void unchangedNativeContentReusesTheLastFrame(){
        QOpenGLContext probe;
        if(!probe.create())QSKIP("Native rendering needs an OpenGL context.");
        QTemporaryDir dir;
        NativeAppOptions options;
        options.supported=true;options.checkGraphicsApi=false;
        options.runtimeDirectory=dir.path();options.profileRoot=dir.filePath("profile");
        NativeAppSession session(dir.filePath("config"),options);
        QQuickWindow outer;
        outer.resize(400,300);outer.show();
        QVERIFY(QTest::qWaitForWindowExposed(&outer));
        NativeHostView view(outer.contentItem());
        view.setSize({300,200});
        view.setSession(&session);
        const auto source=QFileInfo(QStringLiteral(ISLAND_NATIVE_RENDERER_FIXTURE)).dir().filePath("native_header_scene.qml");
        view.setProperty("sceneSource",QUrl::fromLocalFile(source));
        QSignalSpy frames(&view,&NativeHostView::frameReady);
        view.start();
        QTRY_COMPARE(outer.grabWindow().pixelColor(10,10),QColor("#dd3322"));
        QTest::qWait(100);
        const auto initial=frames.count();
        for(int i=0;i<4;++i){
            view.setVisible(false);
            QTest::qWait(20);
            view.setVisible(true);
            QTest::mouseMove(&outer,{100+i*5,50});
            QTest::qWait(50);
        }
        QCOMPARE(frames.count(),initial);
        QCOMPARE(outer.grabWindow().pixelColor(10,10),QColor("#dd3322"));
        // Let the hidden render target be reclaimed, then resize the client
        // while hidden. Both the restored pixels and the new size must arrive.
        view.setVisible(false);
        QTest::qWait(2200);
        view.setSize({330,220});
        view.setTopInset(32);
        view.setVisible(true);
        QTRY_COMPARE(view.frameSize(),QSize(330,252));
        QTRY_COMPARE(outer.grabWindow().pixelColor(10,10),QColor("#245b32"));
    }
    void guiFramesSurviveModeHidingAndDestroyBeforeTheServer(){
        QOpenGLContext probe;if(!probe.create())QSKIP("No OpenGL context in this build environment; run renderer integration on the target desktop.");
        QOffscreenSurface surface;surface.setFormat(probe.format());surface.create();if(!surface.isValid() || !probe.makeCurrent(&surface))QSKIP("No usable OpenGL surface.");probe.doneCurrent();
        QTemporaryDir dir;QFile fixture(dir.filePath("scene.qml"));QVERIFY(fixture.open(QIODevice::WriteOnly));
        QFile scene(QStringLiteral(ISLAND_NATIVE_RENDERER_FIXTURE));QVERIFY(scene.open(QIODevice::ReadOnly));fixture.write(scene.readAll());fixture.close();
        NativeAppOptions options;options.supported=true;options.checkGraphicsApi=false;options.runtimeDirectory=dir.path();options.profileRoot=dir.filePath("profiles");
        NativeAppSession session(dir.filePath("items.json"),options);
        QQuickWindow outer;outer.resize(700,500);outer.show();QVERIFY(QTest::qWaitForWindowExposed(&outer));
        auto view=std::make_unique<NativeHostView>(outer.contentItem());view->setSize({600,400});view->setSession(&session);view->setProperty("sceneSource",QUrl::fromLocalFile(fixture.fileName()));
        QSignalSpy frames(view.get(),&NativeHostView::frameReady);view->start();QVERIFY(view->initialized());QTRY_VERIFY_WITH_TIMEOUT(frames.size()>0,5000);QCOMPARE(view->frameSize(),QSize(600,400));
        QTRY_COMPARE(outer.grabWindow().pixelColor(10,10),QColor("#245b32"));
        QTest::mouseClick(&outer,Qt::LeftButton,Qt::NoModifier,{300,200});QTest::keyClick(&outer,Qt::Key_End);QTest::keyClick(&outer,Qt::Key_Backspace);QCOMPARE(session.status(),QString("Input:fixtur"));
        QTest::keyClick(&outer,Qt::Key_E);QCOMPARE(session.status(),QString("Input:fixture"));
        QVERIFY(!outer.findChild<QObject *>("isolatedNativeScene"));const auto first=frames.size();view->setVisible(false);QTest::qWait(120);QCOMPARE(frames.size(),first);
        view->setVisible(true);QTRY_COMPARE(outer.grabWindow().pixelColor(10,10),QColor("#245b32"));view->setSize({500,300});QTRY_COMPARE(view->frameSize(),QSize(500,300));
        for(int i=0;i<5;++i){const auto before=frames.size();outer.hide();QTest::qWait(50);QCOMPARE(frames.size(),before);outer.show();QVERIFY(QTest::qWaitForWindowExposed(&outer));QTRY_COMPARE(outer.grabWindow().pixelColor(10,10),QColor("#245b32"));}
        bool wrongThread=false;connect(&session,&NativeAppSession::changed,&session,[&]{wrongThread|=QThread::currentThread()!=qApp->thread();},Qt::DirectConnection);
        view.reset();QVERIFY(!wrongThread);QVERIFY(session.status().contains("GUI teardown marker"));QVERIFY(!session.running());
    }
};
int main(int argc,char **argv){QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);QGuiApplication app(argc,argv);NativeRendererTests tests;return QTest::qExec(&tests,argc,argv);}
#include "test_native_renderer.moc"
