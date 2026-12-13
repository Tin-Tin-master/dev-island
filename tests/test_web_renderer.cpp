#include "TerminalView.h"
#include "ServiceWebPolicy.h"
#include "SpotifyWebPolicy.h"
#include <QQmlComponent>
#include <QQmlEngine>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QQuickItem>
#include <QOpenGLContext>
#include <QOffscreenSurface>
#include <QProcess>
#include <QTemporaryDir>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QWheelEvent>
#include <QtWebEngineQuick/qtwebenginequickglobal.h>
#include <QtTest>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>

class OfflinePolicy:public QObject {
    Q_OBJECT
    Q_PROPERTY(QString service READ service CONSTANT)
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QUrl home READ home CONSTANT)
public:
    QString service()const{return "chatgpt";}QString title()const{return "Offline input fixture";}QUrl home()const{return QUrl("about:blank");}
    Q_INVOKABLE bool allowedNavigation(QUrl)const{return true;}
    Q_INVOKABLE QString origin(QUrl)const{return "Offline fixture";}
};
class WebRendererTests final:public QObject {
    Q_OBJECT
private slots:
    void actualWebComponentsResolveWithTheInstalledQt(){
        QQmlEngine engine;
        for(const auto &name:{"ServiceWebPane","SpotifyWebPane","EmbeddedWebWindow"}){
            QQmlComponent c(&engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/"+name+".qml"));
            QVERIFY2(c.isReady(),qPrintable(c.errorString()));
        }
    }
    void helperRefusesTheOuterDisplayWithoutCreatingConfiguration(){
        QTemporaryDir temp;QProcess child;auto env=QProcessEnvironment::systemEnvironment();env.insert("QT_QPA_PLATFORM","offscreen");env.insert("WAYLAND_DISPLAY","wayland-0");
        env.insert("XDG_CONFIG_HOME",temp.filePath("config"));env.insert("XDG_DATA_HOME",temp.filePath("data"));child.setProcessEnvironment(env);
        child.start(QStringLiteral(ISLAND_WEB_EXECUTABLE),{"--embedded-web-client","chatgpt"});QVERIFY(child.waitForFinished(15000));QCOMPARE(child.exitCode(),2);
        QVERIFY(child.readAllStandardError().contains("private Wayland display"));
        QDirIterator files(temp.path(),QDir::Files,QDirIterator::Subdirectories);QVERIFY(!files.hasNext());
    }
    void blankSignInPopupDoesNotReplaceTheServiceView(){
        OfflinePolicy policy;QQmlEngine engine;QQmlComponent component(&engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/ServiceWebPane.qml"));
        std::unique_ptr<QQuickItem> pane(qobject_cast<QQuickItem *>(component.createWithInitialProperties({{"policy",QVariant::fromValue(&policy)}})));
        QVERIFY2(pane,qPrintable(component.errorString()));
        engine.globalObject().setProperty("pane",engine.newQObject(pane.get()));
        auto result=engine.evaluate("let replaced=false;pane.openRequestedWindow({userInitiated:true,requestedUrl:'about:blank',openIn:function(){replaced=true;}});replaced");
        QVERIFY2(!result.isError(),qPrintable(result.toString()));QVERIFY(!result.toBool());
        QVERIFY(pane->property("message").toString().contains("sign-in"));
        result=engine.evaluate("pane.message='';let ignored=false;pane.openRequestedWindow({userInitiated:false,requestedUrl:'about:blank',openIn:function(){ignored=true;}});ignored");
        QVERIFY2(!result.isError(),qPrintable(result.toString()));QVERIFY(!result.toBool());QCOMPARE(pane->property("message").toString(),QString());
    }
    void backspaceWorksInRealChromiumInputTextareaAndContenteditable(){
        QOpenGLContext context;if(!context.create())QSKIP("No OpenGL context in this build sandbox; run the Chromium input test on the target desktop.");
        QOffscreenSurface surface;surface.create();if(!surface.isValid() || !context.makeCurrent(&surface))QSKIP("No usable OpenGL surface in this build sandbox.");context.doneCurrent();
        OfflinePolicy policy;QQmlEngine engine;QQmlComponent component(&engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/ServiceWebPane.qml"));
        std::unique_ptr<QQuickItem> pane(qobject_cast<QQuickItem *>(component.createWithInitialProperties({{"policy",QVariant::fromValue(&policy)}})));QVERIFY2(pane,qPrintable(component.errorString()));
        QQuickWindow window;window.resize(900,600);pane->setParentItem(window.contentItem());pane->setSize(window.size());window.show();window.requestActivate();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *web=pane->findChild<QQuickItem *>("serviceWebView");QVERIFY(web);
        // Only the test uses a local HTML fixture and JavaScript assertions.
        QVERIFY(QMetaObject::invokeMethod(web,"loadHtml",Q_ARG(QString,QString("<html><body><input id='i'><textarea id='t'></textarea><div id='e' contenteditable='true'></div></body></html>")),Q_ARG(QUrl,QUrl("file:///offline-fixture.html"))));
        engine.globalObject().setProperty("view",engine.newQObject(web));
        engine.globalObject().setProperty("fixtureReady",false);
        const auto ready=[&]{engine.evaluate("view.runJavaScript(\"!!document.getElementById('e')\",function(v){fixtureReady=v;})");return engine.globalObject().property("fixtureReady").toBool();};
        QTRY_VERIFY_WITH_TIMEOUT(ready(),15000);
        for(const auto &id:{"i","t","e"}){
            engine.globalObject().setProperty("focusedElement",QJSValue());
            engine.evaluate(QString("view.runJavaScript(\"document.getElementById('%1').focus();document.activeElement.id\",function(v){focusedElement=v;})").arg(id));
            QTRY_COMPARE_WITH_TIMEOUT(engine.globalObject().property("focusedElement").toString(),QString(id),5000);
            web->forceActiveFocus();
            for(const auto key:{Qt::Key_A,Qt::Key_B,Qt::Key_C})QTest::keyClick(&window,key);QTest::keyClick(&window,Qt::Key_Backspace);
            engine.globalObject().setProperty("result",QJSValue());
            const auto js=QString("view.runJavaScript(\"document.getElementById('%1').value ?? document.getElementById('%1').textContent\",function(value){result=value;})").arg(id);
            const auto value=[&]{engine.evaluate(js);return engine.globalObject().property("result").toString();};
            QTRY_COMPARE_WITH_TIMEOUT(value(),QString("ab"),5000);
        }
    }
    void realChromiumPageAcceptsMouseTypingAndWheelInput(){
        QOpenGLContext context;if(!context.create())QSKIP("No OpenGL context in this build sandbox; run the Chromium pointer test on the target desktop.");
        QOffscreenSurface surface;surface.create();if(!surface.isValid() || !context.makeCurrent(&surface))QSKIP("No usable OpenGL surface in this build sandbox.");context.doneCurrent();
        OfflinePolicy policy;QQmlEngine engine;QQmlComponent component(&engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/ServiceWebPane.qml"));
        std::unique_ptr<QQuickItem> pane(qobject_cast<QQuickItem *>(component.createWithInitialProperties({{"policy",QVariant::fromValue(&policy)}})));QVERIFY2(pane,qPrintable(component.errorString()));
        QQuickWindow window;window.resize(900,600);pane->setParentItem(window.contentItem());pane->setSize(window.size());window.show();window.requestActivate();QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *web=pane->findChild<QQuickItem *>("serviceWebView");QVERIFY(web);
        QVERIFY(QMetaObject::invokeMethod(web,"loadHtml",Q_ARG(QString,QString("<html><body style='margin:0;padding:20px;height:2400px'><input id='i' style='display:block;width:300px;height:40px;box-sizing:border-box'><button id='b' style='display:block;width:120px;height:40px;margin-top:20px' onclick='window.clicks=(window.clicks||0)+1'>Play</button></body></html>")),Q_ARG(QUrl,QUrl("file:///offline-fixture.html"))));
        engine.globalObject().setProperty("view",engine.newQObject(web));
        engine.globalObject().setProperty("fixtureValues",engine.newObject());
        const auto query=[&](const QString &javascript){
            const auto quoted=QString::fromUtf8(QJsonDocument(QJsonArray{javascript}).toJson(QJsonDocument::Compact).mid(1).chopped(1));
            engine.evaluate("view.runJavaScript("+quoted+",function(value){fixtureValues["+quoted+"]=value;})");
            return engine.globalObject().property("fixtureValues").property(javascript);
        };
        QTRY_VERIFY_WITH_TIMEOUT(query("!!document.getElementById('b')").toBool(),15000);
        QTest::mouseClick(&window,Qt::LeftButton,Qt::NoModifier,web->mapToScene(QPointF(60,100)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(query("window.clicks||0").toInt(),1,5000);
        QTest::mouseClick(&window,Qt::LeftButton,Qt::NoModifier,web->mapToScene(QPointF(60,40)).toPoint());
        for(const auto key:{Qt::Key_A,Qt::Key_B,Qt::Key_C})QTest::keyClick(&window,key);
        QTest::keyClick(&window,Qt::Key_Backspace);
        QTRY_COMPARE_WITH_TIMEOUT(query("document.getElementById('i').value").toString(),QString("ab"),5000);
        const auto point=web->mapToScene(QPointF(500,300));QTest::mouseMove(&window,point.toPoint());
        QWheelEvent wheel(point,window.mapToGlobal(point.toPoint()),QPoint(),QPoint(0,-480),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(&window,&wheel);
        QTRY_VERIFY_WITH_TIMEOUT(query("window.scrollY").toInt()>0,5000);
    }
};
int main(int argc,char **argv){QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);QtWebEngineQuick::initialize();QGuiApplication app(argc,argv);registerTerminalTypes();WebRendererTests tests;return QTest::qExec(&tests,argc,argv);}
#include "test_web_renderer.moc"
