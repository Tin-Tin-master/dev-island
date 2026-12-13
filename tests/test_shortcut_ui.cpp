#include <QClipboard>
#include "PanelBackend.h"
#include "PanelInputWindow.h"
#include "TerminalView.h"
#include "FolderBrowser.h"
#include <QAccessible>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlAbstractUrlInterceptor>
#include <QJSValue>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QScreen>
#include <QWheelEvent>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QGuiApplication>
#include <QPalette>
#include <QPainter>
#include <QDataStream>
#include <QScopeGuard>
#include <memory>
#include <QtTest>

class WebFixtureInterceptor final : public QQmlAbstractUrlInterceptor {
public:
    QUrl intercept(const QUrl &url,DataType type) override {
        if(type==QmlFile && url.fileName()=="NativeAppPane.qml")return QUrl::fromLocalFile(QStringLiteral(ISLAND_WEB_LIFECYCLE_FIXTURE));
        return url;
    }
};
class NativeFixtureInterceptor final : public QQmlAbstractUrlInterceptor {
public:
    QUrl intercept(const QUrl &url,DataType type) override {
        if(type==QmlFile && url.fileName()=="NativeRasterHost.qml")return QUrl::fromLocalFile(QFileInfo(QStringLiteral(ISLAND_WEB_LIFECYCLE_FIXTURE)).absolutePath()+"/native_host_lifecycle_fixture.qml");
        return url;
    }
};

class EditorTests : public QObject {
    Q_OBJECT
    QTemporaryDir config;
    QQmlEngine *engine = nullptr;
    QQuickWindow *scene = nullptr;
    QObject *session = nullptr;
    PanelBackend *backend = nullptr;
    QQuickItem *find(QQuickItem *item, const QString &name) {
        if (item->objectName() == name) return item;
        for (auto *child : item->childItems()) if (auto *result = find(child, name)) return result;
        return nullptr;
    }
    QQuickItem *item(const char *name) { return find(scene->contentItem(), QLatin1String(name)); }
    void click(const char *name) {
        QQuickItem *control = nullptr;
        QTRY_VERIFY2((control = item(name)) && control->isVisible() && control->width() > 0, name);
        // A retained page can be visible while SwipeView is still sliding it
        // into place. Click only after its final scene coordinates are ready.
        auto *deck = item("islandSwipeView");
        if (deck && deck->isAncestorOf(control)) {
            QTRY_VERIFY(!deck->property("moving").toBool());
            QQuickItem *current = nullptr;
            QTRY_VERIFY((current = qvariant_cast<QQuickItem *>(deck->property("currentItem")))
                && qAbs(current->mapToItem(deck, QPointF()).x()) < 0.5);
            scene->grabWindow();
        }
        // Let deferred Row layout and keep-selected-tab-visible callbacks finish.
        QTest::qWait(25);
        // A visible item can still be clipped by a Flickable, including
        // navigation tabs that extend past the right edge of a narrow panel.
        for (auto *parent = control->parentItem(); parent; parent = parent->parentItem()) {
            if (parent->metaObject()->indexOfProperty("contentY") < 0) continue;
            const QRectF bounds = control->mapRectToItem(parent, control->boundingRect());
            const auto reveal = [](qreal offset, qreal start, qreal end, qreal viewport, qreal content) {
                if (end > viewport) offset += end - viewport + 8;
                else if (start < 0) offset += start - 8;
                return qBound(0.0, offset, qMax(0.0, content - viewport));
            };
            parent->setProperty("contentX", reveal(parent->property("contentX").toReal(), bounds.left(),
                bounds.right(), parent->width(), parent->property("contentWidth").toReal()));
            parent->setProperty("contentY", reveal(parent->property("contentY").toReal(), bounds.top(),
                bounds.bottom(), parent->height(), parent->property("contentHeight").toReal()));
        }
        QTest::qWait(25);
        QTest::mouseClick(scene, Qt::LeftButton, Qt::NoModifier,
                         control->mapToScene(QPointF(control->width() / 2, control->height() / 2)).toPoint());
        QTest::qWait(25);
    }
    void setText(const char *name, const QString &value) {
        auto *control = item(name); QVERIFY(control);
        QVERIFY(control->setProperty("text", value));
    }
    void chooseIndex(const char *name, int index) {
        click(name);
        QTest::keyClick(scene, Qt::Key_Home);
        for (int i = 0; i < index; ++i) QTest::keyClick(scene, Qt::Key_Down);
        QTest::keyClick(scene, Qt::Key_Return);
        QTest::qWait(30);
    }
    void assignGroup(const QString &id, const QString &group) {
        for (const auto &entry : backend->entries()) {
            const auto original = entry.toMap();
            if (original["id"].toString() != id) continue;
            auto draft = original; draft["group"] = group;
            QVERIFY(backend->saveItem(draft, original)); return;
        }
        QFAIL("Missing shortcut fixture");
    }
private slots:
    void initTestCase() {
        QVERIFY(config.isValid());
        qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
        const auto share = config.filePath("share");
        QVERIFY(QDir().mkpath(share + "/applications"));
        qputenv("XDG_DATA_HOME", share.toUtf8());
        qputenv("XDG_DATA_DIRS", config.filePath("empty-system-share").toUtf8());
        qputenv("XDG_CURRENT_DESKTOP", "KDE");
        QFile application(share + "/applications/local-editor.desktop");
        QVERIFY(application.open(QIODevice::WriteOnly));
        application.write("[Desktop Entry]\nType=Application\nName=Test Local Editor\nExec=/bin/sh\nIcon=utilities-terminal\n");
        application.close();
        qmlRegisterType<PanelBackend>("DevIslandEditorTests", 1, 0, "PanelBackend");
        qmlRegisterType<PanelInputWindow>("DevIslandTests", 1, 0, "PanelInputWindow");
        registerTerminalTypes();
        qmlRegisterUncreatableType<Backend>("DevIslandEditorTests", 1, 0, "Backend", "Created in tests");
    }
    void init() {
        QTest::failOnWarning(QRegularExpression(".*Binding loop detected.*"));
        QTest::failOnWarning(QRegularExpression(".*(TypeError|ReferenceError).*"));
        QFile::remove(Backend::defaultConfigPath());
        QFile::remove(Preferences::pathFor(Backend::defaultConfigPath()));
        QFile::remove(config.filePath("dev-island/sections.json"));
        QFile::remove(config.filePath("autostart/dev-island-floating.desktop"));
        Backend seed(Backend::defaultConfigPath(), true);
        engine = new QQmlEngine;
        QQmlComponent component(engine, QUrl::fromLocalFile(QStringLiteral(ISLAND_EDITOR_FIXTURE)));
        scene = qobject_cast<QQuickWindow *>(component.create());
        QVERIFY2(scene, qPrintable(component.errorString()));
        backend = qobject_cast<PanelBackend *>(qvariant_cast<QObject *>(scene->property("backendObject"))); QVERIFY(backend);
        session = qvariant_cast<QObject *>(scene->property("sessionObject")); QVERIFY(session);
        QVERIFY(QTest::qWaitForWindowExposed(scene));
        QTest::qWait(30);
    }
    void cleanup() { delete scene; delete engine; scene = nullptr; engine = nullptr; }
    void headerControlsStayInsideNarrowAndWideWindows_data(){
        QTest::addColumn<int>("windowWidth");QTest::addColumn<qreal>("letterSpacing");
        for(const int width:{480,560,720,1100})for(const qreal spacing:{0.0,3.0})
            QTest::newRow(qPrintable(QString("width-%1-spacing-%2").arg(width).arg(spacing)))<<width<<spacing;
    }
    void headerControlsStayInsideNarrowAndWideWindows(){
        QFETCH(int,windowWidth);QFETCH(qreal,letterSpacing);
        scene->resize(windowWidth,700);session->setProperty("pinned",true);
        auto *drawer=qvariant_cast<QObject *>(scene->property("drawerObject"));QVERIFY(drawer);
        auto font=drawer->property("font").value<QFont>();font.setFamily("DejaVu Sans Mono");
        font.setLetterSpacing(QFont::AbsoluteSpacing,letterSpacing);QVERIFY(drawer->setProperty("font",font));
        QTest::qWait(50);QVERIFY(!scene->grabWindow().isNull());
        QList<QRectF> bounds;
        for(const auto *name:{"pageNavigation","sectionManagerButton","islandManageButton","islandSettingsButton","islandPinButton","islandCollapseButton","islandCloseButton"}){
            auto *control=item(name);QVERIFY2(control,name);QVERIFY2(control->isVisible(),name);
            const auto rect=control->mapRectToScene(control->boundingRect());
            QVERIFY2(rect.width()>0 && rect.height()>0,name);
            QVERIFY2(rect.left()>=0 && rect.right()<=scene->width()+0.5 && rect.top()>=0 && rect.bottom()<=scene->height()+0.5,
                qPrintable(QString("%1 outside %2x%3: x=%4 y=%5 width=%6 height=%7").arg(name).arg(scene->width()).arg(scene->height()).arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height())));
            for(const auto &previous:bounds)QVERIFY2(!previous.intersects(rect),name);
            bounds.append(rect);
        }
        auto *state=qvariant_cast<QObject *>(backend->property("modeState"));QVERIFY(state);
        const auto mode=state->property("mode");const auto panel=state->property("panelId");
        auto *fold=item("islandCollapseButton");QVERIFY(fold);
        QTest::mouseClick(scene,Qt::LeftButton,Qt::NoModifier,fold->mapToScene(fold->boundingRect().center()).toPoint());
        QVERIFY(!session->property("opened").toBool());QVERIFY(scene->isVisible());
        QCOMPARE(state->property("mode"),mode);QCOMPARE(state->property("panelId"),panel);
    }
    void shortcutCardsStayEqualWithLongLabelsAndProjects(){
        scene->resize(1100,700);QVERIFY(backend->saveItem({{"label","A much longer local application label"},{"kind","command"},{"target","/bin/true"},{"arguments",QStringList{}}}));
        QVERIFY(backend->saveItem({{"label","Project"},{"kind","project"},{"target",config.path()},{"arguments",QStringList{}},{"project",QVariantMap{{"ide","clion"},{"terminal","konsole"},{"repositoryUrl",""},{"notesUrl",""}}}}));
        QTest::qWait(80);QVERIFY(!scene->grabWindow().isNull());auto *reference=item("shortcut-github");QVERIFY(reference);QVERIFY(reference->width()>200);
        for(const auto &value:backend->entries()){auto *card=item(qPrintable("shortcut-"+value.toMap()["id"].toString()));QVERIFY(card);QVERIFY(std::abs(card->width()-reference->width())<1.);QCOMPARE(card->height(),reference->height());}
        auto *prefs=qobject_cast<Preferences *>(backend->preferences());auto settings=prefs->values();settings["shortcutColumns"]=3;QVERIFY(prefs->save(settings,prefs->values()));QTest::qWait(60);QVERIFY(!scene->grabWindow().isNull());
        reference=item("shortcut-github");QVERIFY(reference);
        for(const auto &value:backend->entries()){auto *card=item(qPrintable("shortcut-"+value.toMap()["id"].toString()));QVERIFY(card);QVERIFY(std::abs(card->width()-reference->width())<1.);}
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");if(!captures.isEmpty()){QVERIFY(QDir().mkpath(captures));QVERIFY(scene->grabWindow().save(captures+"/equal-shortcuts.png"));}
    }
    void mainMenuShowsLiveGraphsAndSavesTheChosenLayout(){
        scene->resize(1100,730);session->setProperty("pinned",true);click("nav-home");QTRY_VERIFY(item("mainMenuPage"));auto *home=item("mainMenuPage");
        auto *monitor=home->findChild<QObject *>("dashboardMonitor");QVERIFY(monitor);QTRY_VERIFY(monitor->property("active").toBool());QTRY_COMPARE(home->property("metrics").toList().size(),4);
        const auto initialCapture=qEnvironmentVariable("ISLAND_CAPTURE_DIR");if(!initialCapture.isEmpty()){QVERIFY(QDir().mkpath(initialCapture));QTest::qWait(80);QVERIFY(scene->grabWindow().save(initialCapture+"/main-menu.png"));}
        click("customizeMainButton");auto *popup=scene->findChild<QObject *>("customizeMainPopup");QVERIFY(popup);QTRY_VERIFY(popup->property("visible").toBool());auto draft=qobject_cast<Preferences *>(backend->preferences())->values();draft["mainMetrics"]=QStringList{"network","memory"};draft["mainHiddenSections"]=QStringList{"notion"};draft["mainShortcutOrder"]=QStringList{"terminal","github"};draft["mainHiddenShortcuts"]=QStringList{"notion"};popup->setProperty("draft",draft);click("applyMainLayout");
        QTRY_COMPARE(home->property("metrics").toList().size(),2);QCOMPARE(home->property("metrics").toList()[0].toMap()["id"].toString(),QString("network"));
        const auto shortcutRows = home->property("visibleShortcuts").toList();
        QCOMPARE(shortcutRows.first().toMap().value("id").toString(), QString("terminal"));
        for (const auto &row : shortcutRows) QVERIFY(row.toMap().value("id") != "notion");
        for(const auto &row:home->property("visibleSections").toList())QVERIFY(row.toMap()["id"]!="notion");
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");if(!captures.isEmpty()){QVERIFY(QDir().mkpath(captures));QTest::qWait(80);QVERIFY(scene->grabWindow().save(captures+"/main-customized.png"));}
        click("nav-shortcuts");QTRY_VERIFY(!monitor->property("active").toBool());
    }
    void mainSearchFindsOnlyVisibleActionsAndEnterOpensASingleMatch() {
        scene->resize(980,710);
        session->setProperty("pinned",true);
        click("nav-home");
        click("mainSearchButton");
        auto *field = item("mainSearchField");
        QVERIFY(field && field->isVisible());
        field->setProperty("text", "quiCK setting");
        auto *home = item("mainMenuPage");
        QTRY_COMPARE(home->property("visibleQuick").toList().size(), 1);
        QCOMPARE(home->property("visibleSections").toList().size(), 0);
        QVERIFY(QMetaObject::invokeMethod(field, "accepted"));
        QTRY_VERIFY(item("quickVolumeSlider"));
        click("closeDashboardUtility");
        field->setProperty("text", "unmatched-382972");
        QTRY_VERIFY(home->property("visibleQuick").toList().isEmpty());
        click("mainSearchButton");
        QTRY_VERIFY(!field->isVisible());
        QVERIFY(!home->property("visibleSections").toList().isEmpty());
    }
    void quickCardsPinWithoutDuplicationAndLoadCalendarInsideTheDrawer() {
        scene->resize(1080, 740);
        session->setProperty("pinned", true);
        click("nav-home");
        auto *prefs = qobject_cast<Preferences *>(backend->preferences());
        const auto previous = prefs->values();
        auto updated = previous;
        updated["mainPinnedItems"] = QStringList{"quick/calendar", "space/music", "shortcut/github"};
        updated["mainHiddenQuick"] = QStringList{"camera"};
        updated["mainQuickOrder"] = QStringList{"clipboard", "search"};
        QVERIFY(prefs->save(updated, previous));
        QTRY_VERIFY(item("mainPin-quick/calendar"));
        auto *home = item("mainMenuPage");
        auto *loader = home->findChild<QObject *>("dashboardUtilityContent");
        QVERIFY(loader);
        QVERIFY(!loader->property("item").value<QObject *>());
        QCOMPARE(home->property("pinnedItems").toList().size(), 3);
        const auto quick = home->property("visibleQuick").toList();
        QCOMPARE(quick.first().toMap().value("id").toString(), QString("clipboard"));
        for (const auto &item : quick) {
            QVERIFY(item.toMap().value("id") != "camera");
            QVERIFY(item.toMap().value("id") != "calendar");
        }
        const auto windows = QGuiApplication::topLevelWindows().size();
        click("mainPin-quick/calendar");
        QTRY_VERIFY(loader->property("item").value<QObject *>());
        auto *calendar = loader->property("item").value<QObject *>();
        const auto before = calendar->property("monthStart").toDate();
        QVERIFY(QMetaObject::invokeMethod(calendar, "moveMonth", Q_ARG(QVariant, 1)));
        QCOMPARE(calendar->property("monthStart").toDate(), before.addMonths(1));
        QCOMPARE(QGuiApplication::topLevelWindows().size(), windows);
        click("closeDashboardUtility");
        QTRY_VERIFY(!loader->property("item").value<QObject *>());
        click("mainQuick-settings");
        QTRY_VERIFY(item("quickVolumeSlider"));
        click("closeDashboardUtility");
        QTRY_VERIFY(!loader->property("item").value<QObject *>());
        QVERIFY(prefs->save(previous, updated));
    }
    void dashboardOrderGripMovesOnlyWithinItsGroup() {
        QQmlComponent component(engine);
        component.setData(R"(
            import QtQuick
            Item {
                property string moved: ""
                width: 330; height: 70
                Repeater {
                    model: ["first", "second", "other"]
                    Item {
                        required property int index
                        required property string modelData
                        width: 100; height: 60; x: index * 110
                        DashboardDragTarget {
                            entryId: modelData
                            group: index < 2 ? "shortcuts" : "metrics"
                            onReorder: (from, to) => parent.parent.moved = from + "-" + to
                        }
                    }
                }
            }
        )", QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR) + "/OrderFixture.qml"));
        std::unique_ptr<QQuickItem> rows(qobject_cast<QQuickItem *>(component.create()));
        QVERIFY2(rows, qPrintable(component.errorString()));
        QQuickWindow window;
        window.resize(340, 80);
        rows->setParentItem(window.contentItem());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto dragTo = [&](int x) {
            QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, {86, 30});
            for (int point = 91; point < x; point += 5) QTest::mouseMove(&window, {point, 30}, 3);
            QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, {x, 30});
        };
        dragTo(280);
        QCOMPARE(rows->property("moved").toString(), QString());
        dragTo(173);
        QTRY_COMPARE(rows->property("moved").toString(), QString("first-second"));
    }
    void droppingAFileOnMainOffersCopyAndRetainsTheOriginal() {
        QTemporaryDir files;
        QFile file(files.filePath("song #2.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        click("nav-home");
        QTRY_VERIFY(item("mainMenuPage"));
        auto *shelf = qobject_cast<FileShelf *>(backend->fileShelf());
        QVERIFY(shelf);
        const auto url = QUrl::fromLocalFile(file.fileName());
        QMimeData mime;
        mime.setUrls({url});
        const QPoint point = item("mainMenuPage")->mapToScene({20, 40}).toPoint();
        QDragEnterEvent enter(point, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(scene, &enter);
        QVERIFY(enter.isAccepted());
        QTRY_VERIFY(item("fileShelfView"));
        QDropEvent drop(point, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(scene, &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(drop.dropAction(), Qt::CopyAction);
        QTRY_COMPARE(shelf->entries().size(), 1);
        QVERIFY(shelf->forget(url));
        QVERIFY(QFileInfo::exists(file.fileName()));
    }

    void shelfActionsPreserveSelectedOrderAndDeclineForgottenFiles() {
        QTemporaryDir directory;
        QFile one(directory.filePath("մեկ.txt")), two(directory.filePath("two with spaces.txt"));
        QVERIFY(one.open(QIODevice::WriteOnly));
        QVERIFY(two.open(QIODevice::WriteOnly));
        one.close();
        two.close();
        FileShelf shelf(directory.filePath("shelf.ini"));
        const auto first = QUrl::fromLocalFile(one.fileName()), second = QUrl::fromLocalFile(two.fileName());
        QVERIFY(shelf.add({first, second}));
        if (QGuiApplication::platformName() == "offscreen") {
            QVERIFY(shelf.copyPaths({second, first, second}));
            QCOMPARE(QGuiApplication::clipboard()->text(), two.fileName() + '\n' + one.fileName());
        }
        QVERIFY(shelf.forget(second));
        QVERIFY(!shelf.copyPaths({first, second}));
        QVERIFY(!shelf.reveal({second}));
        QVERIFY(!shelf.share({second}));
        QVERIFY(!shelf.error().isEmpty());
        QVERIFY(QFileInfo::exists(two.fileName()));
    }

    void localWallpaperAndDashboardSurviveAnAppearanceEdit(){
        QTemporaryDir images;const auto path=images.filePath("background #1.png");QImage image(40,40,QImage::Format_RGB32);image.fill(QColor("#29665a"));QVERIFY(image.save(path));
        auto *prefs=qobject_cast<Preferences *>(backend->preferences());auto values=prefs->values();values["wallpaperImage"]=path;values["wallpaperOpacity"]=50;values["mainMetrics"]=QStringList{"memory"};QVERIFY(prefs->save(values,prefs->values()));
        auto *wallpaper=item("islandWallpaperImage");QVERIFY(wallpaper);QTRY_COMPARE(wallpaper->property("status").toInt(),1);QCOMPARE(wallpaper->property("source").toUrl().toLocalFile(),path);
        click("islandSettingsButton");chooseIndex("settingsAccentField",1);click("applySettingsButton");QCOMPARE(prefs->values()["wallpaperImage"].toString(),path);QCOMPARE(prefs->values()["mainMetrics"].toStringList(),QStringList{"memory"});
        click("islandSettingsButton");click("chooseWallpaperButton");auto *picker=scene->findChild<QObject *>("wallpaperPicker");QVERIFY(picker);QTRY_VERIFY(picker->property("visible").toBool());QCOMPARE(picker->property("popupType").toInt(),0);QVERIFY(QMetaObject::invokeMethod(picker,"close"));
    }
    void separateWindowActionUsesTheServiceAppAndNeverSwitchesIslandMode(){
        QTemporaryDir dir;Backend preview(dir.filePath("items.json"),true);auto *state=preview.modeState();const auto before=state->mode();
        auto plan=preview.outsidePlan("youtube");QCOMPARE(plan.value("arguments").toStringList(),QStringList({"--app-window","youtube"}));QVERIFY(plan.value("ownRuntime").toBool());QVERIFY(preview.openSectionOutside("youtube"));QCOMPARE(state->mode(),before);QVERIFY(preview.outsidePlan("arbitrary://not-allowed").isEmpty());
    }
    void pullHandleClicksOrPullsOutsideButCancelsAnInsideDrag(){
        QQmlComponent component(engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/SectionPullHandle.qml"));std::unique_ptr<QQuickItem> handle(qobject_cast<QQuickItem *>(component.create()));QVERIFY2(handle,qPrintable(component.errorString()));
        QQuickWindow window;window.resize(300,180);handle->setParentItem(window.contentItem());handle->setPosition({100,50});handle->setSize({40,32});window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QSignalSpy requested(handle.get(),SIGNAL(requested()));
        QTest::mouseClick(&window,Qt::LeftButton,Qt::NoModifier,QPoint(120,66));QCOMPARE(requested.size(),1);
        QTest::mousePress(&window,Qt::LeftButton,Qt::NoModifier,QPoint(120,66));QTest::mouseMove(&window,QPoint(180,66),20);QMouseEvent outsideMove(QEvent::MouseMove,QPointF(350,66),window.mapToGlobal(QPointF(350,66)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(&window,&outsideMove);
        QMouseEvent outsideRelease(QEvent::MouseButtonRelease,QPointF(350,66),window.mapToGlobal(QPointF(350,66)),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QCoreApplication::sendEvent(&window,&outsideRelease);QTRY_COMPARE(requested.size(),2);
        QTest::mousePress(&window,Qt::LeftButton,Qt::NoModifier,QPoint(120,66));QTest::mouseMove(&window,QPoint(190,90),20);QTest::mouseRelease(&window,Qt::LeftButton,Qt::NoModifier,QPoint(190,90));QCOMPARE(requested.size(),2);
    }
    void pullingOutsideHoldsTheDrawerUntilTheGestureEnds(){
        auto *drawer=qvariant_cast<QObject *>(scene->property("drawerObject"));QVERIFY(drawer);session->setProperty("hovered",false);
        QVERIFY(QMetaObject::invokeMethod(drawer,"holdPull",Q_ARG(QVariant,true)));QTest::mouseMove(scene,QPoint(-20,-20));QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(scene,&leave);QTest::qWait(120);QVERIFY(session->property("opened").toBool());QVERIFY(session->property("interacting").toBool());
        QVERIFY(QMetaObject::invokeMethod(drawer,"holdPull",Q_ARG(QVariant,false)));QTRY_VERIFY(!session->property("opened").toBool());
    }
    void youtubeAndStreamingSourcesStayInsideOneMusicWorkspace(){
        auto *actions=qobject_cast<SessionControl *>(backend->sessionControl());if(!actions->webSupported())QSKIP("This build omits embedded web.");WebFixtureInterceptor interceptor;engine->addUrlInterceptor(&interceptor);const auto remove=qScopeGuard([&]{engine->removeUrlInterceptor(&interceptor);});
        scene->resize(1100,730);session->setProperty("pinned",true);const auto windows=QGuiApplication::topLevelWindows().size();click("nav-youtube");QCOMPARE(session->property("selectedTab").toString(),QString("youtube"));auto *youtube=item("youtubePageLoader");QVERIFY(youtube);QQuickItem *page=nullptr;QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(youtube->property("item"))));QCOMPARE(qvariant_cast<QObject *>(page->property("session"))->property("service").toString(),QString("youtube"));
        click("nav-music");QTRY_VERIFY(item("musicSourceChoice"));chooseIndex("musicSourceChoice",2);auto *drawer=qvariant_cast<QObject *>(scene->property("drawerObject"));QCOMPARE(drawer->property("musicService").toString(),QString("youtube-music"));QCOMPARE(session->property("selectedTab").toString(),QString("music"));
        auto *stream=item("musicServiceLoader");QVERIFY(stream);QTRY_VERIFY(qvariant_cast<QQuickItem *>(stream->property("item")));auto *streamPage=qvariant_cast<QQuickItem *>(stream->property("item"));auto *streamSession=qvariant_cast<QObject *>(streamPage->property("session"));QVERIFY(streamSession);QVERIFY(!streamSession->property("audioMuted").toBool());click("nav-shortcuts");QVERIFY(!streamSession->property("audioMuted").toBool());QTRY_VERIFY(!session->property("interacting").toBool());click("nav-music");QVERIFY(!item("nav-spotify-web"));chooseIndex("musicSourceChoice",0);QVERIFY(streamSession->property("audioMuted").toBool());chooseIndex("musicSourceChoice",2);QVERIFY(!streamSession->property("audioMuted").toBool());QCOMPARE(qvariant_cast<QQuickItem *>(stream->property("item")),streamPage);chooseIndex("musicSourceChoice",0);QCOMPARE(drawer->property("musicService").toString(),QString());QVERIFY(item("mediaLyricsPanel")->isVisible());QCOMPARE(QGuiApplication::topLevelWindows().size(),windows);QVERIFY(!actions->busy());
    }
    void audioFilesCanBeChosenInsideMusicWithoutOpeningAnotherWindow(){
        QTemporaryDir music;const auto path=music.filePath("inside.wav");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QDataStream wav(&file);wav.setByteOrder(QDataStream::LittleEndian);wav.writeRawData("RIFF",4);wav<<quint32(96036);wav.writeRawData("WAVEfmt ",8);wav<<quint32(16)<<quint16(1)<<quint16(1)<<quint32(48000)<<quint32(96000)<<quint16(2)<<quint16(16);wav.writeRawData("data",4);wav<<quint32(96000);const QByteArray pcm(96000,0);wav.writeRawData(pcm.constData(),pcm.size());file.close();
        session->setProperty("pinned",true);click("nav-music");QTRY_VERIFY(item("addAudioFilesButton"));const auto windows=QGuiApplication::topLevelWindows().size();click("addAudioFilesButton");auto *picker=scene->findChild<QObject *>("audioFilePicker");QVERIFY(picker);QTRY_VERIFY(picker->property("visible").toBool());auto *browser=qvariant_cast<QObject *>(picker->property("browserObject"));QVERIFY(browser);QVERIFY(QMetaObject::invokeMethod(browser,"navigate",Q_ARG(QString,music.path())));QTRY_VERIFY(!browser->property("busy").toBool());QTRY_VERIFY(item("file-picker-entry-inside.wav"));click("file-picker-entry-inside.wav");click("chooseFilesPicker");
        auto *controller=qobject_cast<MediaController *>(backend->media());QVERIFY(controller);QTRY_COMPARE(controller->selected(),QString("local"));QCOMPARE(controller->localQueue().size(),1);QTRY_COMPARE(controller->track()["title"].toString(),QString("inside"));QCOMPARE(QGuiApplication::topLevelWindows().size(),windows);controller->clearLocal();
    }
    void wideDashboardNavigationAndAppearanceRemainFunctional() {
        scene->resize(1100,650);QTest::qWait(80);
        auto *drawer=qvariant_cast<QObject *>(scene->property("drawerObject"));QVERIFY(drawer);
        QTRY_VERIFY(drawer->property("dashboardLayout").toBool());
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");
        if(!captures.isEmpty()){QVERIFY(QDir().mkpath(captures));QVERIFY(scene->grabWindow().save(captures+"/dashboard-shortcuts.png"));}
        click("nav-music");QTRY_COMPARE(session->property("selectedTab").toString(),QString("music"));
        click("nav-shortcuts");QTRY_COMPARE(session->property("selectedTab").toString(),QString("shortcuts"));
        click("islandSettingsButton");QVERIFY(session->property("editing").toBool());
        chooseIndex("settingsAccentField",3);click("applySettingsButton");
        auto *prefs=qobject_cast<Preferences *>(backend->preferences());QVERIFY(prefs);QCOMPARE(prefs->values()["accent"].toString(),QString("amber"));
        click("islandSettingsButton");
        if(!captures.isEmpty()){QTest::qWait(100);QVERIFY(scene->grabWindow().save(captures+"/dashboard-settings.png"));}
        click("cancelShortcutButton");
    }
    void projectFolderPickerIsModalInsideTheCurrentIsland(){
        const auto directory=config.filePath("chosen project");QVERIFY(QDir().mkpath(directory));
        click("addProjectButton");const auto windows=QGuiApplication::topLevelWindows().size();click("browseProjectFolderButton");
        QQuickItem *choose=nullptr;QTRY_VERIFY((choose=item("chooseFolderPicker")) && choose->isVisible());QCOMPARE(choose->window(),scene);QCOMPARE(QGuiApplication::topLevelWindows().size(),windows);
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");if(!captures.isEmpty()){QVERIFY(QDir().mkpath(captures));QVERIFY(scene->grabWindow().save(captures+"/folder-picker.png"));}
        auto *drawer=qvariant_cast<QObject *>(scene->property("drawerObject"));QVERIFY(drawer);QVERIFY(drawer->property("controlPopupOpen").toBool());
        setText("folderPickerPath",directory);click("folderPickerGo");QTRY_VERIFY(item("chooseFolderPicker")->isEnabled());QTest::qWait(50);click("chooseFolderPicker");
        QTRY_COMPARE(item("shortcutTargetField")->property("text").toString(),directory);QTRY_VERIFY(!choose->isVisible());QVERIFY(session->property("opened").toBool());
    }
    void assistantFolderPickerChoosesWithoutStartingTheCliOrOpeningAnotherWindow(){
        auto *sections=qobject_cast<AssistantSections *>(backend->assistants());QVERIFY(sections);QVERIFY(sections->add("codex","Code","terminal"));QVERIFY(QMetaObject::invokeMethod(session,"open"));session->setProperty("selectedTab","assistant-codex");
        QTRY_VERIFY(item("browseAssistantFolderButton"));const auto directory=config.filePath("assistant project");QVERIFY(QDir().mkpath(directory));const auto windows=QGuiApplication::topLevelWindows().size();click("browseAssistantFolderButton");
        QQuickItem *choose=nullptr;QTRY_VERIFY((choose=item("chooseFolderPicker")) && choose->isVisible());QCOMPARE(choose->window(),scene);QCOMPARE(QGuiApplication::topLevelWindows().size(),windows);
        setText("folderPickerPath",directory);click("folderPickerGo");QTest::qWait(80);QTRY_VERIFY(choose->isEnabled());click("chooseFolderPicker");
        QTRY_COMPARE(sections->sections()[0].toMap()["directory"].toString(),directory);QVERIFY(!qobject_cast<TerminalSession *>(sections->terminalFor("assistant-codex"))->running());
    }
    void optionalFloatingMotionKeepsWindowGeometryBoundedWhenReversed(){
        Backend preview(config.filePath("soft-preview.json"),true);auto *prefs=preview.preferencesStore();auto values=prefs->values();values["hoverEnabled"]=false;values["floatingMotion"]="soft";QVERIFY(prefs->save(values,prefs->values()));
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(engine);component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/SoftFloatingFixture.qml"));
        std::unique_ptr<QQuickWindow> floating(qobject_cast<QQuickWindow *>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&preview)}})));QVERIFY2(floating,qPrintable(component.errorString()));floating->show();QVERIFY(QTest::qWaitForWindowExposed(floating.get()));QVERIFY(floating->property("surfaceAnimated").toBool());
        QSignalSpy widths(floating.get(),&QWindow::widthChanged),heights(floating.get(),&QWindow::heightChanged);
        floating->setProperty("expanded",true);QTest::qWait(60);floating->setProperty("expanded",false);QTest::qWait(40);floating->setProperty("expanded",true);QTRY_COMPARE(floating->property("revealProgress").toReal(),1.0);
        floating->setProperty("expanded",false);QTRY_COMPARE(floating->width(),236);QTRY_COMPARE(floating->height(),46);QVERIFY(widths.size()<=4);QVERIFY(heights.size()<=4);
        floating->setProperty("expanded",true);QTest::qWait(40);QVERIFY(QMetaObject::invokeMethod(floating.get(),"hideAfterSwitch"));QTRY_VERIFY(!floating->isVisible());QCOMPARE(floating->width(),236);QCOMPARE(floating->height(),46);
        QVERIFY(QMetaObject::invokeMethod(floating.get(),"reveal"));QVERIFY(QTest::qWaitForWindowExposed(floating.get()));QCOMPARE(floating->width(),236);QCOMPARE(floating->height(),46);floating->setProperty("expanded",true);QTRY_COMPARE(floating->property("revealProgress").toReal(),1.0);floating->setProperty("expanded",false);QTRY_COMPARE(floating->width(),236);
    }
    void floatingRevealDoesNotResizeItsWindowOnEveryAnimationFrame() {
        Backend preview(config.filePath("animated-preview.json"),true);
        auto *prefs=preview.preferencesStore();auto values=prefs->values();values["hoverEnabled"]=false;values["expandedWidth"]=740;values["animationsEnabled"]=true;
        QVERIFY(prefs->save(values,prefs->values()));
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(engine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/AnimatedFloatingFixture.qml"));
        std::unique_ptr<QQuickWindow> floating(qobject_cast<QQuickWindow *>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&preview)}})));
        QVERIFY2(floating,qPrintable(component.errorString()));floating->show();QVERIFY(QTest::qWaitForWindowExposed(floating.get()));
        QSignalSpy widths(floating.get(),&QWindow::widthChanged),heights(floating.get(),&QWindow::heightChanged);
        floating->setProperty("expanded",true);QTRY_COMPARE(floating->property("revealProgress").toReal(),1.0);
        floating->setProperty("expanded",false);QTRY_COMPARE(floating->property("revealProgress").toReal(),0.0);
        QTRY_COMPARE(floating->width(),236);QTRY_COMPARE(floating->height(),46);
        QVERIFY2(widths.size()<=4,qPrintable(QString::number(widths.size())));QVERIFY2(heights.size()<=4,qPrintable(QString::number(heights.size())));
    }
    void shortAppCardAlignsWithTheProjectBesideIt() {
        scene->resize(1100,650);
        for(const auto *label:{"Monitor","Browser"})QVERIFY(backend->saveItem({{"label",label},{"kind","command"},{"target","/bin/true"},{"arguments",QStringList{}}}));
        QVERIFY(backend->saveItem({{"label","Project"},{"kind","project"},{"target",config.path()},{"arguments",QStringList{}},
            {"project",QVariantMap{{"ide","clion"},{"terminal","konsole"},{"repositoryUrl",""},{"notesUrl",""}}}}));
        QVERIFY(backend->saveItem({{"label","Spotify"},{"kind","desktop"},{"target","local-editor.desktop"},{"arguments",QStringList{}}}));
        QString projectId,spotifyId;
        for(const auto &value:backend->entries()){const auto entry=value.toMap();if(entry["label"]=="Project")projectId=entry["id"].toString();if(entry["label"]=="Spotify")spotifyId=entry["id"].toString();}
        QFile saved(Backend::defaultConfigPath());QVERIFY(saved.open(QIODevice::ReadOnly));
        const auto before=saved.readAll();saved.close();QTest::qWait(60);QVERIFY(!scene->grabWindow().isNull());
        auto *project=item(qPrintable("shortcut-"+projectId));auto *spotify=item(qPrintable("shortcut-"+spotifyId));QVERIFY(project);QVERIFY(spotify);
        QCOMPARE(spotify->mapToScene(QPointF()).y(),project->mapToScene(QPointF()).y());
        QVERIFY(saved.open(QIODevice::ReadOnly));QCOMPARE(saved.readAll(),before);
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");
        if(!captures.isEmpty()){QVERIFY(QDir().mkpath(captures));QVERIFY(scene->grabWindow().save(captures+"/dashboard-card-alignment.png"));}
    }
    void topNavigationSupportsMouseSwipesAndKeepsPageGeometryStable() {
        scene->resize(1000,680);session->setProperty("pinned",true);QTest::qWait(80);QVERIFY(!scene->grabWindow().isNull());
        auto *navigation=item("pageNavigation"),*view=item("islandSwipeView");QVERIFY(navigation);QVERIFY(view);
        auto *links=item("nav-shortcuts"),*music=item("nav-music"),*terminal=item("nav-terminal");QVERIFY(links);QVERIFY(music);QVERIFY(terminal);
        QCOMPARE(links->mapToScene(QPointF()).y(),music->mapToScene(QPointF()).y());QCOMPARE(music->mapToScene(QPointF()).y(),terminal->mapToScene(QPointF()).y());
        QVERIFY(links->mapToScene(QPointF()).x()<music->mapToScene(QPointF()).x());QVERIFY(music->mapToScene(QPointF()).x()<terminal->mapToScene(QPointF()).x());
        auto drag=[&](QQuickItem *area,double from,double to,double row){
            const auto start=area->mapToScene(QPointF(area->width()*from,area->height()*row));
            const auto end=area->mapToScene(QPointF(area->width()*to,area->height()*row));
            QTest::mousePress(scene,Qt::LeftButton,Qt::NoModifier,start.toPoint());
            for(int i=1;i<=12;++i){QTest::mouseMove(scene,(start+(end-start)*(i/12.0)).toPoint(),12);QTest::qWait(8);}
            QTest::mouseRelease(scene,Qt::LeftButton,Qt::NoModifier,end.toPoint());
        };
        QSignalSpy widths(scene,&QWindow::widthChanged),heights(scene,&QWindow::heightChanged);
        drag(navigation,0.8,0.15,0.5);QTRY_COMPARE(session->property("selectedTab").toString(),QString("music"));
        drag(navigation,0.15,0.8,0.5);QTRY_COMPARE(session->property("selectedTab").toString(),QString("shortcuts"));
        QTest::qWait(260);drag(view,0.8,0.2,0.94);QTRY_COMPARE(session->property("selectedTab").toString(),QString("music"));
        auto *terminalSession=qobject_cast<TerminalSession *>(backend->terminal());QVERIFY(terminalSession);QVERIFY(!terminalSession->initialized());
        click("nav-terminal");QTRY_COMPARE(session->property("selectedTab").toString(),QString("terminal"));
        drag(navigation,0.15,0.8,0.5);QTRY_COMPARE(session->property("selectedTab").toString(),QString("music"));
        QCOMPARE(widths.size(),0);QCOMPARE(heights.size(),0);
    }
    void touchpadUsesHorizontalPixelsAndIgnoresVerticalScrollAndMomentum() {
        session->setProperty("pinned",true);
        auto *nav=item("pageNavigation");QVERIFY(nav);
        auto position=nav->mapToScene(nav->boundingRect().center());
        auto wheel=[&](QPoint pixels,Qt::ScrollPhase phase,Qt::KeyboardModifiers modifiers=Qt::NoModifier,QPoint angle=QPoint()) {
            QWheelEvent event(position,scene->mapToGlobal(position.toPoint()),pixels,angle,Qt::NoButton,modifiers,phase,false,Qt::MouseEventSynthesizedBySystem);
            QCoreApplication::sendEvent(scene,&event);
        };
        wheel({},Qt::ScrollBegin);wheel({-20,1},Qt::ScrollUpdate);wheel({-44,0},Qt::ScrollUpdate);
        QCOMPARE(session->property("selectedTab").toString(),QString("music"));
        wheel({-140,0},Qt::ScrollUpdate);wheel({-160,0},Qt::ScrollMomentum);
        QCOMPARE(session->property("selectedTab").toString(),QString("music"));wheel({},Qt::ScrollEnd);
        wheel({80,0},Qt::ScrollBegin);wheel({},Qt::ScrollEnd);
        QCOMPARE(session->property("selectedTab").toString(),QString("shortcuts"));
        wheel({1,-35},Qt::ScrollBegin);wheel({-150,0},Qt::ScrollUpdate);wheel({},Qt::ScrollEnd);
        QCOMPARE(session->property("selectedTab").toString(),QString("shortcuts"));
        wheel({-100,0},Qt::ScrollBegin,Qt::ControlModifier);wheel({},Qt::ScrollEnd,Qt::ControlModifier);
        QCOMPARE(session->property("selectedTab").toString(),QString("shortcuts"));
        wheel({},Qt::ScrollBegin);wheel({},Qt::ScrollUpdate,Qt::NoModifier,{-120,0});wheel({},Qt::ScrollEnd);
        QCOMPARE(session->property("selectedTab").toString(),QString("music"));
        auto *deck=item("islandSwipeView");QVERIFY(deck);
        position=deck->mapToScene(QPointF(deck->width()*0.85,deck->height()*0.94));
        wheel({-80,0},Qt::ScrollBegin);wheel({},Qt::ScrollEnd);
        QCOMPARE(session->property("selectedTab").toString(),QString("terminal"));
        // Terminal keeps wheel input; its header remains the navigation region.
        wheel({80,0},Qt::ScrollBegin);wheel({},Qt::ScrollEnd);
        QCOMPARE(session->property("selectedTab").toString(),QString("terminal"));
        position=nav->mapToScene(nav->boundingRect().center());
        wheel({80,0},Qt::ScrollBegin);wheel({},Qt::ScrollEnd);
        QCOMPARE(session->property("selectedTab").toString(),QString("music"));
    }
    void pageAnimationChangesSceneCoordinatesOnlyAtEndpoints() {
        scene->resize(1000,680);session->setProperty("pinned",true);QTest::qWait(80);
        auto *page=item("musicSwipePage");auto *deck=item("islandSwipeView");QVERIFY(page);QVERIFY(deck);
        QSignalSpy xs(page,SIGNAL(xChanged())),opacity(page,SIGNAL(opacityChanged()));
        QSignalSpy widths(scene,&QWindow::widthChanged),heights(scene,&QWindow::heightChanged);
        click("nav-music");QTRY_VERIFY(!deck->property("moving").toBool());
        QVERIFY(xs.size()<=2);QVERIFY(opacity.size()<=2);QCOMPARE(widths.size(),0);QCOMPARE(heights.size(),0);
    }
    void nativePagesStayInThePanelAndAutostartHonorsTheRendererGuard() {
        session->setProperty("pinned",true);
        auto *control=qobject_cast<SessionControl *>(backend->sessionControl());QVERIFY(control);
        QSignalSpy shown(control,&SessionControl::showRequested),requested(control,&SessionControl::pageRequested);
        click("nav-telegram");QCOMPARE(session->property("selectedTab").toString(),QString("telegram"));
        QTRY_VERIFY(item("startNativeTelegram"));auto *host=item("nativeTelegramHostLoader");QVERIFY(host);
        QVERIFY(!host->property("active").toBool());QCOMPARE(shown.size(),0);QCOMPARE(requested.size(),0);
        auto *native=qobject_cast<NativeAppSession *>(backend->nativeTelegram());QVERIFY(native);QVERIFY(!native->running());
        if(native->supported())QTRY_VERIFY(native->status().contains("OpenGL")); // attempted automatically; software renderer is refused
        click("nav-notion");QCOMPARE(session->property("selectedTab").toString(),QString("notion"));
        QTRY_VERIFY(item("nativeNotionPageLoader"));QTRY_VERIFY(item("nativeNotionHostLoader"));
        auto *notion=qobject_cast<NativeAppSession *>(backend->nativeNotion());QVERIFY(notion);QVERIFY(!notion->running());
        if(notion->supported())QTRY_VERIFY(notion->status().contains("OpenGL"));
        QCOMPARE(shown.size(),0);QCOMPARE(requested.size(),0);
    }
    void jarvisLocalPageRequestsUseTheExistingDrawerWithoutChangingMode(){
        auto *drawer=qvariant_cast<QObject *>(scene->property("drawerObject"));QVERIFY(drawer);
        auto *implementation=backend->findChild<Backend *>();QVERIFY(implementation);
        auto *state=qobject_cast<ModeState *>(backend->modeState());QVERIFY(state);
        const auto mode=state->mode();const auto panel=state->panelId();
        const auto windows=QGuiApplication::topLevelWindows().size();
        session->setProperty("selectedTab","shortcuts");session->setProperty("pinned",false);session->setProperty("opened",false);
        emit implementation->jarvisPageRequested("00000000-0000-0000-0000-000000000001","telegram");
        QTRY_COMPARE(session->property("selectedTab").toString(),QString("telegram"));
        QVERIFY(session->property("opened").toBool());QVERIFY(session->property("pinned").toBool());
        auto *loader=item("nativeTelegramPageLoader");QVERIFY(loader);QQuickItem *page=nullptr;
        QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));
        QCOMPARE(qvariant_cast<QObject *>(page->property("session")),backend->nativeTelegram());
        backend->acknowledgeJarvisPage("unrelated-request","notion",true);
        emit implementation->jarvisPageRequested("00000000-0000-0000-0000-000000000002","arbitrary-shell");
        QTest::qWait(30);QCOMPARE(session->property("selectedTab").toString(),QString("telegram"));
        emit implementation->jarvisPageRequested("00000000-0000-0000-0000-000000000003","home");
        QTRY_COMPARE(session->property("selectedTab").toString(),QString("home"));
        QCOMPARE(state->mode(),mode);QCOMPARE(state->panelId(),panel);
        QCOMPARE(QGuiApplication::topLevelWindows().size(),windows);
    }
    void usersAddAndRemoveAssistantSectionsAndCliStaysInsidePanel(){
        session->setProperty("pinned",true);
        auto *sections=qobject_cast<AssistantSections *>(backend->assistants());QVERIFY(sections);QVERIFY(sections->sections().isEmpty());
        auto *control=qobject_cast<SessionControl *>(backend->sessionControl());QVERIFY(control);QSignalSpy shown(control,&SessionControl::showRequested);
        click("sectionManagerButton");auto *manager=scene->findChild<QObject *>("sectionManager");QVERIFY(manager);QTRY_VERIFY(manager->property("visible").toBool());
        chooseIndex("sectionProvider",2);chooseIndex("newSectionMode",3);setText("sectionTitle","Coding");click("addSectionButton");QTRY_COMPARE(sections->sections().size(),1);
        QVERIFY(QMetaObject::invokeMethod(manager,"close"));click("nav-assistant-codex");
        QTRY_VERIFY(item("assistantTerminalView"));QCOMPARE(session->property("selectedTab").toString(),QString("assistant-codex"));QCOMPARE(shown.size(),0);
        auto *terminal=qobject_cast<TerminalSession *>(sections->terminalFor("assistant-codex"));QVERIFY(terminal);QVERIFY(!terminal->running());
        QPointer<QQuickItem> retained(item("assistantPage-assistant-codex"));QVERIFY(retained);
        QVERIFY(sections->add("claude-code"));QCOMPARE(item("assistantPage-assistant-codex"),retained.data());
        click("sectionManagerButton");click("removeSection-assistant-codex");QTRY_COMPARE(session->property("selectedTab").toString(),QString("shortcuts"));QTRY_VERIFY(retained.isNull());
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");if(!captures.isEmpty()){QTest::qWait(250);QVERIFY(QDir().mkpath(captures));QVERIFY(scene->grabWindow().save(captures+"/user-sections.png"));}
    }
    void motionStylesSaveAndMinimalKeepsPagePositionsFixed() {
        auto *prefs=qobject_cast<Preferences *>(backend->preferences());QVERIFY(prefs);
        QCOMPARE(prefs->values()["motionStyle"].toString(),QString("minimal"));
        click("islandSettingsButton");chooseIndex("settingsMotionField",1);click("applySettingsButton");
        QCOMPARE(prefs->values()["motionStyle"].toString(),QString("fade"));
        click("islandSettingsButton");chooseIndex("settingsMotionField",0);click("applySettingsButton");
        click("nav-music");auto *page=item("musicSwipePage");QVERIFY(page);QCOMPARE(page->x(),0.0);
    }
    void focusedNativeHostCanReturnToIslandControls() {
        const QUrl source=QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/NativeRasterHost.qml");
        QQmlComponent component(engine,source);
        std::unique_ptr<QQuickItem> host(qobject_cast<QQuickItem *>(component.create()));
        QVERIFY2(host,qPrintable(component.errorString()));
        host->setParentItem(scene->contentItem());
        host->setSize({240,120});
        host->forceActiveFocus();
        QTRY_VERIFY(host->hasActiveFocus());
        QSignalSpy returnToControls(host.get(),SIGNAL(controlsFocusRequested()));
        QTest::keyClick(scene,Qt::Key_F6);
        QCOMPARE(returnToControls.size(),0);
        QTest::keyClick(scene,Qt::Key_F6,Qt::ShiftModifier);
        QCOMPARE(returnToControls.size(),1);
    }
    void nativePageStartsOnceRetainsSessionAndDoesNotFightManualStop() {
        NativeFixtureInterceptor interceptor;QQmlEngine nativeEngine;nativeEngine.addUrlInterceptor(&interceptor);
        QQmlComponent component(&nativeEngine);
        component.setData(R"QML(
import QtQuick
import QtQuick.Window
Window {
    id:nativeWindow
    width:700;height:480
    property bool pageActive:false
    property alias client:client
    QtObject {
        id:client
        property bool supported:true
        property bool running:false
        property bool attached:false
        property string applicationName:"Telegram"
        property string service:"telegram"
        property string status:"fixture"
        property int preparations:0
        property int launches:0
        property int stops:0
        signal changed()
        onAttachedChanged: changed()
        function prepare(window){preparations++;return true;}
        function start(){launches++;running=true;return true;}
        function stop(){stops++;running=false;}
        function hostFailed(message){status=message;}
    }
    QtObject {id:actions;property bool webSupported:true}
    NativeAppPane {objectName:"autoNativePane";anchors.fill:parent;visible:nativeWindow.pageActive;session:client;sessionActions:actions}
}
)QML",QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/NativeAutoFixture.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(component.create()));
        QVERIFY2(window,qPrintable(component.errorString()));window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        auto *client=qvariant_cast<QObject *>(window->property("client"));QVERIFY(client);
        QCOMPARE(client->property("launches").toInt(),0);
        window->setProperty("pageActive",true);QTRY_COMPARE(client->property("launches").toInt(),1);
        auto *pane=find(window->contentItem(),"autoNativePane");
        QVERIFY(pane);
        auto *app=find(pane,"nativeModeApp"), *web=find(pane,"nativeModeWeb"), *options=find(pane,"nativeAppOptions");
        QVERIFY(app && web && options);QVERIFY(app->isVisible());QVERIFY(app->property("highlighted").toBool());
        QSignalSpy mode(pane,SIGNAL(serviceModeRequested(QString)));
        QVERIFY(app->property("checked").toBool());QVERIFY(!web->property("checked").toBool());
        auto pressMode = [&](QQuickItem *button) {
            QTest::mouseClick(window.get(),Qt::LeftButton,Qt::NoModifier,button->mapToScene(button->boundingRect().center()).toPoint());
        };
        pressMode(app);QCOMPARE(mode.size(),0);QVERIFY(app->property("checked").toBool());
        web->forceActiveFocus();QTest::keyClick(window.get(),Qt::Key_Space);
        QTRY_COMPARE(mode.size(),1);QCOMPARE(mode.at(0).first().toString(),"telegram-web");
        QVERIFY(app->property("checked").toBool());QVERIFY(!web->property("checked").toBool());
        client->setProperty("service","telegram-web");
        QTRY_VERIFY(web->property("checked").toBool());QVERIFY(!app->property("checked").toBool());
        QTest::keyClick(window.get(),Qt::Key_Space);QCOMPARE(mode.size(),1);QVERIFY(web->property("checked").toBool());
        pressMode(app);QTRY_COMPARE(mode.size(),2);QCOMPARE(mode.at(1).first().toString(),"telegram");
        client->setProperty("service","telegram");
        QTRY_VERIFY(app->property("checked").toBool());QVERIFY(!web->property("checked").toBool());
        window->requestActivate();QTRY_VERIFY(window->isActive());
        // Selecting a page may request input when its client maps. Moving to
        // another control first must cancel that delayed handoff.
        app->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(pane,"requestClientFocus",Q_ARG(QVariant,QVariant::fromValue(app))));
        options->forceActiveFocus();client->setProperty("attached",true);QTest::qWait(20);
        QVERIFY(options->hasActiveFocus());QVERIFY(!pane->property("focused").toBool());
        client->setProperty("attached",false);
        QVERIFY(QMetaObject::invokeMethod(pane,"requestClientFocus",Q_ARG(QVariant,QVariant::fromValue(options))));
        client->setProperty("attached",true);QTRY_VERIFY(pane->property("focused").toBool());
        auto *host=find(pane,"nativeTelegramHostLoader");QVERIFY(host);
        const auto viewport=host->size();
        QVERIFY(QMetaObject::invokeMethod(options,"clicked"));QTRY_VERIFY(pane->property("popupOpen").toBool());
        auto *diagnostics=find(window->contentItem(),"nativeInputStatusAction");QVERIFY(diagnostics);
        QTest::mouseClick(window.get(),Qt::LeftButton,Qt::NoModifier,diagnostics->mapToScene(diagnostics->boundingRect().center()).toPoint());
        QQuickItem *inputStatus = nullptr;
        QTRY_VERIFY((inputStatus = find(window->contentItem(),"nativeInputStatusText")) && inputStatus->hasActiveFocus());
        QCOMPARE(host->size(),viewport);
        QTest::keyClick(window.get(),Qt::Key_Escape);QTRY_VERIFY(!pane->property("popupOpen").toBool());
        QVERIFY(options->hasActiveFocus());
        window->setProperty("pageActive",false);window->setProperty("pageActive",true);QTest::qWait(30);
        QCOMPARE(client->property("launches").toInt(),1);QCOMPARE(client->property("preparations").toInt(),1);
        QVERIFY(QMetaObject::invokeMethod(client,"stop"));QTest::qWait(30);QVERIFY(!client->property("running").toBool());
        QCOMPARE(client->property("launches").toInt(),1);
        window->setProperty("pageActive",false);window->setProperty("pageActive",true);QTRY_COMPARE(client->property("launches").toInt(),2);
        window->setProperty("pageActive",false);QMetaObject::invokeMethod(client,"stop");client->setProperty("supported",false);
        window->setProperty("pageActive",true);QTest::qWait(30);QCOMPARE(client->property("launches").toInt(),2);
    }
    void browserAccountHandoffDoesNotAutostartOverTheOwnedProfile() {
        NativeFixtureInterceptor interceptor;QQmlEngine nativeEngine;nativeEngine.addUrlInterceptor(&interceptor);
        QQmlComponent component(&nativeEngine);
        component.setData(R"QML(
import QtQuick
import QtQuick.Window
Window {
    id:accountWindow
    width:760;height:480
    property bool pageActive:true
    property alias client:client
    QtObject {
        id:client
        property bool supported:true
        property bool running:false
        property bool attached:false
        property bool isWebHost:true
        property bool browserHost:true
        property string rendererName:"Firefox"
        property bool accountWindowSupported:true
        property bool accountWindowOpen:false
        property bool accountWindowBusy:false
        property string applicationName:"YouTube"
        property string service:"youtube"
        property string status:"fixture"
        property int preparations:0
        property int launches:0
        property int signIns:0
        property int finishRequests:0
        signal changed()
        signal accountWindowFinished()
        function prepare(window){preparations++;return true;}
        function start(){launches++;running=true;attached=true;changed();return true;}
        function stop(){running=false;attached=false;changed();}
        function hostFailed(message){status=message;}
        function openAccountWindow(){signIns++;accountWindowOpen=true;stop();return true;}
        function returnToIsland(){finishRequests++;return true;}
        function closeAccountNormally(){accountWindowOpen=false;changed();accountWindowFinished();}
    }
    QtObject {id:actions;property bool webSupported:true}
    NativeAppPane {objectName:"accountPane";anchors.fill:parent;visible:accountWindow.pageActive;session:client;sessionActions:actions}
}
)QML",QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/AccountHandoffFixture.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(component.create()));
        QVERIFY2(window,qPrintable(component.errorString()));window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        auto *client=qvariant_cast<QObject *>(window->property("client"));QVERIFY(client);
        QTRY_COMPARE(client->property("launches").toInt(),1);
        auto *button=find(window->contentItem(),"nativeAccountSignIn");QVERIFY(button);QVERIFY(button->isVisible());
        auto press=[&]{QTest::mouseClick(window.get(),Qt::LeftButton,Qt::NoModifier,button->mapToScene({button->width()/2,button->height()/2}).toPoint());};
        press();QTRY_VERIFY(client->property("accountWindowOpen").toBool());QCOMPARE(client->property("signIns").toInt(),1);
        window->setProperty("pageActive",false);window->setProperty("pageActive",true);QTest::qWait(80);
        QCOMPARE(client->property("launches").toInt(),1);QCOMPARE(client->property("preparations").toInt(),1);
        QCOMPARE(button->property("text").toString(),QString("Finish sign-in"));
        press();QTest::qWait(40);QVERIFY(client->property("accountWindowOpen").toBool());
        QCOMPARE(client->property("finishRequests").toInt(),1);QCOMPARE(client->property("launches").toInt(),1);
        QVERIFY(QMetaObject::invokeMethod(client,"closeAccountNormally"));
        QTRY_COMPARE(client->property("launches").toInt(),2);QTest::qWait(40);
        QCOMPARE(client->property("preparations").toInt(),2);QCOMPARE(client->property("launches").toInt(),2);
        window->setProperty("pageActive",false);
        window->setProperty("pageActive",true);
        auto *pane=find(window->contentItem(),"accountPane");QVERIFY(pane);
        QTRY_VERIFY(pane->property("autoAttempted").toBool());
        auto *options=find(pane,"nativeAppOptions");QVERIFY(options);
        QVERIFY(QMetaObject::invokeMethod(options,"clicked"));
        QQuickItem *stop=nullptr;
        QTRY_VERIFY((stop=find(window->contentItem(),"stopNativeYouTube")) && stop->isVisible());
        QTest::mouseClick(window.get(),Qt::LeftButton,Qt::NoModifier,stop->mapToScene(stop->boundingRect().center()).toPoint());
        QTRY_VERIFY(!client->property("running").toBool());QTest::qWait(80);
        QCOMPARE(client->property("launches").toInt(),2);
        auto *retry=find(pane,"startNativeYouTube");QVERIFY(retry && retry->isVisible());
        QTest::mouseClick(window.get(),Qt::LeftButton,Qt::NoModifier,retry->mapToScene(retry->boundingRect().center()).toPoint());
        QTRY_COMPARE(client->property("launches").toInt(),3);
        QVERIFY(QMetaObject::invokeMethod(client,"stop"));QTest::qWait(40);
        QCOMPARE(client->property("launches").toInt(),3);
        window->setProperty("pageActive",false);
        window->setProperty("pageActive",true);
        QTRY_COMPARE(client->property("launches").toInt(),4);
        QVERIFY(QMetaObject::invokeMethod(client,"stop"));
        window->setProperty("pageActive",false);
        QVERIFY(pane->setProperty("openOnVisit",false));
        window->setProperty("pageActive",true);
        QTRY_VERIFY(pane->property("waitingForOpen").toBool());
        QCOMPARE(client->property("launches").toInt(),4);
        QTest::mouseClick(window.get(),Qt::LeftButton,Qt::NoModifier,retry->mapToScene(retry->boundingRect().center()).toPoint());
        QTRY_COMPARE(client->property("launches").toInt(),5);
    }
    void actualAddEditAndConfirmedRemovalPersist() {
        click("addShortcutButton");
        QTRY_VERIFY(session->property("editing").toBool());
        session->setProperty("hovered", false);
        QTest::qWait(90);
        QVERIFY(session->property("opened").toBool()); // input form keeps island open
        click("shortcutNameField");
        QTest::keyClick(scene, Qt::Key_A);
        QCOMPARE(item("shortcutNameField")->property("text").toString(), "a");
        setText("shortcutNameField", "My repo");
        setText("shortcutTargetField", "https://example.org/project");
        click("saveShortcutButton");
        QVERIFY(!session->property("editing").toBool());
        QCOMPARE(backend->entries().size(), 5);
        const auto added = backend->entries().last().toMap();
        const auto id = added.value("id").toString();
        session->setProperty("hovered", true);
        click("islandManageButton");
        const auto editName = ("edit-" + id).toUtf8();
        click(editName.constData());
        setText("shortcutNameField", "Changed repo");
        click("saveShortcutButton");
        QCOMPARE(backend->entries().last().toMap()["label"].toString(), "Changed repo");
        QCOMPARE(backend->entries().last().toMap()["id"].toString(), id);
        const auto removeName = ("remove-" + id).toUtf8();
        click(removeName.constData());
        QCOMPARE(backend->entries().size(), 5); // first click asks for confirmation
        click("confirmRemoveButton");
        QCOMPARE(backend->entries().size(), 4);
        Backend loaded(Backend::defaultConfigPath(), true);
        QCOMPARE(loaded.count(), 4);
    }
    void searchFiltersWithoutChangingSavedOrder() {
        setText("shortcutSearchField", "nOtIoN");
        QTRY_VERIFY(item("shortcut-notion") && item("shortcut-notion")->isVisible());
        QTRY_VERIFY(!item("shortcut-github"));
        QCOMPARE(backend->entries().size(), 4);
        setText("shortcutSearchField", "nothing matches");
        QTRY_VERIFY(!item("shortcut-notion"));
        setText("shortcutSearchField", "");
        QTRY_VERIFY(item("shortcut-github"));
        QCOMPARE(backend->entries().first().toMap()["id"].toString(), "github");
    }
    void settingsApplyCancelAndDefaultsDoNotChangeShortcuts() {
        auto *prefs = qobject_cast<Preferences *>(backend->preferences()); QVERIFY(prefs);
        QFile shortcuts(Backend::defaultConfigPath()); QVERIFY(shortcuts.open(QIODevice::ReadOnly));
        const auto originalBytes = shortcuts.readAll(); shortcuts.close();
        click("islandSettingsButton"); QVERIFY(session->property("editing").toBool());
        session->setProperty("hovered", false); QTest::qWait(90); QVERIFY(session->property("opened").toBool());
        chooseIndex("settingsThemeField", 1); chooseIndex("settingsAccentField", 1);
        QVERIFY(item("settingsHoverField")->setProperty("checked", false));
        QVERIFY(item("settingsOpenDelayField")->setProperty("value", 600));
        QVERIFY(item("settingsCloseDelayField")->setProperty("value", 1200));
        QVERIFY(item("settingsTopGapField")->setProperty("value", 92));
        QVERIFY(item("settingsWidthField")->setProperty("value", 700));
        QVERIFY(item("settingsAnimationsField")->setProperty("checked", false));
        session->setProperty("hovered", true); click("applySettingsButton");
        QVERIFY(!session->property("editing").toBool());
        QCOMPARE(prefs->values()["theme"].toString(), "light"); QCOMPARE(prefs->values()["accent"].toString(), "blue");
        QCOMPARE(prefs->values()["expandedWidth"].toInt(), 700); QCOMPARE(prefs->values()["floatingTopGap"].toInt(), 92);
        QCOMPARE(prefs->values()["openDelayMs"].toInt(), 600); QCOMPARE(prefs->values()["closeDelayMs"].toInt(), 1200);
        QVERIFY(!prefs->values()["hoverEnabled"].toBool()); QVERIFY(!prefs->values()["animationsEnabled"].toBool());
        auto *drawer = qvariant_cast<QObject *>(scene->property("drawerObject")); QVERIFY(drawer);
        QCOMPARE(drawer->property("backgroundColor").value<QColor>(), QColor("#f3f6f7"));
        const auto saved = prefs->values();
        click("islandSettingsButton"); chooseIndex("settingsThemeField", 0); click("cancelShortcutButton");
        QCOMPARE(prefs->values(), saved);
        click("islandSettingsButton"); click("settingsDefaultsButton"); click("cancelShortcutButton");
        QCOMPARE(prefs->values(), saved);
        click("islandSettingsButton");
        auto *numeric = item("settingsWidthField"); QVERIFY(numeric);
        auto *input = qvariant_cast<QQuickItem *>(numeric->property("contentItem")); QVERIFY(input);
        input->forceActiveFocus(); QTest::keyClick(scene, Qt::Key_A, Qt::ControlModifier);
        for (const auto key : {Qt::Key_7, Qt::Key_4, Qt::Key_0}) QTest::keyClick(scene, key);
        click("applySettingsButton");
        QCOMPARE(prefs->values()["expandedWidth"].toInt(), 740);
        click("islandSettingsButton"); click("settingsDefaultsButton"); click("applySettingsButton");
        QCOMPARE(prefs->values(), Preferences::defaultValues());
        QVERIFY(shortcuts.open(QIODevice::ReadOnly)); QCOMPARE(shortcuts.readAll(), originalBytes);
    }
    void settingsEditTheSharedMouseResizedDimensions() {
        auto *prefs = qobject_cast<Preferences *>(backend->preferences());
        QVERIFY(prefs);
        auto values = prefs->values();
        values["floatingCustomSize"] = true;
        values["floatingExpandedWidth"] = 1135;
        values["floatingExpandedHeight"] = 768;
        QVERIFY(prefs->save(values, prefs->values()));
        click("islandSettingsButton");
        QCOMPARE(item("settingsWidthField")->property("value").toInt(), 1135);
        QCOMPARE(item("settingsHeightField")->property("value").toInt(), 768);
        item("settingsWidthField")->setProperty("value", 1204);
        item("settingsHeightField")->setProperty("value", 675);
        click("applySettingsButton");
        QCOMPARE(prefs->values()["floatingExpandedWidth"].toInt(), 1204);
        QCOMPARE(prefs->values()["floatingExpandedHeight"].toInt(), 675);
        QVERIFY(prefs->values()["floatingCustomSize"].toBool());
    }
    void settingsDraftSurvivesExternalChangesAndRejectsStaleApply() {
        auto *prefs = qobject_cast<Preferences *>(backend->preferences()); QVERIFY(prefs);
        click("islandSettingsButton"); QVERIFY(item("settingsWidthField")->setProperty("value", 800));
        Preferences other(prefs->path()); auto remote = other.values(); remote["theme"] = "light";
        QVERIFY(other.save(remote, other.values())); QTRY_COMPARE(prefs->values()["theme"].toString(), "light");
        QCOMPARE(item("settingsWidthField")->property("value").toInt(), 800);
        click("applySettingsButton"); QVERIFY(session->property("editing").toBool());
        QCOMPARE(prefs->values()["expandedWidth"].toInt(), 560);
        QVERIFY(prefs->status().contains("changed elsewhere"));
        click("cancelShortcutButton"); click("islandSettingsButton");
        QCOMPARE(item("settingsThemeField")->property("currentIndex").toInt(), 1);
    }
    void systemThemeRowsFollowBackgroundAndChosenAccent() {
        const auto originalPalette = QGuiApplication::palette();
        const auto restore = qScopeGuard([originalPalette] { QGuiApplication::setPalette(originalPalette); });
        auto purple = originalPalette;
        purple.setColor(QPalette::Window, QColor("#181724")); purple.setColor(QPalette::Base, QColor("#1f1d2d"));
        purple.setColor(QPalette::WindowText, QColor("#d9d5ec")); purple.setColor(QPalette::Text, QColor("#d9d5ec"));
        QGuiApplication::setPalette(purple);
        auto *prefs = qobject_cast<Preferences *>(backend->preferences()); QVERIFY(prefs);
        auto values = prefs->values(); values["theme"] = "system"; values["accent"] = "violet"; values["animationsEnabled"] = false;
        QVERIFY(prefs->save(values,prefs->values()));
        auto *drawer = qvariant_cast<QObject *>(scene->property("drawerObject")); QVERIFY(drawer);
        QTRY_COMPARE(drawer->property("backgroundColor").value<QColor>(), QColor("#181724"));
        QTest::mouseMove(scene, QPoint(5,590));
        auto *row = item("shortcut-github"); QVERIFY(row);
        auto *background = qvariant_cast<QQuickItem *>(row->property("background")); QVERIFY(background);
        QTRY_VERIFY(background->property("color").value<QColor>() != QColor("#1b2c36"));
        QTRY_VERIFY(background->property("color").value<QColor>().blue() > background->property("color").value<QColor>().green());
        const auto violet = background->property("color").value<QColor>();
        values["accent"] = "mint"; QVERIFY(prefs->save(values,prefs->values()));
        QTRY_VERIFY(background->property("color").value<QColor>() != violet);
    }
    void musicAndEmbeddedTerminalPagesWorkWithoutExternalWindows() {
        auto *terminal=qobject_cast<TerminalSession*>(backend->terminal());QVERIFY(terminal);
        terminal->setHelperExecutable(QStringLiteral(ISLAND_TEST_PTY));
        const auto oldShell=qgetenv("SHELL");const auto restoreShell=qScopeGuard([oldShell]{qputenv("SHELL",oldShell);});qputenv("SHELL","/bin/sh");
        QVERIFY(backend->saveItem({{"label","Embedded project"},{"kind","project"},{"target",config.path()},{"arguments",QStringList{}},
            {"project",QVariantMap{{"ide",""},{"terminal","konsole"},{"repositoryUrl",""},{"notesUrl",""}}}}));
        QVERIFY(backend->prepareProjectTerminal(backend->entries().last().toMap()["id"].toString()));QCOMPARE(terminal->directory(),config.path());
        click("nav-music");QTRY_VERIFY(item("mediaTrackTitle"));
        auto *lyrics=qobject_cast<LyricsController*>(backend->lyrics());QVERIFY(lyrics);
        lyrics->setTrack({{"title","UI fixture"},{"artist","Fixture artist"},{"lyrics","Our own UI lyrics fixture"}});
        QTRY_VERIFY(item("plainLyricsText"));QTRY_COMPARE(item("plainLyricsText")->property("text").toString(),"Our own UI lyrics fixture");
        click("nav-shortcuts");
        auto *drawer=qvariant_cast<QObject*>(scene->property("drawerObject"));QVERIFY(drawer);
        QSignalSpy external(drawer,SIGNAL(launchRequested(QString)));click("shortcut-terminal");QCOMPARE(external.size(),0);
        QTRY_VERIFY(item("embeddedTerminalSurface"));
        auto *surface=qobject_cast<TerminalView*>(item("embeddedTerminalSurface"));QVERIFY(surface);
        QTRY_VERIFY(surface->hasActiveFocus());QTRY_VERIFY(terminal->running());
        item("pageNavigation")->forceActiveFocus();QVERIFY(!surface->hasActiveFocus());
        QSignalSpy keyboardRequested(drawer,SIGNAL(keyboardActivationRequested()));click("embeddedTerminalFocus");QTRY_VERIFY(surface->hasActiveFocus());QVERIFY(keyboardRequested.size()>0);
        terminal->paste("printf 'ISLAND_DRAWER_TTY\\n'");QTest::keyClick(scene,Qt::Key_Return);
        QTRY_VERIFY(terminal->plainText().contains("ISLAND_DRAWER_TTY\n"));
        session->setProperty("hovered",false);QTest::qWait(90);QVERIFY(session->property("opened").toBool());
        QTest::keyClick(scene,Qt::Key_Escape);QVERIFY(session->property("opened").toBool());
        click("nav-shortcuts");QTRY_VERIFY(item("embeddedTerminalSurface") && !item("embeddedTerminalSurface")->isVisible());QVERIFY(terminal->running());
        click("nav-terminal");QTRY_VERIFY(item("embeddedTerminalSurface"));QVERIFY(terminal->plainText().contains("ISLAND_DRAWER_TTY"));
        terminal->stop();QTRY_VERIFY(!terminal->running());
        session->setProperty("hovered",true);click("nav-shortcuts");
    }
    void rememberedMediaPagesLoadWhenDrawerIsCreated() {
        for (const auto &tab : {QStringLiteral("music"),QStringLiteral("terminal")}) {
            QQmlComponent component(engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_EDITOR_FIXTURE)));
            std::unique_ptr<QQuickWindow> reopened(qobject_cast<QQuickWindow*>(component.createWithInitialProperties({{"initialPage",tab}})));
            QVERIFY2(reopened,qPrintable(component.errorString()));
            QVERIFY(QTest::qWaitForWindowExposed(reopened.get()));
            const auto name=tab=="music"?QStringLiteral("mediaTrackTitle"):QStringLiteral("embeddedTerminalSurface");
            QQuickItem *pageItem=nullptr;
            QTRY_VERIFY((pageItem=find(reopened->contentItem(),name)) && pageItem->isVisible() && pageItem->width()>0 && pageItem->height()>0);
        }
    }
    void spotifyPointerKeepsDrawerOpenWhenOuterHoverIsLost() {
        click("nav-music");click("spotifyBrowseButton");
        auto *client=item("spotifyClientIdField");QVERIFY(client);
        auto *presence=item("drawerPointerPresence");QVERIFY(presence);
        session->setProperty("pinned",false);
        session->setProperty("hovered",false);
        QTest::mouseMove(scene,client->mapToScene(QPointF(client->width()/2,client->height()/2)).toPoint());
        QTRY_VERIFY(presence->property("containsPointer").toBool());
        QTRY_VERIFY(session->property("contentHovered").toBool());
        QTest::qWait(100);QVERIFY(session->property("opened").toBool());
        session->setProperty("pendingActivation",true);session->setProperty("selectedTab","shortcuts");
        QVERIFY(!session->property("pendingActivation").toBool());
        QTest::mouseMove(scene,QPoint(-20,-20));QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(scene,&leave);
        QTRY_VERIFY(!session->property("contentHovered").toBool());
        QTRY_VERIFY(!session->property("opened").toBool());
    }
    void panelWebActionsSelectTheLocalDrawerWithoutChangingMode(){
        auto *actions=qobject_cast<SessionControl *>(backend->sessionControl());QVERIFY(actions);
        if(!actions->webSupported())QSKIP("This optional build omits WebEngine.");
        WebFixtureInterceptor interceptor;engine->addUrlInterceptor(&interceptor);
        const auto removeInterceptor=qScopeGuard([&]{engine->removeUrlInterceptor(&interceptor);});
        auto *sections=qobject_cast<AssistantSections *>(backend->assistants());QVERIFY(sections);
        QVERIFY(sections->add("chatgpt"));QVERIFY(sections->add("openrouter"));QVERIFY(sections->add("claude-code"));
        QFile mode(config.filePath("dev-island/mode.json"));QByteArray before;
        if(mode.open(QIODevice::ReadOnly)){before=mode.readAll();mode.close();}
        for(const auto &id:{"assistant-chatgpt","assistant-openrouter"}){
            actions->openAssistant(id);QCOMPARE(session->property("selectedTab").toString(),QString(id));QVERIFY(!actions->busy());
            QQuickItem *loader=nullptr;QTRY_VERIFY((loader=find(scene->contentItem(),QString("assistantPage-")+id)));
            QQuickItem *page=nullptr;QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));QVERIFY(page->isVisible());
            auto *client=qobject_cast<NativeAppSession *>(qvariant_cast<QObject *>(page->property("session")));
            QVERIFY(client);QVERIFY(client->isWebHost());QCOMPARE(client->launchPlan()["arguments"].toStringList().first(),QString("--embedded-web-client"));
        }
        actions->openSpotifyWeb();QCOMPARE(session->property("selectedTab").toString(),QString("music"));QCOMPARE(qvariant_cast<QObject *>(scene->property("drawerObject"))->property("musicService").toString(),QString("spotify-web"));QVERIFY(!actions->busy());
        QVERIFY(!qobject_cast<TerminalSession *>(sections->terminalFor("assistant-claude-code"))->running());
        QByteArray after;if(mode.open(QIODevice::ReadOnly))after=mode.readAll();QCOMPARE(after,before);
    }
    void accountBrowserTemporarilyCollapsesAndReturnsToItsService() {
        Backend app(config.filePath("account-window-drawer.json"),false);app.setWebAvailable(true);
        WebFixtureInterceptor interceptor;QQmlEngine webEngine;webEngine.addUrlInterceptor(&interceptor);
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(&webEngine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/AccountDrawerFixture.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&app)},{"initialPage","youtube"}})));
        QVERIFY2(window,qPrintable(component.errorString()));window->setProperty("expanded",true);window->setProperty("pinned",true);window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        auto *drawer=find(window->contentItem(),"shortcutDrawer");QVERIFY(drawer);
        auto *state=qvariant_cast<QObject *>(drawer->property("session"));QVERIFY(state);
        for(const QString &service:{QStringLiteral("youtube"),QStringLiteral("notion-web")}) {
            state->setProperty("selectedTab",service);state->setProperty("opened",true);
            QQuickItem *loader=nullptr;QTRY_VERIFY((loader=find(window->contentItem(),service=="youtube"?"youtubePageLoader":"notionPageLoader")));
            QQuickItem *page=nullptr;QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));
            QPointer<QQuickItem> retained(page);
            QVERIFY(QMetaObject::invokeMethod(page,"accountWindowShown"));QTRY_VERIFY(!state->property("opened").toBool());
            QVERIFY(retained); // Collapse must retain the owned account/profile handoff.
            state->setProperty("selectedTab","home");
            QVERIFY(QMetaObject::invokeMethod(page,"accountReturned"));QTRY_VERIFY(state->property("opened").toBool());
            QCOMPARE(state->property("selectedTab").toString(),service);QVERIFY(retained);
        }
    }
    void lowMemoryRetiresIdleWebPagesAndKeepsMediaAndOwnedSessions() {
        Backend app(config.filePath("idle-web-items.json"),false);app.setWebAvailable(true);
        auto *sections=app.assistantSections();QVERIFY(sections->add("codex","Idle web","web"));
        WebFixtureInterceptor interceptor;QQmlEngine webEngine;webEngine.addUrlInterceptor(&interceptor);
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(&webEngine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/IdleWebFixture.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&app)},{"initialPage","assistant-codex"}})));
        QVERIFY2(window,qPrintable(component.errorString()));window->setProperty("expanded",true);window->setProperty("pinned",true);window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        auto *drawer=find(window->contentItem(),"shortcutDrawer");QVERIFY(drawer);
        auto *state=qvariant_cast<QObject *>(drawer->property("session"));QVERIFY(state);
        QQuickItem *loader=nullptr;QTRY_VERIFY((loader=find(window->contentItem(),"assistantPage-assistant-codex")));
        QQuickItem *page=nullptr;QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));
        QPointer<QQuickItem> retained(page);
        auto *ownedSession=qvariant_cast<QObject *>(page->property("session"));QVERIFY(ownedSession);
        auto *release=loader->findChild<QObject *>("idleWebRelease-assistant-codex");QVERIFY(release);
        QVERIFY(release->setProperty("interval",50));
        state->setProperty("selectedTab","home");QTRY_VERIFY(!loader->isVisible());
        QTest::qWait(100);QVERIFY(retained); // Balanced mode retains drafts and pages.
        auto draft=app.preferencesStore()->values();draft["webMemoryMode"]="low-memory";
        QVERIFY(app.preferencesStore()->save(draft,app.preferencesStore()->values()));
        QTRY_VERIFY(retained.isNull());QVERIFY(loader->property("source").toUrl().isEmpty());
        state->setProperty("selectedTab","assistant-codex");
        QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));
        QCOMPARE(qvariant_cast<QObject *>(page->property("session")),ownedSession);
        QCOMPARE(page->property("resourceSettings").toMap()["webMemoryMode"].toString(),QString("low-memory"));
        QPointer<QQuickItem> accountPage(page);page->setProperty("accountWindowOpen",true);
        state->setProperty("selectedTab","home");QTest::qWait(120);QVERIFY(accountPage);
        page->setProperty("accountWindowOpen",false);QTRY_VERIFY(accountPage.isNull());
        state->setProperty("selectedTab","assistant-codex");
        QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));
        QQmlComponent fakeSession(&webEngine);fakeSession.setData(R"QML(
import QtQuick
QtObject {
    property bool running:true
    property int stops:0
    signal changed()
    function stop(){stops++;changed();}
    function finishNormally(){running=false;changed();}
}
)QML",QUrl());
        std::unique_ptr<QObject> closingSession(fakeSession.create());QVERIFY2(closingSession,qPrintable(fakeSession.errorString()));
        page->setProperty("session",QVariant::fromValue(closingSession.get()));QPointer<QQuickItem> closingPage(page);
        state->setProperty("selectedTab","home");QTRY_COMPARE(closingSession->property("stops").toInt(),1);
        QTest::qWait(100);QVERIFY(closingPage); // Keep compositor/view alive while the client flushes its profile.
        QVERIFY(closingSession->property("running").toBool());
        QVERIFY(QMetaObject::invokeMethod(closingSession.get(),"finishNormally"));QTRY_VERIFY(closingPage.isNull());
        QCOMPARE(closingSession->property("stops").toInt(),1);
        drawer->setProperty("musicService","spotify-web");state->setProperty("selectedTab","music");
        QQuickItem *media=nullptr;QTRY_VERIFY((media=find(window->contentItem(),"musicServiceLoader")));
        QQuickItem *mediaPage=nullptr;QTRY_VERIFY((mediaPage=qvariant_cast<QQuickItem *>(media->property("item"))));
        QPointer<QQuickItem> music(mediaPage);state->setProperty("selectedTab","home");
        QTest::qWait(120);QVERIFY(music); // Media is exempt from idle retirement.
        QVERIFY(!music->isVisible());
    }
    void webHostLoaderAndSessionSurviveCollapseAndNavigation() {
        Backend floatingBackend(config.filePath("web-items.json"),false);floatingBackend.setWebAvailable(true);
        WebFixtureInterceptor interceptor;QQmlEngine webEngine;webEngine.addUrlInterceptor(&interceptor);
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(&webEngine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/WebFloatingFixture.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow*>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&floatingBackend)},{"initialPage","spotify-web"}})));
        QVERIFY2(window,qPrintable(component.errorString()));window->setProperty("expanded",true);window->setProperty("pinned",true);window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        QQuickItem *page=nullptr;QTRY_VERIFY((page=find(window->contentItem(),"webLifecycleFixture")));
        QPointer<QQuickItem> retained(page);window->setProperty("expanded",false);QVERIFY(retained);QTRY_VERIFY(!retained->isVisible());
        window->setProperty("expanded",true);QTRY_VERIFY(retained->isVisible());QCOMPARE(find(window->contentItem(),"webLifecycleFixture"),retained.data());
        window->setProperty("requestedPage","music"); // unsupported external page requests are ignored
        QVERIFY(retained->isVisible());
        auto *drawer=find(window->contentItem(),"shortcutDrawer");QVERIFY(drawer);auto *webSession=qvariant_cast<QObject*>(drawer->property("session"));QVERIFY(webSession);
        drawer->setProperty("musicService",QString());QTest::qWait(30);QVERIFY(retained);QVERIFY(!retained->isVisible());
        window->setProperty("requestedPage","spotify-web");QTRY_VERIFY(retained->isVisible());
        auto *renderer=qvariant_cast<QObject *>(retained->property("session"));QVERIFY(renderer);QVERIFY(QMetaObject::invokeMethod(renderer,"stop"));QVERIFY(retained);QCOMPARE(webSession->property("selectedTab").toString(),QString("music"));
    }
    void codingSectionsSwitchBetweenWebAndTerminalWithoutAnotherPresentation(){
        Backend app(config.filePath("coding-modes.json"),false);app.setWebAvailable(true);auto *sections=app.assistantSections();
        sections->setExecutableSearchPaths({config.filePath("missing-cli")});QVERIFY(sections->add("codex","Code","web"));
        WebFixtureInterceptor interceptor;QQmlEngine testEngine;testEngine.addUrlInterceptor(&interceptor);
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(&testEngine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/CodingModesFixture.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&app)},{"initialPage","assistant-codex"}})));
        QVERIFY2(window,qPrintable(component.errorString()));window->setProperty("expanded",true);window->setProperty("pinned",true);window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        QQuickItem *loader=nullptr;QTRY_VERIFY((loader=find(window->contentItem(),"assistantPage-assistant-codex")));
        QQuickItem *page=nullptr;QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));QPointer<QQuickItem> old(page);
        QVERIFY(sections->setMode("assistant-codex","terminal"));QTRY_VERIFY(old.isNull());QTRY_VERIFY(find(window->contentItem(),"assistantTerminalView"));
        QVERIFY(!qobject_cast<TerminalSession *>(sections->terminalFor("assistant-codex"))->running());QVERIFY(sections->setMode("assistant-codex","auto"));
        QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));QTRY_COMPARE(page->objectName(),QString("webLifecycleFixture"));QVERIFY(page->isVisible());QVERIFY(window->isVisible());
    }
    void coucouComparisonKeepsTheSameWorkspaceAndCanReturnToClassic(){
        auto *prefs=qobject_cast<Preferences *>(backend->preferences());QVERIFY(prefs);auto draft=prefs->values();draft["theme"]="dark";draft["motionProfile"]="classic";draft["interfaceStyle"]="classic";QVERIFY(prefs->save(draft,prefs->values()));
        for(const auto *name:{"Notes","Browser","Tasks","Design"})QVERIFY(backend->saveItem({{"label",name},{"kind","command"},{"target","/bin/true"},{"arguments",QStringList{}}}));
        scene->resize(1100,760);session->setProperty("pinned",true);const auto dataBefore=backend->entries();const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");QTest::qWait(80);
        if(!captures.isEmpty()){QDir().mkpath(captures);QVERIFY(scene->grabWindow().save(captures+"/classic.png"));}
        draft=prefs->values();draft["interfaceStyle"]="coucou";draft["motionProfile"]="coucou";QVERIFY(prefs->save(draft,prefs->values()));QTest::qWait(850);
        auto *nav=item("pageNavigation");QVERIFY(nav);QVERIFY(nav->property("coucouMode").toBool());QCOMPARE(backend->entries(),dataBefore);
        if(!captures.isEmpty())QVERIFY(scene->grabWindow().save(captures+"/coucou.png"));
        click("nav-music");QTRY_COMPARE(session->property("selectedTab").toString(),QString("music"));QTest::qWait(850);QVERIFY(item("mediaPlayerPanel"));QVERIFY(item("mediaLyricsPanel"));
        click("nav-shortcuts");QTRY_COMPARE(session->property("selectedTab").toString(),QString("shortcuts"));
        draft=prefs->values();draft["interfaceStyle"]="classic";draft["motionProfile"]="classic";QVERIFY(prefs->save(draft,prefs->values()));QTRY_VERIFY(!nav->property("coucouMode").toBool());QCOMPARE(backend->entries(),dataBefore);
    }
    void coucouFloatingReversesWithoutResizingEveryFrameAndClosesFully(){
        Backend app(config.filePath("coucou-window.json"),true);auto *prefs=app.preferencesStore();auto draft=prefs->values();draft["interfaceStyle"]="coucou";draft["motionProfile"]="coucou";draft["hoverEnabled"]=false;draft["expandedWidth"]=760;QVERIFY(prefs->save(draft,prefs->values()));
        QQmlEngine e;QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(&e);component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/CoucouWindow.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&app)}})));QVERIFY2(window,qPrintable(component.errorString()));window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));window->setProperty("pinned",true);window->setProperty("expanded",true);
        QObject *motion=window->findChild<QObject *>("coucouOpenMotion");QVERIFY(motion);QTRY_VERIFY(motion->property("value").toDouble()>.05);const auto size=window->size();QSignalSpy widths(window.get(),&QWindow::widthChanged),heights(window.get(),&QWindow::heightChanged);
        QTest::qWait(70);QCOMPARE(window->size(),size);QCOMPARE(widths.size(),0);QCOMPARE(heights.size(),0);window->setProperty("expanded",false);QTest::qWait(70);window->setProperty("expanded",true);QTRY_VERIFY_WITH_TIMEOUT(!motion->property("running").toBool(),2000);QCOMPARE(window->size(),size);
        const auto frames=qEnvironmentVariable("ISLAND_CAPTURE_MOTION_DIR");
        if(!frames.isEmpty()){
            QDir().mkpath(frames);window->setProperty("expanded",false);QTest::qWait(450);window->setProperty("expanded",true);
            for(int i=0;i<54;i++){QTest::qWait(20);QVERIFY(window->grabWindow().save(frames+QString("/open-%1.png").arg(i,3,10,QChar('0'))));}
            window->setProperty("expanded",false);for(int i=0;i<20;i++){QTest::qWait(20);QVERIFY(window->grabWindow().save(frames+QString("/close-%1.png").arg(i,3,10,QChar('0'))));}
        }else window->setProperty("expanded",false);
        QTRY_VERIFY_WITH_TIMEOUT(!window->property("presentationActive").toBool(),1500);QCOMPARE(window->size(),QSize(236,46));
        draft=prefs->values();draft["animationsEnabled"]=false;QVERIFY(prefs->save(draft,prefs->values()));window->setProperty("expanded",true);QCOMPARE(motion->property("value").toDouble(),1.);window->setProperty("expanded",false);QCOMPARE(window->size(),QSize(236,46));
    }
    void nativeChatInputKeepsBackspaceAndDraftAcrossPageChanges(){
        auto *sections=qobject_cast<AssistantSections *>(backend->assistants());QVERIFY(sections);
        QVERIFY(sections->add("openrouter","Router","chat"));session->setProperty("pinned",true);click("nav-assistant-openrouter");
        QQuickItem *input=nullptr;QTRY_VERIFY((input=item("nativeChatInput"))&&input->isVisible());
        input->forceActiveFocus();scene->requestActivate();QTRY_VERIFY(input->hasActiveFocus());
        QTest::keyClick(scene,Qt::Key_A);QTest::keyClick(scene,Qt::Key_B);QTest::keyClick(scene,Qt::Key_C);QTest::keyClick(scene,Qt::Key_Backspace);
        QCOMPARE(input->property("text").toString(),QString("ab"));QPointer<QQuickItem> retained(input);
        click("nav-shortcuts");click("nav-assistant-openrouter");QCOMPARE(item("nativeChatInput"),retained.data());QCOMPARE(retained->property("text").toString(),QString("ab"));
        QSignalSpy resets(sections,&QAbstractItemModel::modelReset);QVERIFY(sections->add("chatgpt","Chat","chat"));QCOMPARE(item("nativeChatInput"),retained.data());QCOMPARE(resets.size(),0);
        auto *chat=qobject_cast<AssistantChat *>(sections->chatFor("assistant-openrouter"));QVERIFY(chat);QVERIFY(!chat->busy());
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");if(!captures.isEmpty()){QDir().mkpath(captures);QVERIFY(scene->grabWindow().save(captures+"/native-chat.png"));}
    }
    void chatApprovalCardsAreVisibleAndCannotDisappearOnModeChange(){
        const auto bin=config.filePath("chat-bin");QDir().mkpath(bin);QFile::remove(bin+"/codex");QVERIFY(QFile::copy(QStringLiteral(ISLAND_CHAT_FIXTURE),bin+"/codex"));
        Backend app(config.filePath("native-chat-ui.json"),false);auto *sections=app.assistantSections();sections->setExecutableSearchPaths({bin});QVERIFY(sections->add("codex","Native Code","chat"));QVERIFY(sections->setDirectory("assistant-codex",config.path()));
        QQmlEngine e;QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(&e);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/NativeChatFixture.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow *>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&app)},{"initialPage","assistant-codex"}})));
        QVERIFY2(window,qPrintable(component.errorString()));window->setProperty("expanded",true);window->setProperty("pinned",true);window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        QTRY_VERIFY(find(window->contentItem(),"nativeChatInput"));auto *chat=qobject_cast<AssistantChat *>(sections->chatFor("assistant-codex"));QVERIFY(chat);QTRY_VERIFY(chat->viewActive());
        chat->connectService();QTRY_VERIFY(chat->connected());QVERIFY(chat->send("approval"));QTRY_COMPARE(chat->requests().size(),1);
        QQuickItem *cards=nullptr;QTRY_VERIFY((cards=find(window->contentItem(),"agentRequestCards"))&&cards->isVisible());QVERIFY(!sections->setMode("assistant-codex","terminal"));
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");if(!captures.isEmpty()){QDir().mkpath(captures);QTest::qWait(50);QVERIFY(window->grabWindow().save(captures+"/native-approval.png"));}
        const auto token=chat->requests().first().toMap()["token"].toString();QTRY_VERIFY(!chat->requests().isEmpty()&&chat->requests().first().toMap()["presented"].toBool());QVERIFY(chat->decide(token,false));QTRY_COMPARE(chat->state(),QString("finished"));
        QVERIFY(sections->setMode("assistant-codex","terminal"));QTRY_VERIFY(find(window->contentItem(),"assistantTerminalView"));QVERIFY(window->isVisible());
    }
    void addedWebSectionsKeepTheirViewsWhenOtherSectionsAreAddedOrMoved(){
        Backend floatingBackend(config.filePath("assistant-web-items.json"),false);floatingBackend.setWebAvailable(true);
        auto *sections=floatingBackend.assistantSections();QVERIFY(sections->add("chatgpt"));
        WebFixtureInterceptor interceptor;QQmlEngine webEngine;webEngine.addUrlInterceptor(&interceptor);
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(&webEngine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/AssistantWebFixture.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow*>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&floatingBackend)},{"initialPage","assistant-chatgpt"}})));
        QVERIFY2(window,qPrintable(component.errorString()));window->setProperty("expanded",true);window->setProperty("pinned",true);window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        QQuickItem *loader=nullptr;QTRY_VERIFY((loader=find(window->contentItem(),"assistantPage-assistant-chatgpt")));
        QQuickItem *page=nullptr;QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));QPointer<QQuickItem> retained(page);
        QCOMPARE(qvariant_cast<QObject *>(page->property("session"))->property("service").toString(),QString("chatgpt"));
        QVERIFY(sections->add("openrouter"));QCOMPARE(qvariant_cast<QQuickItem *>(loader->property("item")),retained.data());
        QVERIFY(sections->move("assistant-openrouter",-1));QCOMPARE(qvariant_cast<QQuickItem *>(loader->property("item")),retained.data());
        window->setProperty("requestedPage","assistant-openrouter");QQuickItem *routerLoader=nullptr;QTRY_VERIFY((routerLoader=find(window->contentItem(),"assistantPage-assistant-openrouter")));
        QQuickItem *router=nullptr;QTRY_VERIFY((router=qvariant_cast<QQuickItem *>(routerLoader->property("item"))));QVERIFY(router->isVisible());QVERIFY(!retained->isVisible());
        window->setProperty("expanded",false);QTRY_VERIFY(!router->isVisible());window->setProperty("expanded",true);QTRY_VERIFY(router->isVisible());
        window->setProperty("requestedPage","assistant-chatgpt");QTRY_VERIFY(retained->isVisible());
        QVERIFY(sections->remove("assistant-openrouter"));QVERIFY(retained);QVERIFY(retained->isVisible());
    }
    void telegramAndNotionHaveSeparateRetainedPagesAndEndSessions() {
        Backend floatingBackend(config.filePath("service-items.json"),false);floatingBackend.setWebAvailable(true);
        WebFixtureInterceptor interceptor;QQmlEngine webEngine;webEngine.addUrlInterceptor(&interceptor);
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(&webEngine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/ServiceFloatingFixture.qml"));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow*>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&floatingBackend)},{"initialPage","telegram-web"}})));
        QVERIFY2(window,qPrintable(component.errorString()));window->setProperty("expanded",true);window->setProperty("pinned",true);window->show();QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        auto *telegram=find(window->contentItem(),"telegramPageLoader"),*notion=find(window->contentItem(),"notionPageLoader");QVERIFY(telegram);QVERIFY(notion);
        QQuickItem *telegramItem=nullptr,*notionItem=nullptr;
        QTRY_VERIFY((telegramItem=qvariant_cast<QQuickItem *>(telegram->property("item"))));
        QCOMPARE(qvariant_cast<QObject *>(telegramItem->property("session"))->property("service").toString(),QString("telegram-web"));
        QVERIFY(!qvariant_cast<QQuickItem *>(notion->property("item")));
        window->setProperty("requestedPage","notion");QTRY_VERIFY((notionItem=qvariant_cast<QQuickItem *>(notion->property("item"))));
        QVERIFY(notionItem!=telegramItem);QVERIFY(!telegramItem->isVisible());
        QCOMPARE(qvariant_cast<QObject *>(notionItem->property("session"))->property("service").toString(),QString("notion-web"));
        window->setProperty("expanded",false);QTRY_VERIFY(!notionItem->isVisible());
        window->setProperty("expanded",true);QTRY_VERIFY(notionItem->isVisible());
        const auto webSize=window->size();
        window->setProperty("requestedPage","telegram");QTRY_VERIFY(telegramItem->isVisible());QCOMPARE(qvariant_cast<QQuickItem *>(telegram->property("item")),telegramItem);
        auto *renderer=qvariant_cast<QObject *>(telegramItem->property("session"));QVERIFY(renderer);QVERIFY(QMetaObject::invokeMethod(renderer,"stop"));QCOMPARE(qvariant_cast<QQuickItem *>(telegram->property("item")),telegramItem);
        QCOMPARE(qvariant_cast<QQuickItem *>(notion->property("item")),notionItem);
        QCOMPARE(window->size(),webSize);
    }
    void musicArtworkThemeChangesWithoutSavingAppearanceAndPageIsRetained() {
        scene->resize(1100,700);
        auto *prefs=qobject_cast<Preferences *>(backend->preferences());QVERIFY(prefs);
        auto values=prefs->values();values["animationsEnabled"]=false;QVERIFY(prefs->save(values,prefs->values()));
        QFile settings(Preferences::pathFor(Backend::defaultConfigPath()));QVERIFY(settings.open(QIODevice::ReadOnly));const auto saved=settings.readAll();settings.close();
        click("nav-music");auto *loader=item("musicPageLoader");QVERIFY(loader);
        QQuickItem *page=nullptr;QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));
        auto *artwork=qobject_cast<CoverPalette *>(backend->artwork());QVERIFY(artwork);QTRY_VERIFY(artwork->active());
        QImage image(48,48,QImage::Format_ARGB32);const auto red=config.filePath("theme-red.png"),blue=config.filePath("theme-blue.png");
        image.fill(Qt::red);QVERIFY(image.save(red));image.fill(Qt::blue);QVERIFY(image.save(blue));QTest::qWait(80);
        artwork->setSource(QUrl::fromLocalFile(red));QTRY_VERIFY(artwork->ready());
        auto *drawer=item("shortcutDrawer");QVERIFY(drawer);
        QTRY_VERIFY(drawer->property("backgroundColor").value<QColor>().red()>drawer->property("backgroundColor").value<QColor>().blue());
        const auto redBackground=drawer->property("backgroundColor").value<QColor>();
        artwork->setSource(QUrl::fromLocalFile(blue));QTRY_VERIFY(artwork->accent().blue()>artwork->accent().red());
        QTRY_VERIFY(drawer->property("backgroundColor").value<QColor>()!=redBackground);
        QPointer<QQuickItem> retained(page);click("nav-shortcuts");QVERIFY(retained);QVERIFY(!retained->isVisible());QVERIFY(!artwork->active());
        click("nav-music");QTRY_VERIFY(retained->isVisible());QCOMPARE(qvariant_cast<QQuickItem *>(loader->property("item")),retained.data());
        QVERIFY(settings.open(QIODevice::ReadOnly));QCOMPARE(settings.readAll(),saved);
    }
    void splitMusicLyricsFollowSeekAndNarrowLayout() {
        LyricsController lyrics(true);QString lrc;
        for(int i=0;i<30;++i)lrc+=QString("[00:%1.00]Original fixture line %2\n").arg(i*2,2,10,QChar('0')).arg(i);
        lyrics.setTrack({{"title","Original test track"},{"artist","Fixture artist"},{"duration",60},{"position",40.2},{"lyrics",lrc}});
        CoverPalette artwork;
        QQmlComponent component(engine,QUrl::fromLocalFile(QStringLiteral(ISLAND_MUSIC_FIXTURE)));
        std::unique_ptr<QQuickWindow> window(qobject_cast<QQuickWindow*>(component.createWithInitialProperties({{"lyricsController",QVariant::fromValue(static_cast<QObject*>(&lyrics))},{"artworkController",QVariant::fromValue(static_cast<QObject*>(&artwork))}})));
        QVERIFY2(window,qPrintable(component.errorString()));QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        auto control=[&](const QString &name){return find(window->contentItem(),name);};
        auto press=[&](QQuickItem *item){QTest::mouseClick(window.get(),Qt::LeftButton,Qt::NoModifier,item->mapToScene(QPointF(item->width()/2,item->height()/2)).toPoint());};
        auto *left=control("mediaPlayerPanel"),*right=control("mediaLyricsPanel");QVERIFY(left);QVERIFY(right);
        QImage cover(320,320,QImage::Format_RGB32);QPainter painter(&cover);QLinearGradient gradient(0,0,320,320);gradient.setColorAt(0,QColor("#e14b34"));gradient.setColorAt(1,QColor("#521432"));painter.fillRect(cover.rect(),gradient);painter.setPen(Qt::NoPen);painter.setBrush(QColor("#f4af66"));painter.drawEllipse(QPoint(220,100),90,90);painter.setPen(Qt::white);painter.setFont(QFont("sans-serif",24,QFont::Bold));painter.drawText(QRect(24,200,280,85),Qt::AlignLeft|Qt::AlignTop,"AFTERGLOW\nFRAME 01");painter.end();
        const auto coverPath=config.filePath("original-cover.png");QVERIFY(cover.save(coverPath));
        auto *player=qvariant_cast<QObject *>(window->property("controllerObject"));QVERIFY(player);auto track=player->property("track").toMap();track["artUrl"]=QUrl::fromLocalFile(coverPath).toString();player->setProperty("track",track);QTRY_VERIFY(artwork.ready());
        QTRY_VERIFY(right->mapToScene(QPointF()).x()>left->mapToScene(QPointF(left->width(),0)).x());QVERIFY(right->height()>300);
        auto *timed=control("timedLyricsList");QVERIFY(timed);QTRY_COMPARE(timed->property("currentIndex").toInt(),20);QTRY_VERIFY(timed->property("contentY").toReal()>0);
        const auto captures=qEnvironmentVariable("ISLAND_CAPTURE_DIR");if(!captures.isEmpty()){QVERIFY(QDir().mkpath(captures));QVERIFY(window->grabWindow().save(captures+"/music-artwork-theme.png"));}
        const auto point=timed->mapToScene(QPointF(timed->width()/2,timed->height()/2));
        QWheelEvent wheel(point,window->mapToGlobal(point),QPoint(),QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::ScrollUpdate,false);QCoreApplication::sendEvent(window.get(),&wheel);
        QTRY_VERIFY(!right->property("follow").toBool());lyrics.setPosition(20.2);QTRY_COMPARE(timed->property("currentIndex").toInt(),10);
        auto *follow=control("lyricsFollowButton");QVERIFY(follow);QTRY_VERIFY(follow->isVisible());press(follow);QTRY_VERIFY(right->property("follow").toBool());
        auto *line=control("lyricLine-10");QTRY_VERIFY((line=control("lyricLine-10")) && line->isVisible());press(line);
        auto *mock=qvariant_cast<QObject*>(window->property("controllerObject"));QVERIFY(mock);QTRY_COMPARE(mock->property("lastSeek").toDouble(),20.0);
        press(control("mediaRewindButton"));QTRY_COMPARE(mock->property("lastSeek").toDouble(),10.0);press(control("mediaForwardButton"));QTRY_COMPARE(mock->property("lastSeek").toDouble(),20.0);
        press(control("mediaPlayPauseButton"));QTRY_VERIFY(mock->property("track").toMap()["playing"].toBool());
        auto data=mock->property("track").toMap();data["canSeek"]=false;QVERIFY(mock->setProperty("track",data));QTRY_VERIFY(!control("mediaRewindButton")->isEnabled());
        window->resize(500,700);QTRY_VERIFY(right->mapToScene(QPointF()).y()>=left->mapToScene(QPointF(0,left->height())).y());QVERIFY(right->width()>0);QVERIFY(right->height()>100);
    }
    void sessionPageActionsUseButtonsAndPreserveAppearanceDraft() {
        auto *control = qobject_cast<SessionControl *>(backend->sessionControl()); QVERIFY(control);
        control->configureRuntime(QStringLiteral(ISLAND_SESSION_RECORDER), {});
        const auto statePath=config.filePath("ui-session-fixture.json");
        qputenv("DEV_ISLAND_SESSION_FIXTURE",statePath.toUtf8());
        QFile state(statePath); QVERIFY(state.open(QIODevice::WriteOnly));
        state.write(QJsonDocument(QJsonObject{{"panels",QJsonArray{QJsonObject{{"id",49},{"type","org.kde.panel"},
            {"location","top"},{"screen",0},{"widgets",QJsonArray{}}}}}}).toJson()); state.close();
        click("islandSettingsButton"); QVERIFY(item("settingsWidthField")->setProperty("value",800));
        click("sessionSettingsButton"); QTRY_VERIFY(!control->busy());
        QCOMPARE(control->panels().size(),1); QVERIFY(!item("removePanelButton")->isEnabled());
        auto *disabledText = qvariant_cast<QQuickItem *>(item("removePanelButton")->property("contentItem")); QVERIFY(disabledText);
        auto *activeText = qvariant_cast<QQuickItem *>(item("openFloatingButton")->property("contentItem")); QVERIFY(activeText);
        QVERIFY(disabledText->property("color").value<QColor>() != activeText->property("color").value<QColor>());
        click("openFloatingButton"); QTRY_VERIFY(!control->busy());
        const auto hasShow = [&] { QFile calls(statePath + ".calls"); return calls.open(QIODevice::ReadOnly) && calls.readAll().contains("--show"); };
        QTRY_VERIFY(hasShow());
        control->setPanelContext(false);
        click("enableStartupButton"); QTRY_VERIFY(!control->busy()); QVERIFY2(control->autostartEnabled(),qPrintable(control->status()));
        click("disableStartupButton"); QTRY_VERIFY(!control->busy()); QVERIFY(!control->autostartEnabled());
        click("enablePanelButton"); QTRY_VERIFY(!control->busy()); QVERIFY2(!control->hasError(),qPrintable(control->status()));
        QVERIFY(control->panels().first().toMap()["hasIsland"].toBool());
        click("removePanelButton"); QVERIFY(control->panels().first().toMap()["hasIsland"].toBool());
        click("confirmRemovePanelButton"); QTRY_VERIFY(!control->busy()); QVERIFY(!control->hasError());
        QVERIFY(!control->panels().first().toMap()["hasIsland"].toBool());
        click("backToAppearanceButton"); QCOMPARE(item("settingsWidthField")->property("value").toInt(),800);
        auto *prefs=qobject_cast<Preferences *>(backend->preferences()); QVERIFY(prefs); QCOMPARE(prefs->values()["expandedWidth"].toInt(),560);
        click("cancelShortcutButton"); QCOMPARE(prefs->values()["expandedWidth"].toInt(),560);
    }
    void damagedSettingsRemainVisibleWithoutBlockingShortcuts() {
        auto *prefs = qobject_cast<Preferences *>(backend->preferences()); QVERIFY(prefs);
        auto valid = prefs->values(); valid["theme"] = "light"; QVERIFY(prefs->save(valid, prefs->values()));
        QFile file(prefs->path()); QVERIFY(file.open(QIODevice::ReadOnly)); const auto repair = file.readAll(); file.close();
        QVERIFY(file.open(QIODevice::WriteOnly)); file.write("invalid settings"); file.close();
        QTRY_VERIFY(!prefs->canEdit()); QCOMPARE(backend->entries().size(), 4); QVERIFY(backend->canEdit());
        click("islandSettingsButton"); QVERIFY(!item("applySettingsButton")->isEnabled());
        QVERIFY(!item("settingsStatusLabel")->property("text").toString().isEmpty());
        click("cancelShortcutButton");
        QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("invalid settings")); file.close();
        QVERIFY(file.open(QIODevice::WriteOnly)); file.write(repair); file.close(); QTRY_VERIFY(prefs->canEdit());
        click("islandSettingsButton"); QCOMPARE(item("settingsThemeField")->property("currentIndex").toInt(), 1);
        QVERIFY(item("applySettingsButton")->isEnabled());
    }
    void jarvisSettingsOptInAndWakeUseTheActualFloatingDrawer() {
        Backend app(config.filePath("jarvis-floating-settings.json"),true);
        auto *prefs=app.preferencesStore();auto draft=prefs->values();
        draft["animationsEnabled"]=false;draft["hoverEnabled"]=false;
        QVERIFY(prefs->save(draft,prefs->values()));
        auto *jarvis=app.jarvisObject();QVERIFY(jarvis);
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(engine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/JarvisSettingsFixture.qml"));
        std::unique_ptr<QQuickWindow> floating(qobject_cast<QQuickWindow *>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&app)},{"initialPage","home"}})));
        QVERIFY2(floating,qPrintable(component.errorString()));floating->setProperty("expanded",true);floating->setProperty("pinned",true);floating->show();QVERIFY(QTest::qWaitForWindowExposed(floating.get()));
        auto *drawer=find(floating->contentItem(),"shortcutDrawer");QVERIFY(drawer);
        auto *state=qvariant_cast<QObject *>(drawer->property("session"));QVERIFY(state);
        const auto pages=[&]{const auto value=drawer->property("pageValues");return value.metaType()==QMetaType::fromType<QJSValue>()?value.value<QJSValue>().toVariant().toStringList():value.toStringList();};
        QVERIFY(!pages().contains("jarvis"));QVERIFY(!jarvis->property("enabled").toBool());QVERIFY(!jarvis->property("running").toBool());
        auto *previousScene=scene;scene=floating.get();const auto restoreScene=qScopeGuard([&]{scene=previousScene;});
        QVERIFY(QMetaObject::invokeMethod(drawer,"openSettings"));QTRY_VERIFY(state->property("editing").toBool());
        click("settingsJarvisEnabled");QVERIFY(item("settingsJarvisEnabled")->property("checked").toBool());click("applySettingsButton");
        QTRY_VERIFY(prefs->values()["jarvisEnabled"].toBool());QTRY_VERIFY(pages().contains("jarvis"));QTRY_VERIFY(jarvis->property("enabled").toBool());QVERIFY(!jarvis->property("running").toBool());
        state->setProperty("opened",true);
        click("nav-home");
        QTRY_VERIFY(item("mainSearchButton"));
        click("mainSearchButton");
        auto *typing = item("mainSearchField");
        QTRY_VERIFY(typing && typing->hasActiveFocus());
        typing->setProperty("text", "unfinished draft");
        QVERIFY(QMetaObject::invokeMethod(jarvis,"wakeRequested"));
        QCOMPARE(state->property("selectedTab").toString(), QString("home"));
        QVERIFY(typing->hasActiveFocus());
        QCOMPARE(typing->property("text").toString(), QString("unfinished draft"));
        state->setProperty("opened",false);QTRY_VERIFY(!state->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(jarvis,"wakeRequested"));QTRY_VERIFY(state->property("opened").toBool());QTRY_COMPARE(state->property("selectedTab").toString(),QString("jarvis"));
        auto *loader=find(floating->contentItem(),"jarvisPageLoader");QVERIFY(loader);QTRY_VERIFY(loader->property("active").toBool());
        QQuickItem *page=nullptr;QTRY_VERIFY((page=qvariant_cast<QQuickItem *>(loader->property("item"))));QVERIFY(find(page,"jarvisComposer"));
        QVERIFY(QMetaObject::invokeMethod(drawer,"openSettings"));QTRY_VERIFY(state->property("editing").toBool());
        click("settingsJarvisEnabled");QVERIFY(!item("settingsJarvisEnabled")->property("checked").toBool());click("applySettingsButton");
        QTRY_VERIFY(!prefs->values()["jarvisEnabled"].toBool());QTRY_VERIFY(!pages().contains("jarvis"));QTRY_VERIFY(!jarvis->property("enabled").toBool());QVERIFY(!jarvis->property("running").toBool());
        QTRY_VERIFY(!loader->property("active").toBool());QTRY_VERIFY(loader->property("item").isNull());QVERIFY(state->property("selectedTab").toString()!="jarvis");
        // A settings change from elsewhere must also retire the active page.
        draft=prefs->values();draft["jarvisEnabled"]=true;QVERIFY(prefs->save(draft,prefs->values()));QTRY_VERIFY(pages().contains("jarvis"));
        state->setProperty("selectedTab","jarvis");QTRY_VERIFY(loader->property("active").toBool());
        draft=prefs->values();draft["jarvisEnabled"]=false;QVERIFY(prefs->save(draft,prefs->values()));
        QTRY_COMPARE(state->property("selectedTab").toString(),QString("home"));QTRY_VERIFY(!loader->property("active").toBool());
        QVERIFY(!jarvis->property("running").toBool());
    }
    void expandedSurfaceStaysFixedAcrossPages_data() {
        QTest::addColumn<QString>("theme");
        QTest::newRow("light") << QString("light");
        QTest::newRow("dark") << QString("dark");
    }
    void expandedSurfaceStaysFixedAcrossPages() {
        QFETCH(QString, theme);
        Backend app(config.filePath("fixed-bounds.json"), true);
        auto *prefs = app.preferencesStore();
        auto values = prefs->values();
        values["theme"] = theme;
        values["animationsEnabled"] = false;
        values["jarvisEnabled"] = true;
        values["floatingCustomSize"] = true;
        values["floatingExpandedWidth"] = 679;
        values["floatingExpandedHeight"] = 457;
        QVERIFY(prefs->save(values, prefs->values()));
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));
        QVERIFY(source.open(QIODevice::ReadOnly));
        QQmlComponent floatingComponent(engine);
        floatingComponent.setData("import DevIslandEditorTests 1.0\n" + source.readAll(),
            QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR) + "/GeometryFixture.qml"));
        std::unique_ptr<QQuickWindow> floating(qobject_cast<QQuickWindow *>(
            floatingComponent.createWithInitialProperties({{"backend", QVariant::fromValue(&app)}})));
        QVERIFY2(floating, qPrintable(floatingComponent.errorString()));
        floating->setProperty("expanded", true);
        floating->setProperty("pinned", true);
        floating->show();
        QVERIFY(QTest::qWaitForWindowExposed(floating.get()));
        auto *drawer = find(floating->contentItem(), "shortcutDrawer");
        QVERIFY(drawer);
        auto *floatingState = drawer->property("session").value<QObject *>();
        QQmlComponent panelComponent(engine, QUrl::fromLocalFile(
            QFileInfo(QStringLiteral(ISLAND_EDITOR_FIXTURE)).dir().filePath("host_fixture.qml")));
        std::unique_ptr<QQuickWindow> panel(qobject_cast<QQuickWindow *>(panelComponent.create()));
        QVERIFY2(panel, qPrintable(panelComponent.errorString()));
        QVariant created;
        QVERIFY(QMetaObject::invokeMethod(panel.get(), "createHost", Q_RETURN_ARG(QVariant, created)));
        auto *host = qobject_cast<QQuickItem *>(created.value<QObject *>());
        QVERIFY(host);
        auto *panelState = panel->property("sessionObject").value<QObject *>();
        QVERIFY(panelState && floatingState);
        panelState->setProperty("pinned", true);
        QVERIFY(QMetaObject::invokeMethod(panelState, "open"));
        QTRY_VERIFY(host->property("surfaceShown").toBool());
        auto *panelDrawer = find(panel->contentItem(), "shortcutDrawer");
        QVERIFY(panelDrawer);
        panelDrawer->setProperty("backend", QVariant::fromValue(&app));
        // Apply the production size policy to the actual host, as main.qml does.
        QQmlComponent sizeComponent(engine, QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR) + "/IslandSize.qml"));
        std::unique_ptr<QObject> size(sizeComponent.createWithInitialProperties({
            {"settings", values}, {"availableWidth", 900}, {"availableHeight", 700}}));
        QVERIFY2(size, qPrintable(sizeComponent.errorString()));
        host->setProperty("targetWidth", size->property("width"));
        host->setProperty("targetDrawerHeight", size->property("height").toInt() - host->property("barHeight").toInt());
        const auto floatingOrigin = floating->position();
        const auto panelOrigin = host->mapToScene(QPointF());
        for (const auto &tab : {"home", "music", "telegram", "notion", "youtube", "terminal", "jarvis"}) {
            floatingState->setProperty("selectedTab", tab);
            panelState->setProperty("selectedTab", tab);
            QTest::qWait(75);
            QCOMPARE(drawer->property("activeTab").toString(), QString(tab));
            QCOMPARE(panelDrawer->property("activeTab").toString(), QString(tab));
            QCOMPARE(floating->geometry(), QRect(floatingOrigin, QSize(679, 457)));
            QCOMPARE(host->mapRectToScene(host->boundingRect()), QRectF(panelOrigin, QSizeF(floating->size())));
            QVERIFY(!floating->grabWindow().isNull());
            QVERIFY(!panel->grabWindow().isNull());
        }
    }
    void floatingMouseGripsPersistGeometryAndKeepTheCompactPillBounded_data() {
        QTest::addColumn<bool>("layerSurface");
        QTest::newRow("window") << false;
        QTest::newRow("layer-surface") << true;
    }
    void floatingMouseGripsPersistGeometryAndKeepTheCompactPillBounded() {
        QFETCH(bool, layerSurface);
        const auto path = config.filePath(QString("floating-mouse-%1.json").arg(QTest::currentDataTag()));
        Backend floatingBackend(path,true);auto *prefs=floatingBackend.preferencesStore();auto values=prefs->values();
        values["animationsEnabled"]=false;values["hoverEnabled"]=false;
        values["floatingCustomSize"]=true;values["floatingExpandedWidth"]=520;values["floatingExpandedHeight"]=400;
        QVERIFY(prefs->save(values,prefs->values()));
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(engine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/FloatingMouseFixture.qml"));
        const QRectF available(0,0,800,700);
        const auto create=[&](Backend *app){return std::unique_ptr<QQuickWindow>(qobject_cast<QQuickWindow *>(component.createWithInitialProperties({{"backend",QVariant::fromValue(app)},{"availableScreenRect",available},{"layerSurface",layerSurface}})));};
        auto floating=create(&floatingBackend);QVERIFY2(floating,qPrintable(component.errorString()));
        floating->setProperty("expanded",true);floating->setProperty("pinned",true);floating->show();QVERIFY(QTest::qWaitForWindowExposed(floating.get()));
        QTRY_COMPARE(floating->width(),520);QTRY_COMPARE(floating->height(),400);
        const auto oldX=floating->property("placementX").toInt(),oldY=floating->property("placementY").toInt();
        auto *move=find(floating->contentItem(),"floatingMoveHandle");QVERIFY(move);QVERIFY(move->isVisible());
        auto point=move->mapToScene(move->boundingRect().center()).toPoint();
        QTest::mousePress(floating.get(),Qt::LeftButton,Qt::NoModifier,point);
        QTest::mouseMove(floating.get(),point+QPoint(-80,45));
        QTRY_VERIFY(floating->property("geometryMoved").toBool());
        if (layerSurface) {
            QCOMPARE(floating->property("placementX").toInt(), oldX);
            QCOMPARE(floating->property("placementY").toInt(), oldY);
        }
        const QPoint releasePoint = layerSurface ? point + QPoint(-80,45)
            : move->mapToScene(move->boundingRect().center()).toPoint();
        QTest::mouseRelease(floating.get(), Qt::LeftButton, Qt::NoModifier, releasePoint);
        QTRY_VERIFY(prefs->values()["floatingCustomPosition"].toBool());
        QVERIFY(std::abs(floating->property("placementX").toInt()-qMax(12,oldX-80))<=1);
        QVERIFY(std::abs(floating->property("placementY").toInt()-(oldY+45))<=1);
        auto *resize=find(floating->contentItem(),"floatingResizeHandle");QVERIFY(resize);QVERIFY(resize->isVisible());
        point=resize->mapToScene(resize->boundingRect().center()).toPoint();
        QTest::mousePress(floating.get(),Qt::LeftButton,Qt::NoModifier,point);
        QTest::mouseMove(floating.get(),point+QPoint(70,50));
        QTRY_VERIFY(floating->property("geometryMoved").toBool());
        QTest::mouseRelease(floating.get(),Qt::LeftButton,Qt::NoModifier,resize->mapToScene(resize->boundingRect().center()).toPoint());
        QTRY_COMPARE(prefs->values()["floatingExpandedWidth"].toInt(),590);
        QTRY_COMPARE(prefs->values()["floatingExpandedHeight"].toInt(),450);
        QTRY_COMPARE(floating->width(),590);QTRY_COMPARE(floating->height(),450);
        QVERIFY(QMetaObject::invokeMethod(floating.get(),"collapse"));QTRY_COMPARE(floating->width(),236);QTRY_COMPARE(floating->height(),46);
        floating.reset();
        Backend reopened(path,true);floating=create(&reopened);QVERIFY2(floating,qPrintable(component.errorString()));
        floating->setProperty("expanded",true);floating->setProperty("pinned",true);floating->show();QVERIFY(QTest::qWaitForWindowExposed(floating.get()));
        QTRY_COMPARE(floating->width(),590);QTRY_COMPARE(floating->height(),450);
        QCOMPARE(reopened.preferencesStore()->values()["floatingPositionX"],prefs->values()["floatingPositionX"]);
        QCOMPARE(reopened.preferencesStore()->values()["floatingPositionY"],prefs->values()["floatingPositionY"]);
        const QRectF smaller(100,50,360,280);QVERIFY(floating->setProperty("availableScreenRect",smaller));
        QTRY_VERIFY(floating->width()<=smaller.width()-24);QTRY_VERIFY(floating->height()<=smaller.height()-24);
        const auto bounds=QRectF(floating->property("placementX").toReal(),floating->property("placementY").toReal(),floating->width(),floating->height());
        QVERIFY2(smaller.contains(bounds),qPrintable(QString("Floating geometry escaped the available screen: %1,%2 %3x%4").arg(bounds.x()).arg(bounds.y()).arg(bounds.width()).arg(bounds.height())));
        floating.reset(); // Destroy QML bindings while the reopened Backend still exists.
    }
    void actualFloatingWindowUsesSavedPlacementAndHoverSettings() {
        Backend floatingBackend(Backend::defaultConfigPath(), true);
        auto *prefs = floatingBackend.preferencesStore(); auto draft = prefs->values();
        draft["animationsEnabled"] = false; draft["hoverEnabled"] = false; draft["openDelayMs"] = 30;
        draft["floatingTopGap"] = 80; draft["floatingAlignment"] = "right"; draft["expandedWidth"] = 680;
        QVERIFY(prefs->save(draft, prefs->values()));
        QFile source(QStringLiteral(ISLAND_FLOATING_QML)); QVERIFY(source.open(QIODevice::ReadOnly));
        QQmlComponent component(engine);
        component.setData("import DevIslandEditorTests 1.0\n" + source.readAll(),
            QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR) + "/FloatingFixture.qml"));
        std::unique_ptr<QQuickWindow> floating(qobject_cast<QQuickWindow *>(component.createWithInitialProperties(
            {{"backend", QVariant::fromValue(&floatingBackend)}})));
        QVERIFY2(floating, qPrintable(component.errorString())); floating->show(); QVERIFY(QTest::qWaitForWindowExposed(floating.get()));
        QTest::mouseMove(floating.get(), QPoint(40,20)); QTest::qWait(90); QVERIFY(!floating->property("expanded").toBool());
        QTest::mouseClick(floating.get(), Qt::LeftButton, Qt::NoModifier, QPoint(40,20));
        QTRY_VERIFY(floating->property("expanded").toBool());
        QTRY_COMPARE(floating->width(), qMin(680, floating->screen()->availableSize().width() - 24));
        QCOMPARE(floating->y(), 80); QCOMPARE(floating->x(), floating->screen()->size().width() - floating->width() - 12);
        draft = prefs->values(); draft["floatingAlignment"] = "left"; draft["floatingTopGap"] = 120; draft["expandedWidth"] = 480;
        QVERIFY(prefs->save(draft, prefs->values())); QTRY_COMPARE(floating->x(), 12); QTRY_COMPARE(floating->y(), 120);
        QTRY_COMPARE(floating->width(), qMin(480, floating->screen()->availableSize().width() - 24));
        QVERIFY(floating->setProperty("topGapOverride",30)); QTRY_COMPARE(floating->y(), 30);
        QCOMPARE(prefs->values()["floatingTopGap"].toInt(),120);
        QVERIFY(QMetaObject::invokeMethod(floating.get(), "collapse"));
        QTest::mouseMove(floating.get(), QPoint(-10,-10));
        draft = prefs->values(); draft["hoverEnabled"] = true; QVERIFY(prefs->save(draft, prefs->values()));
        QTest::mouseMove(floating.get(), QPoint(40,20)); QTRY_VERIFY(floating->property("expanded").toBool());
        QVERIFY(!floating->property("pinned").toBool());
        QVERIFY(floating->setProperty("topGapOverride", -1));
        draft = prefs->values(); draft["floatingTopGap"] = 2000; draft["expandedWidth"] = 1000;
        QVERIFY(prefs->save(draft, prefs->values()));
        QTRY_COMPARE(floating->y(), qMax(0, floating->screen()->availableSize().height() - 320));
        QVERIFY(floating->width() <= floating->screen()->availableSize().width() - 24);
        QVERIFY(floating->height() > 0); QCOMPARE(prefs->values()["floatingTopGap"].toInt(), 2000);
        auto *hide=find(floating->contentItem(),"islandCloseButton");QVERIFY(hide);
        QTest::mouseClick(floating.get(),Qt::LeftButton,Qt::NoModifier,hide->mapToScene(QPointF(hide->width()/2,hide->height()/2)).toPoint());
        QTRY_VERIFY(!floating->isVisible());QVERIFY(floating->property("presentationDismissed").toBool());
        QVERIFY(QMetaObject::invokeMethod(floating.get(),"reveal"));QTRY_VERIFY(floating->isVisible());
        auto *pillHide=find(floating->contentItem(),"floatingDismissButton");QVERIFY(pillHide);QTRY_VERIFY(pillHide->isVisible());
        QTest::mouseClick(floating.get(),Qt::LeftButton,Qt::NoModifier,pillHide->mapToScene(QPointF(pillHide->width()/2,pillHide->height()/2)).toPoint());QTRY_VERIFY(!floating->isVisible());
    }
    void floatingCloseReturnsToPanelAndFailureKeepsWindowReachable() {
        const auto statePath=config.filePath("close-mode-fixture.json");const auto oldEnv=qgetenv("DEV_ISLAND_SESSION_FIXTURE");const auto restore=qScopeGuard([oldEnv]{qputenv("DEV_ISLAND_SESSION_FIXTURE",oldEnv);});qputenv("DEV_ISLAND_SESSION_FIXTURE",statePath.toUtf8());
        const QJsonObject panel{{"id",49},{"type","org.kde.panel"},{"location","top"},{"screen",0},{"widgets",QJsonArray{QJsonObject{{"type","com.tigran.devisland.fullpanel.v0350"}}}}};
        auto writeFixture=[&](bool fail){QFile file(statePath);if(!file.open(QIODevice::WriteOnly))return false;return file.write(QJsonDocument(QJsonObject{{"panels",QJsonArray{panel}},{"failInspect",fail}}).toJson())>0;};QVERIFY(writeFixture(false));
        ModeState mode;QVERIFY(mode.select("panel",49));QVERIFY(mode.select("floating"));
        auto nativeOptions=SessionControl::defaults(Backend::defaultConfigPath(),false);nativeOptions.panelContext=true;SessionControl native(nativeOptions);native.setPanelReady(49,true);
        Backend floatingBackend(Backend::defaultConfigPath(),false);floatingBackend.sessionManager()->configureRuntime(QStringLiteral(ISLAND_SESSION_RECORDER),{});
        auto values=floatingBackend.preferencesStore()->values();values["animationsEnabled"]=false;QVERIFY(floatingBackend.preferencesStore()->save(values,floatingBackend.preferencesStore()->values()));
        QFile source(QStringLiteral(ISLAND_FLOATING_QML));QVERIFY(source.open(QIODevice::ReadOnly));QQmlComponent component(engine);
        component.setData("import DevIslandEditorTests 1.0\n"+source.readAll(),QUrl::fromLocalFile(QStringLiteral(ISLAND_SHARED_UI_DIR)+"/CloseFloatingFixture.qml"));
        std::unique_ptr<QQuickWindow> floating(qobject_cast<QQuickWindow*>(component.createWithInitialProperties({{"backend",QVariant::fromValue(&floatingBackend)}})));
        QVERIFY2(floating,qPrintable(component.errorString()));floating->setProperty("expanded",true);floating->setProperty("pinned",true);floating->show();QVERIFY(QTest::qWaitForWindowExposed(floating.get()));
        auto *fold=find(floating->contentItem(),"islandCollapseButton");QVERIFY(fold);QTest::mouseClick(floating.get(),Qt::LeftButton,Qt::NoModifier,fold->mapToScene(QPointF(fold->width()/2,fold->height()/2)).toPoint());QVERIFY(floating->isVisible());QVERIFY(!floating->property("expanded").toBool());QVERIFY(mode.reload());QCOMPARE(mode.mode(),QString("floating"));
        floating->close();QTRY_VERIFY(!floatingBackend.sessionManager()->busy());QVERIFY2(!floatingBackend.sessionManager()->hasError(),qPrintable(floatingBackend.sessionManager()->status()));QTRY_VERIFY(!floating->isVisible());QVERIFY(mode.reload());QCOMPARE(mode.mode(),QString("panel"));QCOMPARE(mode.panelId(),49);
        QVERIFY(mode.select("floating"));QVERIFY(QMetaObject::invokeMethod(floating.get(),"reveal"));floating->setProperty("expanded",false);QVERIFY(writeFixture(true));
        auto *pillClose=find(floating->contentItem(),"floatingDismissButton");QVERIFY(pillClose);QTest::mouseClick(floating.get(),Qt::LeftButton,Qt::NoModifier,pillClose->mapToScene(QPointF(pillClose->width()/2,pillClose->height()/2)).toPoint());
        QTRY_VERIFY(!floatingBackend.sessionManager()->busy());QVERIFY(floatingBackend.sessionManager()->hasError());QVERIFY(floating->isVisible());QVERIFY(floating->property("expanded").toBool());QVERIFY(!floating->property("presentationDismissed").toBool());QVERIFY(mode.reload());QCOMPARE(mode.mode(),QString("floating"));
        QVERIFY(writeFixture(false));QSignalSpy quit(floatingBackend.sessionManager(),&SessionControl::quitRequested);
        floating->requestActivate();QTRY_VERIFY(floating->isActive());QTest::keyClick(floating.get(),Qt::Key_Q,Qt::ControlModifier);
        QTRY_COMPARE(quit.size(),1);QVERIFY(floating->property("quitting").toBool());QVERIFY(mode.reload());QCOMPARE(mode.mode(),QString("panel"));
        QVERIFY(floating->close());QTRY_VERIFY(!floating->isVisible());QCOMPARE(quit.size(),1);
    }
    void projectCardCanBeSavedEditedSearchedAndUsed() {
        const auto projectFolder = config.filePath("project folder"); QVERIFY(QDir().mkpath(projectFolder));
        click("addProjectButton");
        QCOMPARE(item("shortcutKindField")->property("currentIndex").toInt(), 3);
        setText("shortcutNameField", "My workspace");
        setText("shortcutTargetField", projectFolder);
        setText("projectIdeField", "clion"); QVERIFY(item("projectTerminalEnabled")->setProperty("checked",true));
        setText("projectRepositoryField", "https://example.org/my-repository");
        setText("projectNotesField", "https://example.org/my-notes");
        QVERIFY(item("saveShortcutButton")->isVisible());
        click("saveShortcutButton");
        QCOMPARE(backend->entries().size(), 5);
        const auto added = backend->entries().last().toMap(); const auto id = added["id"].toString();
        QCOMPARE(added["kind"].toString(), "project"); QCOMPARE(added["target"].toString(), projectFolder);
        auto *drawer = qvariant_cast<QObject *>(scene->property("drawerObject")); QVERIFY(drawer);
        QSignalSpy requested(drawer, SIGNAL(projectActionRequested(QString,QString)));
        int expectedSignals = 0;
        for (const auto *action : {"folder", "ide", "terminal", "repository", "notes"}) {
            click(qPrintable("project-tools-"+id));
            const auto name = ("project-" + id + '-' + QLatin1String(action)).toUtf8(); click(name.constData());
            ++expectedSignals; QTRY_COMPARE(requested.size(), expectedSignals);
            QCOMPARE(requested.last().at(0).toString(), id); QCOMPARE(requested.last().at(1).toString(), QLatin1String(action));
        }
        QCOMPARE(requested.size(), 5);
        setText("shortcutSearchField", "my-repository");
        QTRY_VERIFY(item(("shortcut-" + id).toUtf8().constData())); QTRY_VERIFY(!item("shortcut-github"));
        setText("shortcutSearchField", ""); click("islandManageButton");
        click(("edit-" + id).toUtf8().constData());
        QCOMPARE(item("projectNotesField")->property("text").toString(), "https://example.org/my-notes");
        setText("projectNotesField", "https://example.org/new-notes");
        click("saveShortcutButton");
        QCOMPARE(backend->entries().last().toMap()["project"].toMap()["notesUrl"].toString(), "https://example.org/new-notes");
        QCOMPARE(backend->entries().last().toMap()["id"].toString(), id);
    }
    void groupsCanBeAssignedFilteredRenamedAndRemovedThroughUi() {
        click("islandManageButton"); click("edit-github");
        auto *group = item("shortcutGroupField"); QVERIFY(group);
        QVERIFY(group->setProperty("editText", "Development"));
        click("saveShortcutButton");
        QCOMPARE(backend->entries().first().toMap()["group"].toString(), "Development");
        QTRY_VERIFY(item("shortcut-github"));
        QTRY_VERIFY(!item("shortcut-notion"));
        auto *drawer = qvariant_cast<QObject *>(scene->property("drawerObject")); QVERIFY(drawer);
        QCOMPARE(drawer->property("activeGroup").toString(), "Development");
        setText("shortcutSearchField", "notion"); QTRY_VERIFY(!item("shortcut-github"));
        setText("shortcutSearchField", "");
        click("islandGroupsButton");
        setText("renameGroupField", "Code"); click("renameGroupButton");
        QVERIFY(backend->groups().contains("Code"));
        QVERIFY(!backend->groups().contains("Development"));
        click("closeGroupsButton");
        QCOMPARE(drawer->property("activeGroup").toString(), "Code");
        click("islandGroupsButton"); click("removeGroupButton");
        QCOMPARE(backend->entries().first().toMap()["group"].toString(), "Code");
        click("confirmRemoveGroupButton"); click("closeGroupsButton");
        QCOMPARE(backend->entries().size(), 4);
        QCOMPARE(backend->groups(), QStringList{"General"});
        QCOMPARE(drawer->property("activeGroup").toString(), "General");
    }
    void groupDropdownAndReorderingUseTheVisibleGroup() {
        assignGroup("github", "Development"); assignGroup("clion", "Development"); assignGroup("notion", "Study");
        chooseIndex("shortcutGroupFilter", 2); // All, General, Development, Study
        auto *drawer = qvariant_cast<QObject *>(scene->property("drawerObject")); QVERIFY(drawer);
        QTRY_COMPARE(drawer->property("activeGroup").toString(), "Development");
        QVERIFY(item("shortcut-github")); QVERIFY(!item("shortcut-notion"));
        click("islandManageButton"); click("down-github");
        QCOMPARE(backend->entries()[0].toMap()["id"].toString(), "clion");
        QCOMPARE(backend->entries()[1].toMap()["id"].toString(), "notion");
        QCOMPARE(backend->entries()[2].toMap()["id"].toString(), "github");
        chooseIndex("shortcutGroupFilter", 0);
        QTRY_VERIFY(drawer->property("activeGroup").toString().isEmpty());
        QTRY_VERIFY(item("shortcut-notion"));
    }
    void groupDropdownKeepsIslandOpenWhilePointerIsOutside() {
        click("shortcutGroupFilter");
        auto *combo = item("shortcutGroupFilter"); QVERIFY(combo);
        auto *popup = qvariant_cast<QObject *>(combo->property("popup")); QVERIFY(popup);
        QTRY_VERIFY(popup->property("visible").toBool());
        QTRY_VERIFY(session->property("controlPopupOpen").toBool());
        session->setProperty("hovered", false);
        QTest::mouseMove(scene,QPoint(-20,-20));QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(scene,&leave);
        QTest::qWait(90); QVERIFY(session->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        QTRY_VERIFY(!session->property("opened").toBool());
    }
    void externalGroupRenamePreservesDraftAndRejectsStaleSave() {
        assignGroup("github", "Development");
        click("islandManageButton"); click("edit-github");
        setText("shortcutNameField", "My open draft");
        Backend other(Backend::defaultConfigPath(), true);
        QVERIFY(other.renameGroup("Development", "Code", {"github"}));
        QTRY_VERIFY(backend->groups().contains("Code"));
        QCOMPARE(item("shortcutNameField")->property("text").toString(), "My open draft");
        QCOMPARE(item("shortcutGroupField")->property("editText").toString(), "Development");
        click("saveShortcutButton");
        QVERIFY(session->property("editing").toBool()); QVERIFY(backend->hasError());
        QCOMPARE(backend->entries().first().toMap()["group"].toString(), "Code");
    }
    void serviceTabReturnsToTheChosenMode() {
        session->setProperty("pinned", true);
        click("nav-telegram");
        auto *native = item("nativeTelegramPageLoader");
        QVERIFY(native);
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = qvariant_cast<QQuickItem *>(native->property("item"))));
        QVERIFY(QMetaObject::invokeMethod(page, "serviceModeRequested", Q_ARG(QString, "telegram-web")));
        QTRY_COMPARE(session->property("selectedTab").toString(), QString("telegram-web"));
        click("nav-notion");
        QTRY_COMPARE(session->property("selectedTab").toString(), QString("notion"));
        click("nav-telegram");
        QTRY_COMPARE(session->property("selectedTab").toString(), QString("telegram-web"));
        auto *web = item("telegramPageLoader");
        QVERIFY(web);
        QTRY_VERIFY((page = qvariant_cast<QQuickItem *>(web->property("item"))));
        QVERIFY(QMetaObject::invokeMethod(page, "serviceModeRequested", Q_ARG(QString, "telegram")));
        QTRY_COMPARE(session->property("selectedTab").toString(), QString("telegram"));
    }
    void defaultNotionShortcutOpensInsideAndCustomDocumentKeepsItsTarget() {
        session->setProperty("pinned", true);
        click("nav-shortcuts");
        auto *drawer = qvariant_cast<QObject *>(scene->property("drawerObject"));
        QSignalSpy external(drawer, SIGNAL(launchRequested(QString)));
        click("shortcut-notion");
        QTRY_COMPARE(session->property("selectedTab").toString(), QString("notion"));
        QCOMPARE(external.size(), 0);
        click("nav-shortcuts");
        auto before = backend->entries().at(1).toMap();
        QCOMPARE(before.value("id").toString(), QString("notion"));
        auto document = before;
        document["target"] = "https://www.notion.so/example-document";
        QVERIFY(backend->saveItem(document, before));
        click("shortcut-notion");
        QCOMPARE(external.size(), 1);
    }
    void addedApplicationGetsAnIslandPageAndSurvivesNavigation() {
        session->setProperty("pinned", true);
        click("sectionManagerButton");
        click("addEmbeddedApplication");
        QTRY_VERIFY(!backend->applicationsLoading());
        QVERIFY(!item("shortcutKindField")->isVisible());
        QVERIFY(!item("shortcutGroupField")->isVisible());
        auto *choice = item("installed-app-local-editor.desktop");
        QVERIFY(choice);
        auto *accessible = QAccessible::queryAccessibleInterface(choice);
        QVERIFY(accessible && accessible->actionInterface());
        auto *actions = accessible->actionInterface();
        QVERIFY(actions->actionNames().contains(QAccessibleActionInterface::pressAction()));
        actions->doAction(QAccessibleActionInterface::pressAction());
        click("saveShortcutButton");
        const auto entry = backend->entries().last().toMap();
        QCOMPARE(entry.value("kind").toString(), QString("embedded"));
        const QString id = entry.value("id").toString();
        const QString page = "app-" + id;
        QTRY_COMPARE(session->property("selectedTab").toString(), page);
        const auto loaderName = ("embeddedPage-" + id).toUtf8();
        QQuickItem *loader = nullptr;
        QTRY_VERIFY((loader = item(loaderName.constData())));
        QPointer<QQuickItem> view;
        QTRY_VERIFY((view = qvariant_cast<QQuickItem *>(loader->property("item"))));
        session->setProperty("selectedTab", "terminal");
        QVERIFY(backend->saveItem({{"label", "Example"}, {"kind", "url"}, {"target", "https://example.org"}}));
        session->setProperty("selectedTab", page);
        QTRY_VERIFY(loader->isVisible());
        QCOMPARE(qvariant_cast<QQuickItem *>(loader->property("item")), view.data());
        click("sectionManagerButton");
        click("addEmbeddedApplication");
        QTRY_VERIFY(!backend->applicationsLoading());
        click("installed-app-local-editor.desktop");
        QCOMPARE(item("saveShortcutButton")->property("text").toString(), QString("Open section"));
        const auto count = backend->entries().size();
        click("saveShortcutButton");
        QCOMPARE(backend->entries().size(), count);
        QTRY_COMPARE(session->property("selectedTab").toString(), page);
        click("sectionManagerButton");
        click(("editAppSection-" + id).toUtf8());
        QPointer<QQuickItem> tab = item(("nav-app-" + id).toUtf8());
        QVERIFY(tab);
        setText("shortcutNameField", "Renamed editor");
        click("saveShortcutButton");
        QVariantMap renamed;
        for (const auto &saved : backend->entries())
            if (saved.toMap().value("id") == id) renamed = saved.toMap();
        QCOMPARE(renamed.value("label").toString(), QString("Renamed editor"));
        QVERIFY(tab);
        QCOMPARE(tab->property("fullLabel").toString(), QString("Renamed editor"));
        auto *appSession = qvariant_cast<QObject *>(view->property("session"));
        QVERIFY(appSession);
        QTRY_COMPARE(appSession->property("applicationName").toString(), QString("Renamed editor"));
        QVERIFY(backend->removeItem(id, renamed));
        QTRY_COMPARE(session->property("selectedTab").toString(), QString("shortcuts"));
        QTRY_VERIFY(view.isNull());
    }
    void installedApplicationCanBeChosenSavedAndRenamed() {
        assignGroup("github", "Development");
        chooseIndex("shortcutGroupFilter", 2);
        click("addInstalledAppButton");
        QTRY_VERIFY(!backend->applicationsLoading());
        QCOMPARE(backend->applications().size(), 1);
        setText("installedAppSearchField", "LOCAL EDITOR");
        click("installed-app-local-editor.desktop");
        QCOMPARE(item("shortcutNameField")->property("text").toString(), "Test Local Editor");
        click("saveShortcutButton");
        QCOMPARE(backend->entries().size(), 5);
        const auto added = backend->entries().last().toMap();
        QCOMPARE(added["kind"].toString(), "desktop");
        QCOMPARE(added["group"].toString(), "Development");
        QCOMPARE(added["target"].toString(), "local-editor.desktop");
        QCOMPARE(added["iconName"].toString(), "utilities-terminal");
        const auto id = added["id"].toString();
        QVERIFY(backend->activate(id, true));
        QCOMPARE(backend->status(), "Would open: local-editor.desktop");
        click("islandManageButton");
        const auto edit = ("edit-" + id).toUtf8(); click(edit.constData());
        setText("shortcutNameField", "My local editor");
        click("saveShortcutButton");
        QCOMPARE(backend->entries().last().toMap()["label"].toString(), "My local editor");
        const auto remove = ("remove-" + id).toUtf8(); click(remove.constData());
        click("confirmRemoveButton");
        QCOMPARE(backend->entries().size(), 4);
    }
    void editingArgumentsDoesNotFlattenSpacesOrQuotes() {
        auto original = backend->entries().at(3).toMap();
        auto draft = original;
        const QStringList args{"--workdir", "/tmp/a folder", "literal\"quote", ""};
        draft["arguments"] = args;
        QVERIFY(backend->saveItem(draft, original));
        click("islandManageButton");
        click("edit-terminal");
        QVERIFY(item("shortcutArgument-1"));
        QCOMPARE(item("shortcutArgument-1")->property("text").toString(), "/tmp/a folder");
        setText("shortcutNameField", "Terminal renamed");
        click("saveShortcutButton");
        Backend loaded(Backend::defaultConfigPath(), true);
        QCOMPARE(loaded.items()->items().at(3).arguments, args);
    }
    void concurrentEditKeepsDraftVisibleAndReportsConflict() {
        click("islandManageButton"); click("edit-github");
        setText("shortcutNameField", "My draft");
        Backend other(Backend::defaultConfigPath(), true);
        const auto original = other.entries().first().toMap();
        auto changed = original; changed["label"] = "Elsewhere";
        QVERIFY(other.saveItem(changed, original));
        QTRY_COMPARE(backend->entries().first().toMap()["label"].toString(), "Elsewhere");
        QCOMPARE(item("shortcutNameField")->property("text").toString(), "My draft");
        click("saveShortcutButton");
        QVERIFY(session->property("editing").toBool());
        QVERIFY(backend->hasError());
        QVERIFY(backend->status().contains("changed elsewhere"));
        click("cancelShortcutButton");
        QVERIFY(!session->property("editing").toBool());
    }
};
QTEST_MAIN(EditorTests)
#include "test_shortcut_ui.moc"
