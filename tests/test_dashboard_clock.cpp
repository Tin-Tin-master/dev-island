#include <QGuiApplication>
#include <QFileInfo>
#include <QDir>
#include <QDateTime>
#include <QPalette>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtTest>
#include <memory>

class DashboardClockTests final : public QObject {
    Q_OBJECT
private slots:
    void qrUsesOnlyTheTextSubmittedToTheCurrentView() {
        QQmlEngine engine;
        const auto path = QFileInfo(QStringLiteral(ISLAND_DASHBOARD_CLOCK_QML)).dir().filePath("DashboardQrCode.qml");
        QQmlComponent component(&engine, QUrl::fromLocalFile(path));
        if (component.errorString().contains("module \"org.kde.prison\" is not installed"))
            QSKIP("Optional KDE Prison QML plugin is unavailable in this standalone Qt installation.");
        const QVariantMap props{{"colorSet", QVariantMap{}}};
        std::unique_ptr<QObject> view(component.createWithInitialProperties(props));
        QVERIFY2(view, qPrintable(component.errorString()));
        auto *input = view->findChild<QObject *>("qrInput");
        auto *button = view->findChild<QObject *>("qrGenerate");
        auto *image = view->findChild<QObject *>("qrImage");
        QVERIFY(input && button && image);
        QCOMPARE(image->property("content").toString(), QString());
        input->setProperty("text", "https://example.org/");
        QCOMPARE(image->property("content").toString(), QString());
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QCOMPARE(image->property("content").toString(), QString("https://example.org/"));
        QVERIFY(image->property("minimumWidth").toInt() > 0);
        view.reset(component.createWithInitialProperties(props));
        QVERIFY(view);
        QCOMPARE(view->property("payload").toString(), QString());
    }

    void formatsFollowPreferencesAndIdleClockStops() {
        QTest::failOnWarning(QRegularExpression(".*(TypeError|ReferenceError|Binding loop).*"));
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(ISLAND_DASHBOARD_CLOCK_QML)));
        QVariantMap appearance{{"mainClockVisible",true},{"mainClockStyle","digital"},
            {"mainClock24Hour",true},{"mainClockSeconds",false},{"mainClockDate",true}};
        const QVariantMap colors{{"base",QColor("#121416")},{"mid",QColor("#30343a")},
            {"text",QColor("#eeeeee")},{"highlight",QColor("#b9e3cf")},{"placeholderText",QColor("#9a9fa6")}};
        QQuickWindow window;window.resize(300,130);
        std::unique_ptr<QQuickItem> clock(qobject_cast<QQuickItem *>(component.createWithInitialProperties(
            {{"appearance",appearance},{"colorSet",colors},{"active",false}})));
        QVERIFY2(clock,qPrintable(component.errorString()));
        clock->setParentItem(window.contentItem());clock->setSize(QSizeF(260,100));
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto sample=QDateTime(QDate(2026,11,28),QTime(13,5,6));
        QVERIFY(clock->setProperty("now",sample));
        QCOMPARE(clock->property("timeText").toString(),QString("13:05"));
        QVERIFY(!clock->property("dateText").toString().isEmpty());
        QVERIFY(!clock->property("ticking").toBool());
        QVERIFY(clock->property("tickInterval").toInt()>1000);

        appearance["mainClock24Hour"]=false;appearance["mainClockSeconds"]=true;
        QVERIFY(clock->setProperty("appearance",appearance));
        QVERIFY(clock->setProperty("now",sample));
        QCOMPARE(clock->property("timeText").toString(),QString("1:05:06 PM"));
        QVERIFY(clock->property("tickInterval").toInt()<=1000);
        appearance["mainClockStyle"]="analog";appearance["mainClockDate"]=false;
        QVERIFY(clock->setProperty("appearance",appearance));
        QCOMPARE(clock->property("clockStyle").toString(),QString("analog"));
        QVERIFY(clock->property("dateText").toString().isEmpty());
        QVERIFY(clock->setProperty("active",true));QTRY_VERIFY(clock->property("ticking").toBool());
        appearance["mainClockVisible"]=false;QVERIFY(clock->setProperty("appearance",appearance));
        QTRY_VERIFY(!clock->property("ticking").toBool());
        appearance["mainClockVisible"]=true;appearance["mainClockStyle"]="compact";
        QVERIFY(clock->setProperty("appearance",appearance));QTRY_VERIFY(clock->property("ticking").toBool());
        QCOMPARE(clock->property("clockStyle").toString(),QString("compact"));
        QVERIFY(clock->setProperty("active",false));QVERIFY(!clock->property("ticking").toBool());
    }
};
QTEST_MAIN(DashboardClockTests)
#include "test_dashboard_clock.moc"
