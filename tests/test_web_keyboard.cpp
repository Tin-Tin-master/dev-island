#include "WebKeyboardGuard.h"
#include "NativeAppSession.h"
#include "AssistantSections.h"
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QKeyEvent>
#include <QTemporaryDir>
#include <QFile>
#include <QtTest>

class KeySink final:public QQuickItem {
public:
    using QQuickItem::QQuickItem;
    int presses=0,releases=0;QString text;quint32 scan=0,symbol=0;quint64 stamp=0;bool repeat=false;Qt::KeyboardModifiers modifiers;
    void keyPressEvent(QKeyEvent *e)override{++presses;text=e->text();scan=e->nativeScanCode();symbol=e->nativeVirtualKey();stamp=e->timestamp();repeat=e->isAutoRepeat();modifiers=e->modifiers();e->accept();}
    void keyReleaseEvent(QKeyEvent *e)override{++releases;e->accept();}
};
class WebKeyboardTests final:public QObject {
    Q_OBJECT
private slots:
    void backspaceEditsTheFocusedDelegateExactlyOnce(){
        QQuickWindow window;window.resize(400,200);QQmlEngine engine;QQmlComponent c(&engine);
        c.setData("import QtQuick\nTextInput {width:300;height:40;text: 'abc';focus:true}",QUrl());
        std::unique_ptr<QQuickItem> input(qobject_cast<QQuickItem *>(c.create()));QVERIFY2(input,qPrintable(c.errorString()));input->setParentItem(window.contentItem());
        WebKeyboardGuard guard(input.get());guard.setTarget(input.get());window.show();window.requestActivate();QVERIFY(QTest::qWaitForWindowExposed(&window));input->forceActiveFocus();QTRY_COMPARE(window.activeFocusItem(),input.get());
        input->setProperty("cursorPosition",3);QTest::keyClick(&window,Qt::Key_Backspace);QCOMPARE(input->property("text").toString(),QString("ab"));
        QTest::keyClick(&window,Qt::Key_Backspace);QCOMPARE(input->property("text").toString(),QString("a"));
        // A different native Qt field still receives its ordinary editing event.
        auto *other=new KeySink(window.contentItem());other->forceActiveFocus();QTest::keyClick(&window,Qt::Key_Backspace);QCOMPARE(other->presses,1);QCOMPARE(other->releases,1);QCOMPARE(input->property("text").toString(),QString("a"));
    }
    void nativeMetadataModifiersRepeatAndReleaseArePreserved(){
        QQuickWindow window;QQuickItem target(window.contentItem());KeySink delegate(&target);WebKeyboardGuard guard(&target);guard.setTarget(&target);
        window.show();window.requestActivate();QVERIFY(QTest::qWaitForWindowExposed(&window));delegate.forceActiveFocus();QTRY_COMPARE(window.activeFocusItem(),&delegate);
        QKeyEvent press(QEvent::KeyPress,Qt::Key_Backspace,Qt::ControlModifier,22,0xff08,4,QString(),true,1);press.setTimestamp(1234);
        QCoreApplication::sendEvent(&window,&press);QCOMPARE(delegate.presses,1);QCOMPARE(delegate.text,QString(QChar(8)));QCOMPARE(delegate.scan,22u);QCOMPARE(delegate.symbol,0xff08u);QCOMPARE(delegate.stamp,quint64(1234));QVERIFY(delegate.repeat);QCOMPARE(delegate.modifiers,Qt::ControlModifier);
        QKeyEvent release(QEvent::KeyRelease,Qt::Key_Backspace,Qt::ControlModifier);QCoreApplication::sendEvent(&window,&release);QCOMPARE(delegate.releases,1);
        // Synthetic/IME keys receive Linux's Backspace symbol when omitted.
        QKeyEvent synthetic(QEvent::KeyPress,Qt::Key_Backspace,Qt::NoModifier);QCoreApplication::sendEvent(&window,&synthetic);QCOMPARE(delegate.presses,2);QCOMPARE(delegate.symbol,0xff08u);
    }
    void clipboardShortcutsAreScopedToTheVisibleWebTarget(){
        QQuickWindow window;QQuickItem target(window.contentItem());KeySink delegate(&target),other(window.contentItem());WebKeyboardGuard guard(&target);guard.setTarget(&target);guard.setProperty("bridgeClipboard",true);
        QSignalSpy paste(&guard,&WebKeyboardGuard::pasteRequested),copy(&guard,&WebKeyboardGuard::copyRequested);
        window.show();window.requestActivate();QVERIFY(QTest::qWaitForWindowExposed(&window));delegate.forceActiveFocus();
        QTest::keyClick(&window,Qt::Key_V,Qt::ControlModifier);QCOMPARE(paste.size(),1);
        QTest::keyClick(&window,Qt::Key_C,Qt::ControlModifier);QCOMPARE(copy.size(),1);
        other.forceActiveFocus();QTest::keyClick(&window,Qt::Key_V,Qt::ControlModifier);QCOMPARE(paste.size(),1);
        guard.setVisible(false);delegate.forceActiveFocus();QTest::keyClick(&window,Qt::Key_V,Qt::ControlModifier);QCOMPARE(paste.size(),1);
    }
    void rendererPlansNeverRequestFloatingAndProfilesStayIndependent(){
        QTemporaryDir temp;QVERIFY(temp.isValid());
        for(const auto &service:{"chatgpt","openrouter","spotify-web","telegram-web","notion-web"}){
            auto options=NativeAppSession::webOptions(service,false,"/fixture/bin/dev-island");options.profileRoot=temp.filePath("profiles");
            NativeAppSession session("/fixture/items.json",options);session.setRole("panel");QVERIFY(session.isWebHost());QVERIFY(session.socketName().startsWith("di-web-"));
            const auto plan=session.launchPlan();QCOMPARE(plan["program"].toString(),QString("/fixture/bin/dev-island"));QCOMPARE(plan["arguments"].toStringList(),(QStringList{"--embedded-web-client",service}));QCOMPARE(plan["platform"].toString(),QString("wayland"));QCOMPARE(plan["display"].toString(),session.socketName());
            const auto panelProfile=session.profilePath();session.setRole("floating");QVERIFY(session.profilePath()!=panelProfile);
        }
        QString error;QVERIFY(!NativeAppSession::validateWebDisplay(temp.path(),"wayland-0",error));QVERIFY(!NativeAppSession::validateWebDisplay(temp.path(),"/tmp/di-web-0123456789abcdef",error));
        QFile fake(temp.filePath("di-web-0123456789abcdef"));QVERIFY(fake.open(QIODevice::WriteOnly));fake.close();QVERIFY(!NativeAppSession::validateWebDisplay(temp.path(),fake.fileName().section('/',-1),error));
        QVERIFY(!NativeAppSession::validWebService("https://other.invalid"));
    }
    void webSessionsKeepIdentityAndUserControlsWhichSectionsExist(){
        QTemporaryDir temp;AssistantSections sections(temp.filePath("items.json"),true);QVERIFY(!sections.webFor("assistant-chatgpt"));QVERIFY(sections.add("chatgpt"));
        auto *chat=sections.webFor("assistant-chatgpt");QVERIFY(chat);QCOMPARE(chat,sections.webFor("assistant-chatgpt"));QVERIFY(sections.add("openrouter"));auto *router=sections.webFor("assistant-openrouter");QVERIFY(router);QVERIFY(chat!=router);
        QVERIFY(sections.move("assistant-openrouter",-1));QCOMPARE(chat,sections.webFor("assistant-chatgpt"));QVERIFY(sections.add("claude-code"));QVERIFY(sections.terminalFor("assistant-claude-code"));QVERIFY(!sections.webFor("assistant-claude-code"));
        QVERIFY(sections.remove("assistant-openrouter"));QVERIFY(!sections.webFor("assistant-openrouter"));QCOMPARE(chat,sections.webFor("assistant-chatgpt"));
    }
};
QTEST_MAIN(WebKeyboardTests)
#include "test_web_keyboard.moc"
