#include "NativeHostView.h"
#include "NativeAppSession.h"
#include <QGuiApplication>
#include <QQuickWindow>
#include <QWaylandCompositor>
#include <QWaylandOutput>
#include <QWaylandSeat>
#include <QWaylandKeyboard>
#include <QWaylandSurface>
#include <QQmlEngine>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <sys/stat.h>
#include <QOpenGLContext>
#include <QOffscreenSurface>
#include <algorithm>
#include <QtTest>
#include <wayland-server-core.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include <sys/socket.h>
#include <sys/mman.h>
#include <poll.h>
#include <unistd.h>
#include <functional>
#include <QLibrary>
#include <QTimer>
#include "xdg-shell-client-protocol.h"

// Test transport only: Qt initializes its normal compositor globals, seat and
// keyboard, while a connected Unix socketpair replaces the forbidden listener.
// No keyboard, client or protocol operation is stubbed.
extern "C" int wl_display_add_socket(struct wl_display *,const char *){return 0;}
extern "C" const char *wl_display_add_socket_auto(struct wl_display *){return "test-socketpair-only";}

class Probe:public QObject {
 Q_OBJECT
 Q_PROPERTY(QObject *server READ server WRITE setServer)
public:
 QPointer<QWaylandCompositor> compositor;
 QObject *server()const{return compositor;}
 void setServer(QObject *s){compositor=qobject_cast<QWaylandCompositor *>(s);}
};
static QPointer<Probe> probe;

struct Client {
 wl_display *display=nullptr;wl_registry *registry=nullptr;wl_compositor *compositor=nullptr;wl_subcompositor *subcompositor=nullptr;wl_shm *shm=nullptr;wl_seat *seat=nullptr;wl_keyboard *keyboard=nullptr;wl_pointer *pointer=nullptr;wl_surface *pointerEntered=nullptr;int buttonPresses=0;xdg_wm_base *shell=nullptr;
 wl_surface *root=nullptr,*child=nullptr,*entered=nullptr;wl_subsurface *sub=nullptr;xdg_surface *xdg=nullptr;xdg_toplevel *top=nullptr;
 xkb_context *xkb=xkb_context_new(XKB_CONTEXT_NO_FLAGS);xkb_keymap *map=nullptr;xkb_state *state=nullptr;
 QList<QPair<uint,uint>> keys;QList<wl_surface*> keyFocus;QString text;uint32_t depressed=0;bool configured=false;int enters=0;QList<wl_surface*>enteredSurfaces;bool dialogConfigured=false;int closeRequests=0;QList<wl_buffer*>buffers;
 QList<QSize> fullscreenSizes;
 static void global(void *data,wl_registry *reg,uint32_t name,const char *interface,uint32_t version){
  auto &c=*static_cast<Client*>(data);
  if(!strcmp(interface,"wl_compositor"))c.compositor=static_cast<wl_compositor*>(wl_registry_bind(reg,name,&wl_compositor_interface,qMin(version,4u)));
  else if(!strcmp(interface,"wl_subcompositor"))c.subcompositor=static_cast<wl_subcompositor*>(wl_registry_bind(reg,name,&wl_subcompositor_interface,1));
  else if(!strcmp(interface,"wl_shm"))c.shm=static_cast<wl_shm*>(wl_registry_bind(reg,name,&wl_shm_interface,1));
  else if(!strcmp(interface,"xdg_wm_base")){c.shell=static_cast<xdg_wm_base*>(wl_registry_bind(reg,name,&xdg_wm_base_interface,1));static const xdg_wm_base_listener l{[](void*,xdg_wm_base *s,uint32_t serial){xdg_wm_base_pong(s,serial);}};xdg_wm_base_add_listener(c.shell,&l,&c);}
  else if(!strcmp(interface,"wl_seat")){c.seat=static_cast<wl_seat*>(wl_registry_bind(reg,name,&wl_seat_interface,qMin(version,4u)));static const wl_seat_listener l{[](void *d,wl_seat *s,uint32_t caps){auto &c=*static_cast<Client*>(d);if((caps&WL_SEAT_CAPABILITY_POINTER)&&!c.pointer){c.pointer=wl_seat_get_pointer(s);c.listenPointer();}if((caps&WL_SEAT_CAPABILITY_KEYBOARD)&&!c.keyboard){c.keyboard=wl_seat_get_keyboard(s);c.listenKeys();}},[](void*,wl_seat*,const char*){}};wl_seat_add_listener(c.seat,&l,&c);}
 }
 void listenPointer(){
  static const wl_pointer_listener l{
   [](void*d,wl_pointer*,uint32_t,wl_surface*s,wl_fixed_t,wl_fixed_t){static_cast<Client*>(d)->pointerEntered=s;},
   [](void*d,wl_pointer*,uint32_t,wl_surface*){static_cast<Client*>(d)->pointerEntered=nullptr;},
   [](void*,wl_pointer*,uint32_t,wl_fixed_t,wl_fixed_t){},
   [](void*d,wl_pointer*,uint32_t,uint32_t,uint32_t,uint32_t pressed){if(pressed)++static_cast<Client*>(d)->buttonPresses;},
   [](void*,wl_pointer*,uint32_t,uint32_t,wl_fixed_t){}
  };wl_pointer_add_listener(pointer,&l,this);
 }
 void listenKeys(){
  static const wl_keyboard_listener l{
   [](void*d,wl_keyboard*,uint32_t format,int32_t fd,uint32_t size){auto&c=*static_cast<Client*>(d);if(format==WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1){auto p=mmap(nullptr,size,PROT_READ,MAP_PRIVATE,fd,0);if(p!=MAP_FAILED){c.map=xkb_keymap_new_from_string(c.xkb,static_cast<char*>(p),XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);if(c.map)c.state=xkb_state_new(c.map);munmap(p,size);}}close(fd);},
   [](void*d,wl_keyboard*,uint32_t,wl_surface*s,wl_array*){auto&c=*static_cast<Client*>(d);c.entered=s;++c.enters;c.enteredSurfaces.append(s);},
   [](void*d,wl_keyboard*,uint32_t,wl_surface*){static_cast<Client*>(d)->entered=nullptr;},
   [](void*d,wl_keyboard*,uint32_t,uint32_t,uint32_t key,uint32_t pressed){auto&c=*static_cast<Client*>(d);c.keys.append({key,pressed});c.keyFocus.append(c.entered);if(pressed&&c.state){char b[64];int n=xkb_state_key_get_utf8(c.state,key+8,b,sizeof(b));if(n>0)c.text+=QString::fromUtf8(b,n);}},
   [](void*d,wl_keyboard*,uint32_t,uint32_t depressed,uint32_t latched,uint32_t locked,uint32_t group){auto&c=*static_cast<Client*>(d);c.depressed=depressed;if(c.state)xkb_state_update_mask(c.state,depressed,latched,locked,0,0,group);},
   [](void*,wl_keyboard*,int32_t,int32_t){}
  };wl_keyboard_add_listener(keyboard,&l,this);
 }
 bool attach(wl_surface *surface,int w,int h,uint32_t color){
  int fd=memfd_create("island-protocol-fixture",MFD_CLOEXEC);if(fd<0)return false;
  if(ftruncate(fd,w*h*4)!=0){close(fd);return false;}
  auto p=static_cast<uint32_t*>(mmap(nullptr,w*h*4,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0));if(p==MAP_FAILED){close(fd);return false;}std::fill(p,p+w*h,color);
  auto pool=wl_shm_create_pool(shm,fd,w*h*4);auto b=wl_shm_pool_create_buffer(pool,0,w,h,w*4,WL_SHM_FORMAT_ARGB8888);buffers.append(b);wl_shm_pool_destroy(pool);munmap(p,w*h*4);close(fd);
  wl_surface_attach(surface,b,0,0);wl_surface_damage(surface,0,0,w,h);wl_surface_commit(surface);return true;
 }
 bool connectServer(QWaylandCompositor *server){
  int pair[2];if(::socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)!=0)return false;
  if(!wl_client_create(server->display(),pair[0])){close(pair[0]);close(pair[1]);return false;}
  display=wl_display_connect_to_fd(pair[1]);if(!display){close(pair[1]);return false;}
  registry=wl_display_get_registry(display);static const wl_registry_listener reg{&Client::global,[](void*,wl_registry*,uint32_t){}};wl_registry_add_listener(registry,&reg,this);
  return pump(server,[&]{return compositor&&subcompositor&&shm&&shell&&keyboard&&state;});
 }
 bool createWindow(QWaylandCompositor *server,int w,int h,uint32_t color){
  root=wl_compositor_create_surface(compositor);xdg=xdg_wm_base_get_xdg_surface(shell,root);top=xdg_surface_get_toplevel(xdg);
  static const xdg_toplevel_listener events{
   [](void *data,xdg_toplevel *,int32_t w,int32_t h,wl_array *states){
       if(!states->size)return;
       const auto *begin=static_cast<const uint32_t *>(states->data);
       const auto *end=begin+states->size/sizeof(uint32_t);
       if(std::find(begin,end,XDG_TOPLEVEL_STATE_FULLSCREEN)!=end)
           static_cast<Client *>(data)->fullscreenSizes.append(QSize(w,h));
   },
   [](void *data,xdg_toplevel *){++static_cast<Client *>(data)->closeRequests;}
  };
  xdg_toplevel_add_listener(top,&events,this);
  static const xdg_surface_listener configure{[](void*d,xdg_surface*s,uint32_t serial){auto&c=*static_cast<Client*>(d);xdg_surface_ack_configure(s,serial);c.configured=true;}};xdg_surface_add_listener(xdg,&configure,this);wl_surface_commit(root);
  return pump(server,[&]{return configured;})&&attach(root,w,h,color);
 }
 bool pump(QWaylandCompositor *server,std::function<bool()> predicate,int timeout=4000){QDeadlineTimer deadline(timeout);while(!deadline.hasExpired()){wl_display_flush(display);server->processWaylandEvents();pollfd fd{wl_display_get_fd(display),POLLIN,0};if(::poll(&fd,1,0)>0){if(wl_display_dispatch(display)<0)return false;}else wl_display_dispatch_pending(display);QCoreApplication::processEvents();if(predicate())return true;QTest::qWait(5);}return false;}
 ~Client(){if(display)wl_display_disconnect(display);if(state)xkb_state_unref(state);if(map)xkb_keymap_unref(map);xkb_context_unref(xkb);}
};
class NativeProtocolTests:public QObject {
 Q_OBJECT
private slots:
 void stoppingAfterClientWindowAndHostTeardown(){
  QOpenGLContext gl;
  if(!gl.create())QSKIP("Test needs a graphics context for the native host.");
  QTemporaryDir dir;
  NativeAppOptions options;
  options.application=NativeAppOptions::Web;
  options.webService="notion-web";
  options.browserKind="firefox";
  options.browserExecutable=dir.filePath("browser-fixture");
  options.runtimeDirectory=dir.path();
  options.profileRoot=dir.filePath("profile");
  options.supported=true;
  options.checkGraphicsApi=false;
  QFile fixture(options.browserExecutable);
  QVERIFY(fixture.open(QIODevice::WriteOnly));
  fixture.write("#!"+QStandardPaths::findExecutable("sh").toUtf8()+"\nexec sleep 60\n");
  fixture.close();
  QVERIFY(fixture.setPermissions(QFileDevice::ReadOwner|QFileDevice::ExeOwner));
  NativeAppSession session(dir.filePath("items.json"),options);
  QVERIFY(session.prepare());
  const auto socket=dir.filePath(session.socketName()).toLocal8Bit();
  QVERIFY(::mknod(socket.constData(),S_IFSOCK|0600,0)==0);
  QQuickWindow outer;
  outer.resize(400,300);outer.show();
  QVERIFY(QTest::qWaitForWindowExposed(&outer));
  auto view=std::make_unique<NativeHostView>(outer.contentItem());
  view->setSize({300,200});
  view->setSession(&session);
  view->setProperty("sceneSource",QUrl::fromLocalFile(ISLAND_NATIVE_PROTOCOL_SCENE));
  QVERIFY(view->start());
  QVERIFY(probe && probe->compositor);
  auto *server=probe->compositor.data();
  QCOMPARE(server->defaultOutput()->currentMode().size(),QSize(300,200));
  Client client;
  QVERIFY(client.connectServer(server));
  QVERIFY(client.createWindow(server,300,200,0xff245b32));
  QVERIFY(client.pump(server,[&]{return client.fullscreenSizes.contains(QSize(300,200));}));
  const auto beforeFit=client.fullscreenSizes.size();
  view->fit();view->fit();view->fit();
  QTest::qWait(50);
  QVERIFY(client.pump(server,[]{return true;}));
  QCOMPARE(client.fullscreenSizes.size(),beforeFit);
  xdg_toplevel_unset_fullscreen(client.top);
  QVERIFY(client.pump(server,[&]{return client.fullscreenSizes.size()>beforeFit;}));
  session.stop();
  QVERIFY(client.pump(server,[&]{return client.closeRequests==1;}));
  // The process outlives its window. Panel unload must now stop only the
  // owned process, even if Qt has queued deletion of the old role objects.
  xdg_toplevel_destroy(client.top);
  xdg_surface_destroy(client.xdg);
  wl_surface_destroy(client.root);
  wl_display_flush(client.display);
  server->processWaylandEvents();
  view.reset();
  QTRY_VERIFY(!session.running());
 }
 void realClientSubsurfaceReceivesRootKeyboardFocusAndText_data(){QTest::addColumn<bool>("dialog");QTest::addColumn<bool>("secondCompositor");QTest::addColumn<bool>("nativeEvents");QTest::addColumn<bool>("emptyInput");QTest::addColumn<bool>("delayedActivation");QTest::addColumn<bool>("duplicateKeyboard");
  QTest::newRow("render-subsurface")<<false<<false<<false<<false<<false<<false;
  QTest::newRow("parented-browser-dialog")<<true<<false<<false<<false<<false<<false;
  QTest::newRow("native-window-events")<<false<<false<<true<<false<<false<<false;
  QTest::newRow("second-compositor-native-keys")<<false<<true<<true<<false<<false<<false;
  QTest::newRow("empty-input-subsurface-native-control")<<false<<false<<true<<true<<false<<false;
  QTest::newRow("inactive-outer-window-activation")<<false<<false<<true<<true<<true<<false;
  QTest::newRow("two-keyboards-same-client")<<false<<false<<false<<true<<false<<true;
  QTest::newRow("two-keyboards-bound-after-focus-native-events")<<false<<false<<true<<true<<false<<true;}
 void realClientSubsurfaceReceivesRootKeyboardFocusAndText(){
  QFETCH(bool,dialog);QFETCH(bool,secondCompositor);QFETCH(bool,nativeEvents);QFETCH(bool,emptyInput);QFETCH(bool,delayedActivation);QFETCH(bool,duplicateKeyboard);
  if(nativeEvents && QGuiApplication::platformName()!=QStringLiteral("xcb"))QSKIP("Native XTest injection needs a real Xcb/Xorg display; the separate protocol rows do not.");
  QOpenGLContext gl;if(!gl.create())QSKIP("No OpenGL context; run socketpair/Wayland keyboard integration with a GL display.");
  QOffscreenSurface glSurface;glSurface.setFormat(gl.format());glSurface.create();if(!glSurface.isValid() || !gl.makeCurrent(&glSurface))QSKIP("No usable OpenGL surface.");gl.doneCurrent();QTemporaryDir dir;
  NativeAppOptions options;options.supported=true;options.checkGraphicsApi=false;options.runtimeDirectory=dir.path();options.profileRoot=dir.filePath("profile");NativeAppSession session(dir.filePath("config.json"),options);
  QQuickWindow outer;outer.resize(400,300);outer.show();outer.requestActivate();QVERIFY(QTest::qWaitForWindowExposed(&outer));QTRY_COMPARE(QGuiApplication::focusWindow(),&outer);
  NativeHostView view(outer.contentItem());view.setSize({300,200});view.setSession(&session);view.setProperty("sceneSource",QUrl::fromLocalFile(ISLAND_NATIVE_PROTOCOL_SCENE));view.start();QVERIFY(view.initialized());QVERIFY(probe);QVERIFY(probe->compositor);
  auto server=probe->compositor;QVERIFY(server->isCreated());QVERIFY(server->defaultSeat());QVERIFY(server->defaultSeat()->keyboard());
  Client c;QVERIFY(c.connectServer(server));std::unique_ptr<Client> otherKeyboard;std::unique_ptr<Client> unfocusedClient;if(duplicateKeyboard && !nativeEvents){otherKeyboard=std::make_unique<Client>();otherKeyboard->keyboard=wl_seat_get_keyboard(c.seat);otherKeyboard->listenKeys();QVERIFY(c.pump(server,[&]{return otherKeyboard->state;}));}QVERIFY(c.createWindow(server,300,200,0xff245b32));c.child=wl_compositor_create_surface(c.compositor);if(emptyInput){auto *region=wl_compositor_create_region(c.compositor);wl_surface_set_input_region(c.child,region);wl_region_destroy(region);}c.sub=wl_subcompositor_get_subsurface(c.subcompositor,c.child,c.root);wl_subsurface_set_position(c.sub,20,20);QVERIFY(c.attach(c.child,100,60,0xffddaa22));wl_surface_commit(c.root);
  QVERIFY(c.pump(server,[&]{return server->surfaces().size()==2 && view.frameSize()==QSize(300,200);}));QTest::qWait(200);
  const auto renderedColor=[&](QPoint point){return outer.grabWindow().pixelColor(point*outer.devicePixelRatio());};
  QTRY_COMPARE(renderedColor({40,40}),QColor("#ddaa22"));QCOMPARE(renderedColor({5,5}),QColor("#245b32"));
  if(!nativeEvents && !dialog && !secondCompositor){
   view.focusClient();
   QVERIFY(c.pump(server,[&]{return c.entered==c.root;}));
   QVERIFY(view.hasActiveFocus());
  }
  std::unique_ptr<NativeAppSession> backgroundSession;std::unique_ptr<NativeHostView> backgroundView;std::unique_ptr<Client> backgroundClient;QPointer<QWaylandCompositor> backgroundServer;
  if(secondCompositor){outer.resize(640,300);backgroundSession=std::make_unique<NativeAppSession>(dir.filePath("second.json"),options);backgroundView=std::make_unique<NativeHostView>(outer.contentItem());backgroundView->setX(310);backgroundView->setSize({200,200});backgroundView->setSession(backgroundSession.get());backgroundView->setProperty("sceneSource",QUrl::fromLocalFile(ISLAND_NATIVE_PROTOCOL_SCENE));backgroundView->start();QVERIFY(backgroundView->initialized());backgroundServer=probe->compositor;QVERIFY(backgroundServer && backgroundServer!=server);
   backgroundClient=std::make_unique<Client>();QVERIFY(backgroundClient->connectServer(backgroundServer));QVERIFY(backgroundClient->createWindow(backgroundServer,200,200,0xff884466));QVERIFY(backgroundClient->pump(backgroundServer,[&]{return !backgroundServer->surfaces().isEmpty() && backgroundServer->surfaces().first()->hasContent();}));QTest::qWait(100);
   QTest::mouseClick(&outer,Qt::LeftButton,Qt::NoModifier,{350,40});QVERIFY(backgroundClient->pump(backgroundServer,[&]{return backgroundClient->entered==backgroundClient->root;}));
  }
  std::unique_ptr<QQuickWindow> parking;
  if(delayedActivation){parking=std::make_unique<QQuickWindow>();parking->resize(160,80);parking->show();parking->requestActivate();QVERIFY(QTest::qWaitForWindowExposed(parking.get()));QTRY_COMPARE(QGuiApplication::focusWindow(),parking.get());
   connect(&view,&NativeHostView::activationRequested,&outer,[&]{QTimer::singleShot(20,&outer,[&]{outer.requestActivate();});});
  }
  QTest::mouseClick(&outer,Qt::LeftButton,Qt::NoModifier,{40,40});if(delayedActivation){QTRY_COMPARE(QGuiApplication::focusWindow(),&outer);QVERIFY(view.hasActiveFocus());}QVERIFY(c.pump(server,[&]{return c.enters>0;}));
  if(duplicateKeyboard && nativeEvents){
   const auto originalEnters=c.enters;otherKeyboard=std::make_unique<Client>();otherKeyboard->keyboard=wl_seat_get_keyboard(c.seat);otherKeyboard->listenKeys();
   QVERIFY(c.pump(server,[&]{return otherKeyboard->state && otherKeyboard->entered==c.root;}));QCOMPARE(c.enters,originalEnters);
  }
  if(duplicateKeyboard){unfocusedClient=std::make_unique<Client>();QVERIFY(unfocusedClient->connectServer(server));}
  qInfo()<<"actual enter id"<<wl_proxy_get_id(reinterpret_cast<wl_proxy*>(c.entered))<<"root"<<wl_proxy_get_id(reinterpret_cast<wl_proxy*>(c.root))<<"child"<<wl_proxy_get_id(reinterpret_cast<wl_proxy*>(c.child));
  QVERIFY(c.pump(server,[&]{return c.buttonPresses>0;}));QCOMPARE(c.pointerEntered,emptyInput?c.root:c.child);
  if(!nativeEvents){
  QKeyEvent press(QEvent::KeyPress,Qt::Key_A,Qt::NoModifier,38,0x61,0,"a");QCoreApplication::sendEvent(&outer,&press);QKeyEvent release(QEvent::KeyRelease,Qt::Key_A,Qt::NoModifier,38,0x61,0,"a");QCoreApplication::sendEvent(&outer,&release);
  QVERIFY(c.pump(server,[&]{return c.keys.size()>=2;}));QCOMPARE(c.keys.first().first,30u);QCOMPARE(c.text,QString("a"));
  }
  if(nativeEvents){
  // Deliver a real X server event through Qt's QPA/WSI path, not sendEvent.
  c.keys.clear();c.text.clear();if(otherKeyboard){otherKeyboard->keys.clear();otherKeyboard->text.clear();}QLibrary x11("X11",6),xtst("Xtst",6);
  auto open=reinterpret_cast<void*(*)(const char*)>(x11.resolve("XOpenDisplay"));auto focus=reinterpret_cast<int(*)(void*,unsigned long,int,unsigned long)>(x11.resolve("XSetInputFocus"));auto flush=reinterpret_cast<int(*)(void*)>(x11.resolve("XFlush"));auto closeX=reinterpret_cast<int(*)(void*)>(x11.resolve("XCloseDisplay"));auto fake=reinterpret_cast<int(*)(void*,unsigned int,int,unsigned long)>(xtst.resolve("XTestFakeKeyEvent"));
  if(!open || !focus || !flush || !closeX || !fake)QSKIP("Native XTest injection needs runtime libX11 and libXtst; protocol-only rows remain available.");auto connection=open(qgetenv("DISPLAY").constData());QVERIFY(connection);focus(connection,outer.winId(),2,0);fake(connection,38,1,0);fake(connection,38,0,0);flush(connection);
  QVERIFY(c.pump(server,[&]{return c.keys.size()>=2;}));QCOMPARE(c.text,QString("a"));QCOMPARE(c.keys.size(),2);
  c.keys.clear();c.text.clear();if(otherKeyboard){otherKeyboard->keys.clear();otherKeyboard->text.clear();}fake(connection,50,1,0);fake(connection,38,1,0);fake(connection,38,0,0);fake(connection,50,0,0);flush(connection);QVERIFY(c.pump(server,[&]{return c.keys.size()>=4;}));QCOMPARE(c.text,QString("A"));QVERIFY(c.pump(server,[&]{return c.depressed==0;},1000));
  closeX(connection);
  }
  if(backgroundClient){QVERIFY(backgroundClient->pump(backgroundServer,[]{return true;}));QVERIFY(backgroundClient->keys.isEmpty());QVERIFY(backgroundClient->text.isEmpty());}
  if(otherKeyboard){QVERIFY(c.pump(server,[&]{return otherKeyboard->entered==c.root && !otherKeyboard->keys.isEmpty();}));QCOMPARE(otherKeyboard->text,c.text);QCOMPARE(otherKeyboard->keys,c.keys);QVERIFY(view.inputDiagnostics()["keyboardEventsRelayed"].toULongLong()>0);
   QVERIFY(unfocusedClient->keys.isEmpty());QCOMPARE(unfocusedClient->enters,0);
   wl_keyboard_release(otherKeyboard->keyboard);otherKeyboard->keyboard=nullptr;QVERIFY(c.pump(server,[]{return true;}));QTest::qWait(20);
   const auto priorText=c.text;const auto priorKeys=c.keys.size();QKeyEvent extraPress(QEvent::KeyPress,Qt::Key_C,Qt::NoModifier,54,0x63,0,"c");QCoreApplication::sendEvent(&outer,&extraPress);QKeyEvent extraRelease(QEvent::KeyRelease,Qt::Key_C,Qt::NoModifier,54,0x63,0,"c");QCoreApplication::sendEvent(&outer,&extraRelease);
   QVERIFY(c.pump(server,[&]{return c.keys.size()==priorKeys+2;}));QCOMPARE(c.text,priorText+"c");QVERIFY(unfocusedClient->keys.isEmpty());
  }
  QCOMPARE(c.entered,c.root);for(auto *surface:c.enteredSurfaces)QCOMPARE(surface,c.root);for(auto *surface:c.keyFocus)QCOMPARE(surface,c.root);
  if(dialog){
   auto *dialogSurface=wl_compositor_create_surface(c.compositor);auto *dialogXdg=xdg_wm_base_get_xdg_surface(c.shell,dialogSurface);auto *dialogTop=xdg_surface_get_toplevel(dialogXdg);xdg_toplevel_set_parent(dialogTop,c.top);
   static const xdg_surface_listener dialogConfigure{[](void*d,xdg_surface*s,uint32_t serial){auto&c=*static_cast<Client*>(d);xdg_surface_ack_configure(s,serial);c.dialogConfigured=true;}};xdg_surface_add_listener(dialogXdg,&dialogConfigure,&c);wl_surface_commit(dialogSurface);
   QVERIFY2(c.pump(server,[&]{return c.dialogConfigured;}),"Parented authentication dialogs must receive an initial xdg configure");
   QVERIFY(c.attach(dialogSurface,160,100,0xff3366bb));QVERIFY(c.pump(server,[&]{return server->surfaces().size()==3;}));QTest::qWait(100);QTest::mouseClick(&outer,Qt::LeftButton,Qt::NoModifier,{100,70});QVERIFY(c.pump(server,[&]{return c.entered==dialogSurface;}));QCOMPARE(c.entered,dialogSurface);
  }
  if(duplicateKeyboard && !nativeEvents){
   QPointer<QWaylandSurface> chosenSurface;for(auto *surface:server->surfaces())if(wl_resource_get_id(surface->resource())==wl_proxy_get_id(reinterpret_cast<wl_proxy *>(c.child)))chosenSurface=surface;
   QVERIFY(chosenSurface);Client replacementKeyboard;replacementKeyboard.keyboard=wl_seat_get_keyboard(c.seat);replacementKeyboard.listenKeys();QVERIFY(c.pump(server,[&]{return replacementKeyboard.entered==c.root;}));
   bool selected=false;QObject focusOwner;
   connect(server->defaultSeat()->keyboard(),&QWaylandKeyboard::focusChanged,&focusOwner,[&](QWaylandSurface *surface){if(!surface && !selected){selected=true;server->defaultSeat()->setKeyboardFocus(chosenSurface);}});
   wl_keyboard_release(replacementKeyboard.keyboard);replacementKeyboard.keyboard=nullptr;
   QVERIFY(c.pump(server,[&]{return selected && c.entered==c.child;}));
   QCOMPARE(server->defaultSeat()->keyboardFocus(),chosenSurface.data());QCOMPARE(server->defaultSeat()->keyboard()->focus(),chosenSurface.data());
   QVERIFY(unfocusedClient->keys.isEmpty());QCOMPARE(unfocusedClient->enters,0);
  }

 }
};
int main(int argc,char**argv){QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);QGuiApplication app(argc,argv);qmlRegisterSingletonType<Probe>("DevIslandNativeProtocolTests",1,0,"Probe",[](QQmlEngine*,QJSEngine*)->QObject*{probe=new Probe;return probe;});NativeProtocolTests tests;return QTest::qExec(&tests,argc,argv);}
#include "test_native_protocol.moc"
