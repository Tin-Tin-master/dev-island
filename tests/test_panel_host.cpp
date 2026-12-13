#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlListReference>
#include <QDir>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtTest>
#include "PanelInputWindow.h"
#include "PanelTools.h"
#include "PointerPresence.h"
#include <memory>

class HostTests : public QObject {
    Q_OBJECT
    QQmlEngine *engine = nullptr;
    QQuickWindow *scene = nullptr;
    QQuickItem *row = nullptr;
    QQuickItem *widget = nullptr;
    QObject *view = nullptr;
    QObject *host = nullptr;
    QObject *session = nullptr;
    QQuickItem *grid = nullptr;
    QPoint nativePoint() {
        QElapsedTimer timer;timer.start();
        while(host && host->property("geometryActive").toBool()
              && (!host->property("transferReady").toBool() || widget->mapToScene(QPointF()).y()<44)
              && timer.elapsed()<1200)QTest::qWait(10);
        scene->grabWindow();
        return widget->mapToScene(QPointF(20,widget->height()/2)).toPoint();
    }
    QQuickItem *findVisual(QQuickItem *item, const QString &name) {
        if (item->objectName() == name) return item;
        for (auto *child : item->childItems()) if (auto *found = findVisual(child, name)) return found;
        return nullptr;
    }
    void click(const char *name) {
        QQuickItem *item = nullptr;
        QTRY_VERIFY((item = findVisual(scene->contentItem(), QLatin1String(name))) != nullptr);
        QTRY_VERIFY(item->width() > 0 && item->height() > 0);
        for(auto *parent=item->parentItem();parent;parent=parent->parentItem()) {
            if(parent->metaObject()->indexOfProperty("contentY")<0)continue;
            const auto top=item->mapToItem(parent,QPointF()).y();
            const auto bottom=top+item->height();
            auto offset=parent->property("contentY").toReal();
            if(bottom>parent->height())offset+=bottom-parent->height()+4;
            if(top<0)offset+=top-4;
            parent->setProperty("contentY",qBound(0.0,offset,qMax(0.0,parent->property("contentHeight").toReal()-parent->height())));
        }
        QCoreApplication::processEvents();
        QVERIFY(!scene->grabWindow().isNull());
        QTest::mouseClick(scene, Qt::LeftButton, Qt::NoModifier,
            item->mapToScene(QPointF(std::min(item->width() / 2, 20.0), item->height() / 2)).toPoint());
    }
private slots:
    void nativeFitLengthAndAppletInputReturnAfterEachDrawerCycle() {
        scene->setProperty("nativePreferredWidth", 540);
        scene->setProperty("emulatePanelLength", true);
        host->setProperty("targetWidth", 720);
        QTRY_COMPARE(scene->width(), 540);
        QTest::mouseClick(scene, Qt::LeftButton, Qt::NoModifier, nativePoint());
        QCOMPARE(scene->property("nativeClicks").toInt(), 1);
        QVERIFY(!session->property("opened").toBool());
        QTest::mouseClick(scene, Qt::RightButton, Qt::NoModifier, {480, 20});
        QVERIFY(!session->property("opened").toBool());
        QTest::mouseClick(scene, Qt::LeftButton, Qt::NoModifier, {480, 20});
        QTRY_VERIFY(host->property("surfaceShown").toBool());
        QTRY_COMPARE(scene->width(), 720);
        scene->setProperty("nativePreferredWidth", 588);
        QCOMPARE(scene->width(), 720);
        QVERIFY(QMetaObject::invokeMethod(session,"close"));
        QTRY_COMPARE(scene->width(), 588);
        QVERIFY(scene->property("requestedPanelFill").toBool());
        QCOMPARE(scene->property("requestedPanelWidth").toReal(), 588.);
    }
    void hiddenNativeRowKeepsAppletsAndRestoresBindings() {
        scene->setProperty("nativeGridOpacity",0.82);
        QCOMPARE(grid->opacity(),0.82);
        const auto nativeParent=widget->parentItem();
        const auto secondOpacity=scene->property("secondOpacity").toReal();
        host->setProperty("hideNativePanel",true);
        session->setProperty("pinned",true);
        QVERIFY(QMetaObject::invokeMethod(session,"open"));
        QTRY_VERIFY(host->property("surfaceShown").toBool());
        QTRY_COMPARE(grid->opacity(),0.0);
        QVERIFY(!grid->isEnabled());
        QCOMPARE(widget->parentItem(),nativeParent);
        QCOMPARE(widget->property("retainedConfig").toString(),QString("original-calendar-config"));
        // A programmatic dashboard activation still reaches the native applet.
        PanelTools tools;tools.setLayout(grid);tools.refresh();QVERIFY(!tools.items().isEmpty());
        QVERIFY(tools.activate(tools.items().first().toMap()["id"].toString()));
        QTRY_COMPARE(scene->property("nativeClicks").toInt(),1);
        host->setProperty("nativePopupOpen",true);QTRY_VERIFY(grid->isEnabled());
        host->setProperty("nativePopupOpen",false);QTRY_VERIFY(!grid->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(session,"close"));
        QTRY_VERIFY(!host->property("layoutLeaseActive").toBool());
        QTRY_COMPARE(grid->opacity(),0.82);QVERIFY(grid->isEnabled());
        scene->setProperty("nativeGridOpacity",0.61);QCOMPARE(grid->opacity(),0.61);
        QCOMPARE(scene->property("secondOpacity").toReal(),secondOpacity);
        QVERIFY(QMetaObject::invokeMethod(session,"open"));QTRY_COMPARE(grid->opacity(),0.0);
        host->setProperty("attached",false);QTRY_COMPARE(grid->opacity(),0.61);QVERIFY(grid->isEnabled());
    }
    void initTestCase() { registerPointerTypes();qmlRegisterType<PanelInputWindow>("DevIslandTests", 1, 0, "PanelInputWindow"); }
    void init() {
        engine = new QQmlEngine;
        QQmlComponent component(engine, QUrl::fromLocalFile(QStringLiteral(ISLAND_HOST_FIXTURE)));
        auto *object = component.create();
        QVERIFY2(object, qPrintable(component.errorString()));
        scene = qobject_cast<QQuickWindow *>(object); QVERIFY(scene);
        row = qvariant_cast<QQuickItem *>(scene->property("nativeRow")); QVERIFY(row);
        widget = qvariant_cast<QQuickItem *>(scene->property("nativeWidget")); QVERIFY(widget);
        grid = qvariant_cast<QQuickItem *>(scene->property("nativeGrid")); QVERIFY(grid);
        session = qvariant_cast<QObject *>(scene->property("sessionObject")); QVERIFY(session);
        view = qvariant_cast<QObject *>(scene->property("fakeView")); QVERIFY(view);
        QVariant result;
        QVERIFY(QMetaObject::invokeMethod(scene, "createHost", Q_RETURN_ARG(QVariant, result)));
        host = qvariant_cast<QObject *>(result); QVERIFY(host);
        QCOMPARE(host->parent(), scene); // visual reparenting must not transfer QObject ownership
        QCoreApplication::processEvents();
        QVERIFY(QTest::qWaitForWindowExposed(scene));
        QTest::mouseMove(scene,QPoint(-20,-20));
        QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(scene,&leave);
    }
    void cleanup() { delete scene; delete engine; scene = nullptr; engine = nullptr; }
    void dashboardPanelCardsActivateTheirRealNativeWidgets(){
        session->setProperty("pinned",true);session->setProperty("opened",true);nativePoint();
        PanelTools tools;tools.setLayout(grid);QCOMPARE(tools.items().size(),2);const auto owner=widget->parentItem();
        int activated=0;for(const auto &entry:tools.items()){QVERIFY(tools.activate(entry.toMap().value("id").toString()));++activated;QTRY_COMPARE(scene->property("nativeClicks").toInt()+scene->property("secondClicks").toInt(),activated);}QCOMPARE(scene->property("nativeClicks").toInt(),1);QCOMPARE(scene->property("secondClicks").toInt(),1);QCOMPARE(widget->parentItem(),owner);QCOMPARE(widget->height(),44.);
        tools.setLayout(nullptr);QVERIFY(tools.items().isEmpty());QVERIFY(!tools.activate("missing"));QCOMPARE(widget->parentItem(),owner);
    }
    void expandedPanelDoesNotPaintPlasmasIndependentFocusFrame(){
        scene->setProperty("emulateFocusIndicator",true);
        auto *indicator=qvariant_cast<QQuickItem *>(scene->property("nativeFocusIndicator"));QVERIFY(indicator);
        QCOMPARE(indicator->opacity(),0.76);
        session->setProperty("pinned",true);session->setProperty("opened",true);
        QTRY_VERIFY(host->property("surfaceShown").toBool());
        QCOMPARE(indicator->opacity(),0.0);
        const auto image=scene->grabWindow();QVERIFY(!image.isNull());
        QVERIFY(image.pixelColor(2,scene->height()/2)!=QColor("#909c99"));
        host->setProperty("attached",false);QTRY_COMPARE(indicator->opacity(),0.76);
        scene->setProperty("nativeFocusOpacity",0.42);QCOMPARE(indicator->opacity(),0.42);
        host->setProperty("attached",true);QTRY_COMPARE(indicator->opacity(),0.0);
        delete host;host=nullptr;QCOMPARE(indicator->opacity(),0.42);
    }
    void coucouRevealWaitsForTheCommittedSurface(){
        scene->setProperty("holdSurfaceConfigure",true);session->setProperty("pinned",true);
        host->setProperty("animationsEnabled",true);host->setProperty("coucouMotion",true);
        session->setProperty("opened",true);QTRY_COMPARE(view->property("thickness").toInt(),284);
        auto *motion=host->findChild<QObject *>("panelCoucouMotion");QVERIFY(motion);
        QTest::qWait(220);QVERIFY(!host->property("surfaceShown").toBool());
        QCOMPARE(motion->property("value").toDouble(),0.0);
        QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));
        QTRY_VERIFY(host->property("surfaceShown").toBool());
        QTRY_VERIFY(motion->property("value").toDouble()>0.02);
        QVERIFY(motion->property("value").toDouble()<0.95);
        QTRY_VERIFY_WITH_TIMEOUT(!motion->property("running").toBool(),2000);
        QCOMPARE(motion->property("value").toDouble(),1.0);
    }
    void hiddenNativeRowFadesWithTheDrawerAcrossDelayedConfigure() {
        scene->setProperty("nativeGridOpacity", 0.8);
        scene->setProperty("holdSurfaceConfigure", true);
        host->setProperty("hideNativePanel", true);
        host->setProperty("animationsEnabled", true);
        host->setProperty("coucouMotion", true);
        session->setProperty("pinned", true);
        session->setProperty("opened", true);
        QTRY_COMPARE(view->property("thickness").toInt(), 284);
        QCOMPARE(grid->height(), 44.0);
        QCOMPARE(grid->opacity(), 0.8);

        QVERIFY(QMetaObject::invokeMethod(scene, "commitSurfaceSize"));
        QTRY_VERIFY(host->property("surfaceShown").toBool());
        auto *motion = host->findChild<QObject *>("panelCoucouMotion");
        QVERIFY(motion);
        QVERIFY(QMetaObject::invokeMethod(motion, "jump", Q_ARG(double, 0.5)));
        QCOMPARE(grid->opacity(), 0.4);
        session->setProperty("opened", false);
        QTRY_COMPARE(view->property("thickness").toInt(), 44);
        QCOMPARE(scene->height(), 284);
        QCOMPARE(grid->opacity(), 0.8);
        QVERIFY(QMetaObject::invokeMethod(scene, "commitSurfaceSize"));
        QTRY_VERIFY(!host->property("layoutLeaseActive").toBool());
        scene->setProperty("nativeGridOpacity", 0.7);
        QCOMPARE(grid->opacity(), 0.7);
    }
    void instantCollapseAlsoWaitsBeforeRestoringTheNativeBackground(){
        scene->setProperty("holdSurfaceConfigure",true);scene->setProperty("emulateNativeBackground",true);
        session->setProperty("pinned",true);session->setProperty("opened",true);
        QTRY_COMPARE(view->property("thickness").toInt(),284);QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));
        QTRY_VERIFY(host->property("surfaceShown").toBool());
        auto *plasmoid=qvariant_cast<QObject *>(row->property("plasmoid"));QVERIFY(plasmoid);
        session->setProperty("opened",false);QCOMPARE(view->property("thickness").toInt(),44);
        QCOMPARE(scene->height(),284);QCOMPARE(plasmoid->property("backgroundHints").toInt(),0);
        QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));
        QTRY_COMPARE(plasmoid->property("backgroundHints").toInt(),7);
    }
    void revealedDrawerClipsPaintWithoutResizingItsContents(){
        session->setProperty("pinned",true);host->setProperty("animationsEnabled",true);host->setProperty("coucouMotion",true);
        session->setProperty("opened",true);QTRY_VERIFY(host->property("surfaceShown").toBool());
        auto *motion=host->findChild<QObject *>("panelCoucouMotion");QVERIFY(motion);
        auto *loader=findVisual(scene->contentItem(),"nativeDrawerLoader");QVERIFY(loader);
        auto *body=qvariant_cast<QQuickItem *>(loader->property("item"));QVERIFY(body);
        const auto expandedContentSize=body->size();
        QQmlComponent component(engine);component.setData("import QtQuick\nRectangle { x:400;y:180;width:80;height:20;color:\"magenta\";z:100 }",QUrl());
        std::unique_ptr<QQuickItem> probe(qobject_cast<QQuickItem *>(component.create()));QVERIFY2(probe,qPrintable(component.errorString()));probe->setParentItem(body);
        QVERIFY(QMetaObject::invokeMethod(motion,"jump",Q_ARG(double,0.0)));
        const auto compact=scene->grabWindow();QVERIFY(!compact.isNull());QCOMPARE(compact.pixelColor(scene->width()/2,20),host->property("backgroundColor").value<QColor>());
        QVERIFY(QMetaObject::invokeMethod(motion,"jump",Q_ARG(double,0.25)));
        QCOMPARE(body->size(),expandedContentSize);
        const auto point=probe->mapToScene(QPointF(10,10)).toPoint();
        QVERIFY(point.y()>loader->parentItem()->height());
        const auto clipped=scene->grabWindow();QVERIFY(!clipped.isNull());QCOMPARE(clipped.pixelColor(point),QColor(Qt::white));
        QVERIFY(QMetaObject::invokeMethod(motion,"jump",Q_ARG(double,1.0)));
        QCOMPARE(body->size(),expandedContentSize);
        const auto shown=scene->grabWindow();QVERIFY(!shown.isNull());QCOMPARE(shown.pixelColor(point),QColor(Qt::magenta));
    }
    void nativeBackgroundCannotReturnBeforeTheSurfaceActuallyCollapses(){
        QTest::failOnWarning(QRegularExpression(".*(TypeError|ReferenceError|Binding loop).*"));
        scene->setProperty("holdSurfaceConfigure",true);scene->setProperty("emulateNativeBackground",true);session->setProperty("pinned",true);host->setProperty("animationsEnabled",true);host->setProperty("coucouMotion",true);
        session->setProperty("opened",true);QTRY_COMPARE(view->property("thickness").toInt(),284);QCOMPARE(scene->height(),44);QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_VERIFY(host->property("surfaceShown").toBool());
        auto *motion=host->findChild<QObject *>("panelCoucouMotion");QVERIFY(motion);QTRY_VERIFY_WITH_TIMEOUT(!motion->property("running").toBool(),2000);
        auto *plasmoid=qvariant_cast<QObject *>(row->property("plasmoid"));QVERIFY(plasmoid);QCOMPARE(plasmoid->property("backgroundHints").toInt(),0);QCOMPARE(widget->height(),44.);
        session->setProperty("opened",false);QTRY_COMPARE_WITH_TIMEOUT(view->property("thickness").toInt(),44,1500);QCOMPARE(scene->height(),284);
        // PanelView's request and Wayland's actual size are deliberately different here.
        // Restoring the native SVG/app-height binding now painted the oversized grey frame.
        QCOMPARE(plasmoid->property("backgroundHints").toInt(),0);QCOMPARE(widget->height(),44.);QCOMPARE(grid->height(),44.);
        auto *drop=qvariant_cast<QQuickItem *>(scene->property("nativeDropArea"));QVERIFY(drop);auto *anchors=qvariant_cast<QObject *>(drop->property("anchors"));QVERIFY(anchors);QCOMPARE(anchors->property("bottomMargin").toReal(),0.);
        const auto image=scene->grabWindow();QVERIFY(!image.isNull());QVERIFY(image.pixelColor(scene->width()/2,160)!=QColor("#909c99"));
        QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_COMPARE(scene->height(),44);QTRY_COMPARE(plasmoid->property("backgroundHints").toInt(),7);
        view->setProperty("thickness",52);QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_COMPARE(widget->height(),52.);QTRY_COMPARE(grid->height(),52.);
    }
    void plasmaThicknessEditSurvivesNextDrawerCycle() {
        QCOMPARE(host->property("compactControlWidth").toInt(), 124);
        host->setProperty("attached", false); // Edit Mode releases the Island.
        view->setProperty("thickness", 60);
        host->setProperty("attached", true);
        QTRY_COMPARE(host->property("barHeight").toInt(), 60);
        QCOMPARE(host->property("compactControlWidth").toInt(), 169);
        session->setProperty("pinned", true);
        session->setProperty("opened", true);
        QTRY_VERIFY(host->property("surfaceShown").toBool());
        QCOMPARE(view->property("thickness").toInt(), 300);
        QTRY_COMPARE(widget->height(), 60.);
        session->setProperty("opened", false);
        QTRY_COMPARE(view->property("thickness").toInt(), 60);
        QTRY_VERIFY(!host->property("layoutLeaseActive").toBool());
        view->setProperty("thickness", 32);
        QTRY_COMPARE(host->property("barHeight").toInt(), 32);
        QCOMPARE(host->property("compactControlWidth").toInt(), 96);
    }
    void floatingPanelInsetsAndChangedMarginsDoNotKeepThePaintLease(){
        scene->setProperty("surfaceInset",16);scene->setProperty("holdSurfaceConfigure",true);scene->setProperty("emulateNativeBackground",true);session->setProperty("pinned",true);host->setProperty("animationsEnabled",true);host->setProperty("coucouMotion",true);
        QCOMPARE(scene->height(),60);session->setProperty("opened",true);QTRY_COMPARE(view->property("thickness").toInt(),284);QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_VERIFY(host->property("surfaceShown").toBool());
        scene->setProperty("surfaceInset",24);session->setProperty("opened",false);QTRY_COMPARE_WITH_TIMEOUT(view->property("thickness").toInt(),44,1500);QCOMPARE(scene->height(),308);
        auto *plasmoid=qvariant_cast<QObject *>(row->property("plasmoid"));QVERIFY(plasmoid);QCOMPARE(plasmoid->property("backgroundHints").toInt(),0);QCOMPARE(widget->height(),44.);
        QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_COMPARE(scene->height(),68);QTRY_VERIFY(!host->property("retiring").toBool());QCOMPARE(plasmoid->property("backgroundHints").toInt(),7);QCOMPARE(widget->height(),44.);
    }
    void reopeningDuringADeferredCollapseDoesNotRestoreTheNativeBackground(){
        scene->setProperty("holdSurfaceConfigure",true);session->setProperty("pinned",true);host->setProperty("animationsEnabled",true);host->setProperty("coucouMotion",true);session->setProperty("opened",true);QTRY_COMPARE(view->property("thickness").toInt(),284);QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_VERIFY(host->property("surfaceShown").toBool());
        session->setProperty("opened",false);QTRY_COMPARE_WITH_TIMEOUT(view->property("thickness").toInt(),44,1500);QTRY_VERIFY(host->property("retiring").toBool());
        auto *plasmoid=qvariant_cast<QObject *>(row->property("plasmoid"));QVERIFY(plasmoid);QSignalSpy hints(plasmoid,SIGNAL(backgroundHintsChanged()));session->setProperty("opened",true);QTRY_COMPARE(view->property("thickness").toInt(),284);QVERIFY(!host->property("retiring").toBool());QCOMPARE(hints.size(),0);QCOMPARE(plasmoid->property("backgroundHints").toInt(),0);
        // The old collapse configure arrives after the new open request.
        scene->setProperty("committedThickness",44);QTest::qWait(50);QCOMPARE(plasmoid->property("backgroundHints").toInt(),0);QCOMPARE(widget->height(),44.);
        QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_VERIFY(host->property("surfaceShown").toBool());QCOMPARE(widget->height(),44.);session->setProperty("opened",false);QTRY_COMPARE_WITH_TIMEOUT(view->property("thickness").toInt(),44,1500);QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_VERIFY(!host->property("layoutLeaseActive").toBool());QCOMPARE(plasmoid->property("backgroundHints").toInt(),7);
    }
    void hidingAndDetachingWhileAwaitingConfigureReleaseTheirOwnBindings(){
        scene->setProperty("holdSurfaceConfigure",true);session->setProperty("pinned",true);host->setProperty("animationsEnabled",true);host->setProperty("coucouMotion",true);session->setProperty("opened",true);QTRY_COMPARE(view->property("thickness").toInt(),284);QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_VERIFY(host->property("surfaceShown").toBool());session->setProperty("opened",false);QTRY_COMPARE_WITH_TIMEOUT(view->property("thickness").toInt(),44,1500);QVERIFY(host->property("retiring").toBool());
        scene->hide();QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTRY_VERIFY(!host->property("layoutLeaseActive").toBool());auto *plasmoid=qvariant_cast<QObject *>(row->property("plasmoid"));QVERIFY(plasmoid);QCOMPARE(plasmoid->property("backgroundHints").toInt(),7);
        scene->show();QVERIFY(QTest::qWaitForWindowExposed(scene));session->setProperty("opened",true);QTRY_COMPARE(view->property("thickness").toInt(),284);QVERIFY(QMetaObject::invokeMethod(scene,"commitSurfaceSize"));QTest::qWait(100);session->setProperty("opened",false);QTRY_COMPARE_WITH_TIMEOUT(view->property("thickness").toInt(),44,1500);host->setProperty("attached",false);QVERIFY(!host->property("layoutLeaseActive").toBool());QCOMPARE(plasmoid->property("backgroundHints").toInt(),7);
    }
    void coucouPanelHoldsOneEnvelopeThenRestoresNativeGeometry(){
        QTest::failOnWarning(QRegularExpression(".*(TypeError|ReferenceError|Binding loop).*"));
        host->setProperty("animationsEnabled",true);host->setProperty("coucouMotion",true);session->setProperty("pinned",true);session->setProperty("opened",true);QTRY_VERIFY(host->property("geometryActive").toBool());
        auto *motion=host->findChild<QObject *>("panelCoucouMotion");QVERIFY(motion);QTRY_VERIFY(motion->property("value").toDouble()>.1);const int expanded=view->property("thickness").toInt();QVERIFY(expanded>44);QCOMPARE(widget->height(),44.);
        session->setProperty("opened",false);QTest::qWait(70);QCOMPARE(view->property("thickness").toInt(),expanded);session->setProperty("opened",true);QTRY_VERIFY_WITH_TIMEOUT(!motion->property("running").toBool(),2000);QCOMPARE(widget->height(),44.);
        session->setProperty("opened",false);QTRY_VERIFY_WITH_TIMEOUT(!host->property("geometryActive").toBool(),1500);QCOMPARE(view->property("thickness").toInt(),44);QCOMPARE(widget->height(),44.);
    }
    void detachingDuringCoucouMotionDoesNotKeepAnExpandedPanel(){
        host->setProperty("animationsEnabled",true);host->setProperty("coucouMotion",true);session->setProperty("pinned",true);session->setProperty("opened",true);QTRY_VERIFY(host->property("geometryActive").toBool());QTest::qWait(80);session->setProperty("opened",false);host->setProperty("attached",false);QTRY_VERIFY(!host->property("geometryActive").toBool());QCOMPARE(view->property("thickness").toInt(),44);QCOMPARE(widget->height(),44.);
    }
    void discoversContainmentWithoutPrivateReorderHelper() {
        QVariant result;
        QVERIFY(QMetaObject::invokeMethod(scene, "discoverFromNativeWidget", Q_RETURN_ARG(QVariant, result)));
        QCOMPARE(qvariant_cast<QQuickItem *>(result), row);
        QVERIFY(!row->property("reorderApplets").isValid());
        QVERIFY(QMetaObject::invokeMethod(scene, "discoverLayout", Q_RETURN_ARG(QVariant, result)));
        QCOMPARE(qvariant_cast<QQuickItem *>(result), grid);
    }
    void staleDrawerMarginCannotHideNativeWidgetsInACollapsedBar() {
        delete host;host=nullptr;
        auto *drop=qvariant_cast<QQuickItem *>(scene->property("nativeDropArea"));QVERIFY(drop);
        auto *anchors=qvariant_cast<QObject *>(drop->property("anchors"));QVERIFY(anchors);
        anchors->setProperty("bottomMargin",600.0);
        view->setProperty("thickness",44);
        QVariant result;QVERIFY(QMetaObject::invokeMethod(scene,"createHost",Q_RETURN_ARG(QVariant,result)));
        host=qvariant_cast<QObject *>(result);QVERIFY(host);
        QTRY_COMPARE(grid->height(),44.0);
        QVERIFY(widget->mapToScene(widget->boundingRect().center()).y()>=0);
        QVERIFY(widget->mapToScene(widget->boundingRect().center()).y()<44);
        QTest::mouseClick(scene,Qt::LeftButton,Qt::NoModifier,QPoint(20,20));
        QTRY_COMPARE(scene->property("nativeClicks").toInt(),1);
        const auto image=scene->grabWindow();QVERIFY(!image.isNull());
        QCOMPARE(image.pixelColor(20,20),widget->property("color").value<QColor>());
    }
    void constructingAnOpenedHostDoesNotRecaptureItsOwnDrawerMargin() {
        delete host;host=nullptr;
        session->setProperty("pinned",true);QVERIFY(QMetaObject::invokeMethod(session,"open"));
        QVariant result;QVERIFY(QMetaObject::invokeMethod(scene,"createHost",Q_RETURN_ARG(QVariant,result)));
        host=qvariant_cast<QObject *>(result);QVERIFY(host);
        QTRY_COMPARE(view->property("thickness").toInt(),284);QCOMPARE(grid->height(),44.0);
        const auto native=nativePoint();const auto frame=scene->grabWindow();QVERIFY(!frame.isNull());
        QCOMPARE(frame.pixelColor(native),widget->property("color").value<QColor>());
        QVERIFY(QMetaObject::invokeMethod(session,"close"));QTRY_COMPARE(view->property("thickness").toInt(),44);
        QCOMPARE(grid->height(),44.0);
    }
    void collapsedHostDoesNotOverrideNativeBackgroundOrSizing() {
        auto *plasmoid=qvariant_cast<QObject *>(row->property("plasmoid"));QVERIFY(plasmoid);
        QCOMPARE(plasmoid->property("backgroundHints").toInt(),7);
        view->setProperty("thickness",52);
        QTRY_COMPARE(widget->height(),52.0);
    }
    void expandsWindowWithoutStretchingNativeWidgets() {
        auto *originalParent = row->parentItem();
        QCOMPARE(row->height(), 44.0);
        QVERIFY(host->setProperty("opened", true));
        QTRY_COMPARE(view->property("thickness").toInt(), 284);
        QTRY_COMPARE(row->height(), 284.0);
        QTRY_COMPARE(grid->height(), 44.0);
        QTRY_COMPARE(widget->height(), 44.0);
        QCOMPARE(row->parentItem(), originalParent);
        auto *anchors = qvariant_cast<QObject *>(row->property("anchors")); QVERIFY(anchors);
        QCOMPARE(qvariant_cast<QQuickItem *>(anchors->property("fill")), originalParent);
        QCOMPARE(widget->property("retainedConfig").toString(), "original-calendar-config");
    }
    void detachRestoresOriginalBindingsAndHints() {
        QVERIFY(host->setProperty("opened", true));
        QTRY_COMPARE(view->property("thickness").toInt(), 284);
        host->setProperty("attached", false);
        QTRY_COMPARE(view->property("thickness").toInt(), 44);
        auto *plasmoid = qvariant_cast<QObject *>(row->property("plasmoid")); QVERIFY(plasmoid);
        QCOMPARE(plasmoid->property("backgroundHints").toInt(), 7);
        view->setProperty("thickness", 52);
        QTRY_COMPARE(row->height(), 52.0); // anchors.fill was restored, not a frozen height.
    }
    void removalWhileExpandedRestoresGeometry() {
        host->setProperty("opened", true);
        QTRY_COMPARE(view->property("thickness").toInt(), 284);
        delete host; host = nullptr;
        QTRY_COMPARE(view->property("thickness").toInt(), 44);
        view->setProperty("thickness", 60);
        QTRY_COMPARE(widget->height(), 60.0);
    }
    void removalRepairsPersistedExpandedHeight() {
        host->setProperty("attached", false);
        view->setProperty("thickness", 284); // simulate the value saved before a shell crash
        host->setProperty("attached", true);
        delete host; host = nullptr;
        QTRY_COMPARE(view->property("thickness").toInt(), 44);
        QTRY_COMPARE(row->height(), 44.0);
    }
    void modeSwitchRepairsAnExpandedHeightCapturedBeforeAttach() {
        host->setProperty("attached",false);
        view->setProperty("thickness",632); // e.g. retained by the previous host
        host->setProperty("attached",true);
        host->setProperty("opened",true);
        QTRY_COMPARE(view->property("thickness").toInt(),284);
        host->setProperty("attached",false); // panel × -> Floating, without deleting host
        QTRY_COMPARE(view->property("thickness").toInt(),44);
        QTRY_COMPARE(widget->height(),44.0);
        view->setProperty("thickness",52);
        QTest::qWait(80);
        QCOMPARE(widget->height(),52.0); // no permanent height enforcement
    }
    void modeSwitchDuringAnimationCannotLeaveOrRestoreExpandedGeometry() {
        host->setProperty("animationsEnabled",true);
        host->setProperty("targetDrawerHeight",560);
        host->setProperty("opened",true);
        QTest::qWait(60);
        QVERIFY(view->property("thickness").toInt()>44);
        host->setProperty("attached",false);
        QTRY_COMPARE(view->property("thickness").toInt(),44);
        QTest::qWait(300);
        QCOMPARE(view->property("thickness").toInt(),44);
        QCOMPARE(widget->height(),44.0);
    }
    void classicMotionStylesUseOneSurfaceForTheWholeTransition() {
        for (const auto *style : {"minimal", "fade", "slide"}) {
            bool animated = qstrcmp(style, "minimal") != 0;
            host->setProperty("animationsEnabled", true);
            host->setProperty("motionStyle", style);
            QCOMPARE(host->property("surfaceAnimated").toBool(), animated);
            QSignalSpy changes(view, SIGNAL(thicknessChanged()));
            host->setProperty("opened", true);
            QTRY_VERIFY(host->property("transferReady").toBool());
            QTRY_COMPARE(host->property("revealProgress").toReal(), 1.0);
            QCOMPARE(view->property("thickness").toInt(), 284);
            QCOMPARE(widget->height(), 44.0);
            host->setProperty("opened", false);
            QCOMPARE(view->property("thickness").toInt(), animated ? 284 : 44);
            QTRY_COMPARE(view->property("thickness").toInt(), 44);
            QTRY_VERIFY(!host->property("layoutLeaseActive").toBool());
            QCOMPARE(changes.size(), 2);
        }
    }
    void preservesExistingBottomMargin() {
        delete host; host = nullptr;
        auto *anchors = qvariant_cast<QObject *>(row->property("anchors")); QVERIFY(anchors);
        QVERIFY(anchors->setProperty("bottomMargin", 5));
        QVariant result;
        QVERIFY(QMetaObject::invokeMethod(scene, "createHost", Q_RETURN_ARG(QVariant, result)));
        host = qvariant_cast<QObject *>(result); QVERIFY(host);
        host->setProperty("opened", true);
        QTRY_COMPARE(view->property("thickness").toInt(), 284);
        QTRY_COMPARE(row->height(), 279.0);
        QTRY_COMPARE(widget->height(), 39.0);
        host->setProperty("attached", false);
        QCOMPARE(anchors->property("bottomMargin").toReal(), 5.0);
        view->setProperty("thickness", 64);
        QTRY_COMPARE(row->height(), 59.0);
    }
    void nativeAndDrawerInputRemainReachable() {
        host->setProperty("targetDrawerHeight", 360);
        host->setProperty("opened", true);
        QTRY_COMPARE(view->property("thickness").toInt(), 404);
        QTest::mouseMove(scene, QPoint(20, 20));
        QTRY_VERIFY(host->property("hovered").toBool());
        QTest::mouseClick(scene, Qt::LeftButton, Qt::NoModifier, nativePoint());
        QTRY_COMPARE(scene->property("nativeClicks").toInt(), 1);
        for (const auto *id : {"github", "notion", "clion", "terminal"}) {
            const auto name = QByteArray("shortcut-") + id;
            click(name.constData());
            QCOMPARE(scene->property("nativeClicks").toInt(), 1);
            QTRY_COMPARE(scene->property("lastActivatedId").toString(), QLatin1String(id));
        }
        QCOMPARE(scene->property("redirectedEvents").toInt(), 0);
    }
    void pinAndCloseButtonsReceiveTheirOwnClicks() {
        host->setProperty("targetDrawerHeight", 300);
        QVERIFY(QMetaObject::invokeMethod(session, "open"));
        QTRY_COMPARE(view->property("thickness").toInt(), 344);
        click("islandPinButton");
        QTRY_VERIFY(session->property("pinned").toBool());
        click("islandCloseButton");
        QTRY_VERIFY(!session->property("opened").toBool());
        QTRY_COMPARE(view->property("thickness").toInt(), 44);
        QCOMPARE(scene->property("nativeClicks").toInt(), 0);
    }
    void closeRequestsOtherModeWhileCollapseOnlyFoldsPanel() {
        session->setProperty("handoffOnClose",true);session->setProperty("pinned",true);
        QVERIFY(QMetaObject::invokeMethod(session,"open"));QTRY_COMPARE(view->property("thickness").toInt(),284);
        QSignalSpy requested(session,SIGNAL(presentationCloseRequested()));
        click("islandCloseButton");QCOMPARE(requested.size(),1);QVERIFY(session->property("opened").toBool());
        click("islandCollapseButton");QTRY_VERIFY(!session->property("opened").toBool());QTRY_COMPARE(view->property("thickness").toInt(),44);QCOMPARE(requested.size(),1);
    }
    void projectActionButtonsDoNotReachNativeWidgets() {
        auto *backend = qvariant_cast<QObject *>(scene->property("backendObject")); QVERIFY(backend);
        auto entries = backend->property("entries").toList();
        entries.append(QVariantMap{{"id", "project"}, {"label", "Project"}, {"kind", "project"}, {"target", "/tmp/project"},
            {"project", QVariantMap{{"ide", "clion"}, {"terminal", "konsole"}, {"repositoryUrl", "https://example.org/repo"},
                                   {"notesUrl", "https://example.org/notes"}}}});
        backend->setProperty("entries", entries);
        host->setProperty("targetDrawerHeight", 480); host->setProperty("opened", true);
        QTRY_COMPARE(view->property("thickness").toInt(), 524);
        // Thickness changes precede the grid's layout polish. Test input in
        // the rendered frame, which is what the user can actually click.
        const auto native=nativePoint();const auto frame=scene->grabWindow();QVERIFY(!frame.isNull());
        QCOMPARE(frame.pixelColor(native),widget->property("color").value<QColor>());
        QTest::mouseClick(scene, Qt::LeftButton, Qt::NoModifier, nativePoint());
        QCOMPARE(scene->property("nativeClicks").toInt(), 1);
        for (const auto *action : {"folder", "ide", "terminal", "repository", "notes"}) {
            click("project-tools-project");
            const auto name = QByteArray("project-project-") + action; click(name.constData());
            QTRY_COMPARE(scene->property("lastProjectAction").toString(), QLatin1String(action));
            QCOMPARE(scene->property("lastProjectId").toString(), "project");
            QCOMPARE(scene->property("nativeClicks").toInt(), 1);
        }
        QCOMPARE(scene->property("redirectedEvents").toInt(), 0);
    }
    void closesAfterPointerLeavesUnlessPinnedOrPopupOpen() {
        session->setProperty("hovered", true);
        QVERIFY(QMetaObject::invokeMethod(session, "open"));
        session->setProperty("pinned", true);
        session->setProperty("hovered", false);
        QTest::qWait(80);
        QVERIFY(session->property("opened").toBool());
        session->setProperty("popupOpen", true);
        session->setProperty("pinned", false);
        QTest::qWait(80);
        QVERIFY(session->property("opened").toBool());
        session->setProperty("popupOpen", false);
        QTRY_VERIFY(!session->property("opened").toBool());
    }
    void actualPointerLeaveClosesTheDrawer() {
        QTest::mouseMove(scene, QPoint(20, 20));
        QTRY_VERIFY(host->property("hovered").toBool());
        QVERIFY(QMetaObject::invokeMethod(session, "open"));
        QTRY_COMPARE(view->property("thickness").toInt(), 284);
        QTest::mouseMove(scene, QPoint(-20, -20));
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(scene, &leave);
        QTRY_VERIFY(!session->property("opened").toBool());
        QTRY_COMPARE(view->property("thickness").toInt(), 44);
    }
    void pointerGuardSurvivesLostParentHoverAndKeepsNativeClicks() {
        QVERIFY(QMetaObject::invokeMethod(session,"open"));
        QTRY_COMPARE(view->property("thickness").toInt(),284);
        QQuickItem *button=nullptr;QTRY_VERIFY((button=findVisual(scene->contentItem(),"shortcut-github")));
        session->setProperty("hovered",false);
        QTest::mouseMove(scene,button->mapToScene(QPointF(40,button->height()/2)).toPoint());
        QTRY_VERIFY(session->property("contentHovered").toBool());
        QTest::qWait(100);QVERIFY(session->property("opened").toBool());
        QTest::mouseClick(scene,Qt::LeftButton,Qt::NoModifier,nativePoint());
        QTRY_COMPARE(scene->property("nativeClicks").toInt(),1);
        QTest::mouseMove(scene,QPoint(-20,-20));QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(scene,&leave);
        QTRY_VERIFY(!session->property("opened").toBool());
    }
    void crossingFromBarThroughGapToIconDoesNotCloseOrAutoHide() {
        scene->setWidth(1100);
        auto *backend=qvariant_cast<QObject *>(scene->property("backendObject"));QVERIFY(backend);
        auto entries=backend->property("entries").toList();
        entries.append(QVariantMap{{"id","spotify"},{"label","Spotify"},{"kind","desktop"},{"target","spotify.desktop"},{"iconName","applications-multimedia"}});
        backend->setProperty("entries",entries);host->setProperty("targetDrawerHeight",500);
        QTest::mouseMove(scene,QPoint(20,20));QVERIFY(QMetaObject::invokeMethod(session,"open"));
        QTRY_COMPARE(view->property("thickness").toInt(),544);QVERIFY(!scene->grabWindow().isNull());
        QTest::mouseMove(scene,QPoint(450,50)); // bridge before the padded content starts
        QTest::qWait(100);QVERIFY(session->property("opened").toBool());
        auto *icon=findVisual(scene->contentItem(),"shortcut-icon-spotify");QVERIFY(icon);
        QTest::mouseMove(scene,icon->mapToScene(icon->boundingRect().center()).toPoint());
        scene->setProperty("emulateAutoHide",true);scene->setProperty("nativeContainsMouse",false);
        QTest::qWait(140);QVERIFY(session->property("opened").toBool());QVERIFY(scene->isVisible());
        QCOMPARE(scene->property("nativeClicks").toInt(),0);
        QTest::mouseMove(scene,QPoint(-20,-20));QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(scene,&leave);
        QTRY_VERIFY(!session->property("opened").toBool());QTRY_VERIFY(!scene->isVisible());
    }
    void staleNativeInputMaskCannotExcludeTheExpandedDrawer() {
        auto *input=qobject_cast<PanelInputWindow *>(scene);QVERIFY(input);
        scene->setProperty("enforceInputRegion",true);
        QTest::mouseMove(scene,QPoint(20,20));QVERIFY(QMetaObject::invokeMethod(session,"open"));
        QTRY_COMPARE(view->property("thickness").toInt(),284);QVERIFY(!scene->grabWindow().isNull());
        QQuickItem *button=nullptr;QTRY_VERIFY((button=findVisual(scene->contentItem(),"shortcut-github")));
        const auto target=button->mapToScene(QPointF(40,button->height()/2));
        QVERIFY(!input->nativePanelMask().contains(target.toPoint()));
        QVERIFY2(input->acceptsPointer(target),"The painted drawer is outside Plasma's native input region");
        QTest::mouseMove(scene,target.toPoint());QTest::qWait(100);
        QVERIFY(session->property("opened").toBool());
        const auto rejected=scene->property("rejectedPointerEvents").toInt();
        QTest::mouseClick(scene,Qt::LeftButton,Qt::NoModifier,target.toPoint());
        QCOMPARE(scene->property("lastActivatedId").toString(),QString("github"));
        QCOMPARE(scene->property("nativeClicks").toInt(),0);
        QCOMPARE(scene->property("rejectedPointerEvents").toInt(),rejected);
        QTest::mouseMove(scene,QPoint(-20,-20));QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(scene,&leave);
        QTRY_VERIFY(!session->property("opened").toBool());
    }
    void nativeInputMaskBindingRestoresOnCloseDetachAndDestruction() {
        auto *input=qobject_cast<PanelInputWindow *>(scene);QVERIFY(input);
        auto *shell=qvariant_cast<QObject *>(scene->property("nativeShell"));QVERIFY(shell);
        scene->setProperty("enforceInputRegion",true);session->setProperty("pinned",true);
        QCOMPARE(shell->property("panelMask").value<QRegion>(),input->nativePanelMask());
        for(const auto *end:{"close","detach","destroy"}) {
            host->setProperty("attached",true);QVERIFY(QMetaObject::invokeMethod(session,"open"));
            QCOMPARE(shell->property("panelMask").metaType(),QMetaType::fromType<QRectF>());
            QVERIFY(input->acceptsPointer(QPointF(40,180)));
            scene->resize(scene->width()+20,scene->height()+30);
            QTRY_COMPARE(shell->property("panelMask").toRectF(),QRectF(0,0,scene->width(),scene->height()));
            QVERIFY(input->acceptsPointer(QPointF(scene->width()-2,scene->height()-2)));
            if(qstrcmp(end,"close")==0)QVERIFY(QMetaObject::invokeMethod(session,"close"));
            else if(qstrcmp(end,"detach")==0)host->setProperty("attached",false);
            else {delete host;host=nullptr;scene->setProperty("hostObject",QVariant::fromValue(static_cast<QObject *>(nullptr)));}
            QCOMPARE(shell->property("panelMask").value<QRegion>(),input->nativePanelMask());
            input->setNativeMaskThickness(input->nativeMaskThickness()+4);
            // The original binding is live again, rather than a frozen copy.
            QCOMPARE(shell->property("panelMask").value<QRegion>(),input->nativePanelMask());
            QVERIFY(!input->acceptsPointer(QPointF(40,180)));
        }
    }
    void nativeWidgetsMoveIntoTheSlotAndRestoreTheirBindings() {
        auto *second=qvariant_cast<QQuickItem *>(scene->property("nativeSecondWidget"));QVERIFY(second);
        auto *original=qvariant_cast<QObject *>(scene->property("nativeOriginalTransform"));QVERIFY(original);
        const auto parent=widget->parentItem();const auto secondParent=second->parentItem();
        const auto originalY=widget->mapToScene(QPointF()).y();
        QQmlListReference transforms(grid,"transform");QCOMPARE(transforms.count(),1);QCOMPARE(transforms.at(0),original);
        original->setProperty("x",12.0);
        session->setProperty("pinned",true);QVERIFY(QMetaObject::invokeMethod(session,"open"));
        QTRY_VERIFY(host->property("transferReady").toBool());
        const auto point=nativePoint();
        QVERIFY(point.y()>44);QCOMPARE(widget->parentItem(),parent);QCOMPARE(second->parentItem(),secondParent);
        QCOMPARE(transforms.count(),2);QCOMPARE(transforms.at(0),original);
        QTest::mouseClick(scene,Qt::LeftButton,Qt::NoModifier,point);QCOMPARE(scene->property("nativeClicks").toInt(),1);
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");
        if(!captures.isEmpty()){QVERIFY(QDir().mkpath(captures));QVERIFY(scene->grabWindow().save(captures+"/native-panel-transfer.png"));}
        const auto other=second->mapToScene(second->boundingRect().center()).toPoint();
        QTest::mouseClick(scene,Qt::LeftButton,Qt::NoModifier,other);QCOMPARE(scene->property("secondClicks").toInt(),1);
        QVERIFY(QMetaObject::invokeMethod(session,"close"));
        QTRY_COMPARE(widget->mapToScene(QPointF()).y(),originalY);QCOMPARE(transforms.count(),1);QCOMPARE(transforms.at(0),original);
        scene->setProperty("secondOpacity",0.35);QTRY_COMPARE(secondParent->opacity(),0.35);
        original->setProperty("x",24.0);QTRY_COMPARE(widget->mapToScene(QPointF()).x(),24.0);
        QVERIFY(QMetaObject::invokeMethod(session,"open"));QTRY_VERIFY(host->property("transferReady").toBool());
        host->setProperty("attached",false);QCOMPARE(transforms.count(),1);QVERIFY(!scene->grabWindow().isNull());QTRY_COMPARE(widget->mapToScene(QPointF()).y(),originalY);
        QCOMPARE(secondParent->opacity(),0.35);QCOMPARE(view->property("thickness").toInt(),44);
    }
    void nativeEntriesAppearTogetherAndKeepTheirOpacityBindings() {
        host->setProperty("animationsEnabled",true);session->setProperty("pinned",true);
        QSignalSpy heights(host,SIGNAL(heightChanged()));QSignalSpy thickness(view,SIGNAL(thicknessChanged()));
        QVERIFY(QMetaObject::invokeMethod(session,"open"));QTRY_VERIFY(host->property("transferReady").toBool());
        QCOMPARE(widget->parentItem()->opacity(),1.0);
        auto *second=qvariant_cast<QQuickItem *>(scene->property("nativeSecondWidget"));QVERIFY(second);
        scene->setProperty("secondOpacity",0.45);QTRY_COMPARE(second->parentItem()->opacity(),0.45);
        QCOMPARE(heights.size(),0);QVERIFY(thickness.size()<=1);QCOMPARE(widget->height(),44.0);
        QVERIFY(QMetaObject::invokeMethod(session,"close"));QTRY_VERIFY(!host->property("visible").toBool());
        session->setProperty("pinned",true);
        QVERIFY(QMetaObject::invokeMethod(session,"open"));QTRY_VERIFY(host->property("transferReady").toBool());
        QTest::qWait(30);QVERIFY(QMetaObject::invokeMethod(session,"close"));QTRY_VERIFY(!host->property("visible").toBool());
        scene->setProperty("secondOpacity",0.63);QTRY_COMPARE(second->parentItem()->opacity(),0.63);
    }
    void classicNavigationKeepsTheSelectedTabInsideTheStrip() {
        QQmlComponent component(engine);
        component.setData(R"QML(
import QtQuick
import "../panel/full/package/contents/ui" as Island
Island.PageNavigation {
    width: 210
    height: 38
    pages: ["home", "music", "terminal", "telegram", "notion", "app-1", "app-2"]
    labels: ["Home", "Music", "Terminal", "Telegram", "Notion", "One", "Two"]
    animationsEnabled: false
}
)QML", QUrl::fromLocalFile(QStringLiteral(ISLAND_HOST_FIXTURE)));
        std::unique_ptr<QQuickItem> nav(qobject_cast<QQuickItem *>(component.create()));
        QVERIFY2(nav, qPrintable(component.errorString()));
        nav->setParentItem(scene->contentItem());
        auto *strip = qvariant_cast<QQuickItem *>(nav->property("contentItem"));
        QVERIFY(strip);
        auto *last = findVisual(nav.get(), "nav-app-2");
        QVERIFY(last);
        QVERIFY(last->width() >= 56);
        QTRY_VERIFY(strip->property("contentWidth").toReal() > strip->width());
        nav->setProperty("currentIndex", 6);
        QTRY_VERIFY(last->mapToItem(strip, QPointF(last->width(), 0)).x() <= strip->width() + 1);
        QVERIFY(last->mapToItem(strip, QPointF()).x() >= -1);
        nav->setProperty("currentIndex", 0);
        QTRY_COMPARE(strip->property("contentX").toReal(), 0.0);
    }
    void panelKeyboardLeaseSurvivesStatusChangesAndYieldsToNativePopups() {
        QQmlComponent component(engine);
        component.setData(R"QML(
import QtQuick
import "../panel/full/package/contents/ui" as Island
Item {
    id: fixture
    property alias containment: containment
    property bool drawerOpen: true
    property bool visibilityActive: true
    property bool inputRequested: false
    property bool nativePopup: false
    QtObject {id:containment;property int status:2}
    Island.PanelVisibilityLease {
        containment: fixture.containment
        active: fixture.visibilityActive
        holdStatus:3
        restoreAllowed:!fixture.nativePopup
    }
    Island.PanelKeyboardLease {
        containment:fixture.containment
        acceptingStatus:5
        active:fixture.drawerOpen && fixture.inputRequested
        suspended:fixture.nativePopup
    }
}
)QML",QUrl::fromLocalFile(QStringLiteral(ISLAND_HOST_FIXTURE)));
        std::unique_ptr<QObject> fixture(component.create());QVERIFY2(fixture,qPrintable(component.errorString()));
        auto *containment=qvariant_cast<QObject *>(fixture->property("containment"));QVERIFY(containment);
        QCOMPARE(containment->property("status").toInt(),3); // Auto-hide inhibition alone does not allow typing.
        fixture->setProperty("inputRequested",true);QCOMPARE(containment->property("status").toInt(),5);
        for(const int otherStatus:{2,3,4}){
            containment->setProperty("status",otherStatus);
            QCOMPARE(containment->property("status").toInt(),5); // Retain the panel's keyboard gate.
        }
        fixture->setProperty("inputRequested",false);
        QCOMPARE(containment->property("status").toInt(),3); // Release must not immediately reacquire input.
        containment->setProperty("status",2);QCOMPARE(containment->property("status").toInt(),3);
        fixture->setProperty("inputRequested",true);QCOMPARE(containment->property("status").toInt(),5);
        fixture->setProperty("nativePopup",true);
        QCOMPARE(containment->property("status").toInt(),5); // Do not remove the popup's input status.
        containment->setProperty("status",3);QCOMPARE(containment->property("status").toInt(),3);
        fixture->setProperty("nativePopup",false);QCOMPARE(containment->property("status").toInt(),5);
        fixture->setProperty("drawerOpen",false);QCOMPARE(containment->property("status").toInt(),3);
        fixture->setProperty("visibilityActive",false);QCOMPARE(containment->property("status").toInt(),2);
        containment->setProperty("status",5);fixture->setProperty("inputRequested",false);
        fixture->setProperty("drawerOpen",true);fixture->setProperty("inputRequested",true);
        fixture->setProperty("inputRequested",false);QCOMPARE(containment->property("status").toInt(),5); // Another owner already held it.
    }
    void panelVisibilityStatusIsTransientAndRespectsOtherOwners() {
        auto *state=qvariant_cast<QObject *>(row->property("plasmoid"));QVERIFY(state);
        auto *lease=qvariant_cast<QObject *>(scene->property("visibilityLease"));QVERIFY(lease);
        QCOMPARE(state->property("status").toInt(),1);
        session->setProperty("pinned",true);QVERIFY(QMetaObject::invokeMethod(session,"open"));QCOMPARE(state->property("status").toInt(),3);
        state->setProperty("status",1);QCOMPARE(state->property("status").toInt(),3);
        QVERIFY(QMetaObject::invokeMethod(session,"close"));QCOMPARE(state->property("status").toInt(),1);
        state->setProperty("status",5);QVERIFY(QMetaObject::invokeMethod(session,"open"));QCOMPARE(state->property("status").toInt(),5);
        QVERIFY(QMetaObject::invokeMethod(session,"close"));QCOMPARE(state->property("status").toInt(),5);
        state->setProperty("status",1);QVERIFY(QMetaObject::invokeMethod(session,"open"));lease->setProperty("restoreAllowed",false);
        QVERIFY(QMetaObject::invokeMethod(session,"close"));QCOMPARE(state->property("status").toInt(),3);
    }
    void manualCloseWaitsForHeaderPointerLeaveBeforeHoverOpen() {
        session->setProperty("triggerHovered", true);
        QVERIFY(QMetaObject::invokeMethod(session, "open"));
        QVERIFY(QMetaObject::invokeMethod(session, "close"));
        QVERIFY(session->property("hoverBlocked").toBool());
        session->setProperty("triggerHovered", false);
        QVERIFY(!session->property("hoverBlocked").toBool());
    }
    void selectedGroupAndDrawerSurviveCollapseWithoutReloading() {
        session->setProperty("pinned", true);
        session->setProperty("selectedGroup", "General");
        QVERIFY(QMetaObject::invokeMethod(session, "open"));
        QQuickItem *drawer = nullptr;
        QTRY_VERIFY((drawer = findVisual(scene->contentItem(), "shortcutDrawer")) != nullptr);
        QCOMPARE(drawer->property("activeGroup").toString(), "General");
        QVERIFY(QMetaObject::invokeMethod(session, "close"));
        QCOMPARE(findVisual(scene->contentItem(), "shortcutDrawer"), drawer);
        QTRY_VERIFY(!drawer->isVisible());
        QCOMPARE(session->property("selectedGroup").toString(), "General");
        session->setProperty("pinned", true);
        QVERIFY(QMetaObject::invokeMethod(session, "open"));
        QCOMPARE(findVisual(scene->contentItem(), "shortcutDrawer"), drawer);
        QTRY_VERIFY(drawer->isVisible());
        QCOMPARE(drawer->property("activeGroup").toString(), "General");
    }
};
QTEST_MAIN(HostTests)
#include "test_panel_host.moc"
