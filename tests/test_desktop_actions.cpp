#include "DesktopActions.h"
#include <QList>
#include <QSignalSpy>
#include <QtTest>
#include <memory>

struct FakeDesktopBus {
    struct Pending {DesktopActionRequest request;DesktopActions::Completion complete;};
    QList<Pending> pending;
    DesktopActions::Transport transport(){return [this](const DesktopActionRequest &request,DesktopActions::Completion complete){pending.append({request,std::move(complete)});};}
    void reply(DesktopActionReply result){QVERIFY(!pending.isEmpty());auto call=pending.takeFirst();call.complete(std::move(result));}
};

class DesktopActionTests final:public QObject {
    Q_OBJECT
private slots:
    void constructionDoesNotRequestAnySessionAction(){
        FakeDesktopBus bus;DesktopActions actions(nullptr,bus.transport());
        QVERIFY(bus.pending.isEmpty());QVERIFY(!actions.busy());QVERIFY(!actions.canHibernate());QVERIFY(!actions.capabilitiesReady());
    }
    void screenLockUsesTheDesktopScreenSaverAndSerializesActions(){
        FakeDesktopBus bus;DesktopActions actions(nullptr,bus.transport());QSignalSpy accepted(&actions,&DesktopActions::actionAccepted);
        QVERIFY(actions.requestLock());QVERIFY(actions.busy());QVERIFY(!actions.requestLogout());QCOMPARE(bus.pending.size(),1);
        const auto request=bus.pending.first().request;
        QCOMPARE(request.bus,DesktopActionRequest::SessionBus);QCOMPARE(request.service,QString("org.freedesktop.ScreenSaver"));
        QCOMPARE(request.path,QString("/ScreenSaver"));QCOMPARE(request.interface,QString("org.freedesktop.ScreenSaver"));QCOMPARE(request.method,QString("Lock"));QVERIFY(request.arguments.isEmpty());
        bus.reply({true,{},{}});QVERIFY(!actions.busy());QVERIFY(!actions.hasError());QCOMPARE(accepted.size(),1);
        QCOMPARE(accepted.first().first().toString(),QString("lock"));
    }
    void logoutAlwaysRequestsPlasmasConfirmationPrompt(){
        FakeDesktopBus bus;DesktopActions actions(nullptr,bus.transport());
        QVERIFY(actions.requestLogout());QCOMPARE(bus.pending.size(),1);
        const auto request=bus.pending.first().request;
        QCOMPARE(request.bus,DesktopActionRequest::SessionBus);QCOMPARE(request.service,QString("org.kde.LogoutPrompt"));
        QCOMPARE(request.path,QString("/LogoutPrompt"));QCOMPARE(request.interface,QString("org.kde.LogoutPrompt"));QCOMPARE(request.method,QString("promptLogout"));QVERIFY(request.arguments.isEmpty());
        bus.reply({false,{},"The desktop prompt is unavailable"});QVERIFY(!actions.busy());QVERIFY(actions.hasError());
        QVERIFY(actions.status().contains("The desktop prompt is unavailable"));
        // A failed prompt is never followed by an unconfirmed fallback logout.
        QVERIFY(bus.pending.isEmpty());
    }
    void hibernateCapabilityCheckIsReadOnlyAndCanBeChallenged(){
        FakeDesktopBus bus;DesktopActions actions(nullptr,bus.transport());
        actions.refresh();actions.refresh();QCOMPARE(bus.pending.size(),1);QVERIFY(!actions.busy());
        const auto request=bus.pending.first().request;
        QCOMPARE(request.bus,DesktopActionRequest::SystemBus);QCOMPARE(request.service,QString("org.freedesktop.login1"));QCOMPARE(request.path,QString("/org/freedesktop/login1"));
        QCOMPARE(request.interface,QString("org.freedesktop.login1.Manager"));QCOMPARE(request.method,QString("CanHibernate"));QVERIFY(request.arguments.isEmpty());
        bus.reply({true,"challenge",{}});QVERIFY(actions.capabilitiesReady());QVERIFY(actions.canHibernate());QVERIFY(actions.hibernateReason().contains("Authentication"));QVERIFY(bus.pending.isEmpty());
    }
    void hibernateRechecksPolicyAndAllowsInteractiveAuthentication(){
        FakeDesktopBus bus;DesktopActions actions(nullptr,bus.transport());QSignalSpy accepted(&actions,&DesktopActions::actionAccepted);
        actions.refresh();bus.reply({true,"yes",{}});QVERIFY(actions.canHibernate());
        QVERIFY(actions.requestHibernate());QVERIFY(actions.busy());QCOMPARE(bus.pending.size(),1);QCOMPARE(bus.pending.first().request.method,QString("CanHibernate"));
        actions.refresh();QCOMPARE(bus.pending.size(),1);
        bus.reply({true,"challenge",{}});QCOMPARE(bus.pending.size(),1);
        const auto request=bus.pending.first().request;
        QCOMPARE(request.bus,DesktopActionRequest::SystemBus);QCOMPARE(request.method,QString("Hibernate"));QCOMPARE(request.arguments.size(),1);
        QCOMPARE(request.arguments.first().metaType().id(),int(QMetaType::Bool));QVERIFY(request.arguments.first().toBool());
        bus.reply({true,{},{}});QVERIFY(!actions.busy());QVERIFY(!actions.hasError());QCOMPARE(accepted.size(),1);QVERIFY(bus.pending.isEmpty());
    }
    void hibernateNeverBypassesUnsupportedOrInhibitedStates_data(){
        QTest::addColumn<QString>("capability");
        for(const auto *value:{"no","na","inhibited","inhibitor-blocked","challenge-inhibitor-blocked","unknown",""})QTest::newRow(value[0]?value:"empty")<<QString::fromLatin1(value);
    }
    void hibernateNeverBypassesUnsupportedOrInhibitedStates(){
        QFETCH(QString,capability);
        FakeDesktopBus bus;DesktopActions actions(nullptr,bus.transport());
        QVERIFY(actions.requestHibernate());bus.reply({true,capability,{}});
        QVERIFY(!actions.busy());QVERIFY(!actions.canHibernate());QVERIFY(actions.hasError());QVERIFY(!actions.status().isEmpty());QVERIFY(bus.pending.isEmpty());
    }
    void hibernateReportsCapabilityAndActionErrors(){
        FakeDesktopBus bus;DesktopActions actions(nullptr,bus.transport());
        QVERIFY(actions.requestHibernate());bus.reply({false,{},"logind unavailable"});
        QVERIFY(!actions.busy());QVERIFY(actions.hasError());QVERIFY(actions.status().contains("logind unavailable"));QVERIFY(bus.pending.isEmpty());
        QVERIFY(actions.requestHibernate());bus.reply({true,"yes",{}});bus.reply({false,{},"Authorization cancelled"});
        QVERIFY(!actions.busy());QVERIFY(actions.hasError());QVERIFY(actions.status().contains("Authorization cancelled"));QVERIFY(bus.pending.isEmpty());
    }
    void staleCapabilityRepliesAndDestroyedOwnersAreIgnored(){
        FakeDesktopBus bus;auto actions=std::make_unique<DesktopActions>(nullptr,bus.transport());
        actions->refresh();QCOMPARE(bus.pending.size(),1);
        QVERIFY(actions->requestHibernate());QCOMPARE(bus.pending.size(),2);
        // This earlier availability result must not cancel/authorize the new request.
        bus.reply({true,"no",{}});QVERIFY(actions->busy());QCOMPARE(bus.pending.size(),1);
        bus.reply({true,"yes",{}});QCOMPARE(bus.pending.size(),1);QCOMPARE(bus.pending.first().request.method,QString("Hibernate"));
        actions.reset();bus.reply({true,{},{}});QVERIFY(bus.pending.isEmpty());
    }
};
QTEST_GUILESS_MAIN(DesktopActionTests)
#include "test_desktop_actions.moc"
