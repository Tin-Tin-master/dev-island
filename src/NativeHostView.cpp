#include "NativeHostView.h"
#include "NativeAppSession.h"
#include <QCoreApplication>
#include <QFocusEvent>
#include <QHoverEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMutex>
#include <QMutexLocker>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QSGImageNode>
#include <QSGTexture>
#include <QPointingDevice>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickGraphicsDevice>
#include <QQuickRenderControl>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <QSGTextureProvider>
#include <QThread>
#include <QTimer>
#include <QWheelEvent>
#if ISLAND_NATIVE_TELEGRAM_ENABLED
#include <QWaylandQuickItem>
#include <QWaylandQuickShellSurfaceItem>
#include <QWaylandCompositor>
#include <QWaylandSeat>
#include <QWaylandKeyboard>
#include <QWaylandSurface>
#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <array>
#include <cstring>
#endif
#include <algorithm>

namespace {
#if ISLAND_NATIVE_TELEGRAM_ENABLED
// GTK and Firefox can bind the same seat's keyboard more than once on one
// connection. Qt 6 selects a single keyboard resource for its focused client;
// GTK still needs focus and keys on its own resource. Relay those four core
// events to the client's other bindings of that exact seat. No keymap, text,
// key values or protocol trace is retained.
class NativeKeyboardRelay final : public QObject {
    struct Binding {QPointer<QWaylandSeat> seat;wl_resource *focus=nullptr;};
    struct Client;
    // Only this C-compatible hook uses a first-member cast; Client itself
    // contains Qt containers and does not need to have a particular layout.
    struct DestroyHook {wl_listener listener;Client *client;};
    struct Client {
        DestroyHook destroyed;
        NativeKeyboardRelay *owner;
        wl_client *client;
        QHash<uint32_t,Binding> keyboards;
        Client(NativeKeyboardRelay *relay,wl_client *value):owner(relay),client(value){
            destroyed.client=this;
            destroyed.listener.notify=[](wl_listener *listener,void *){
                auto *self=reinterpret_cast<DestroyHook *>(listener)->client;
                self->owner->m_clients.remove(self->client);
                delete self;
            };
            wl_client_add_destroy_listener(client,&destroyed.listener);
        }
        ~Client(){wl_list_remove(&destroyed.listener.link);}
    };
    QHash<wl_client *,Client *> m_clients;
    wl_protocol_logger *m_logger=nullptr;
    bool m_relaying=false;
    quint64 m_events=0;
    Client *client(wl_client *value){
        auto *entry=m_clients.value(value);
        if(!entry){entry=new Client(this,value);m_clients.insert(value,entry);}
        return entry;
    }
    void repairReleasedFocus(QPointer<QWaylandSeat> seat,QPointer<QWaylandSurface> surface){
        if(!seat || !surface || surface->isDestroyed() || seat->keyboardFocus()!=surface)return;
        const QPointer<QWaylandKeyboard> keyboard=seat->keyboard();
        // Qt clears its single resource pointer when that binding is released,
        // but retains the surface. Re-select only when no current resource took
        // over in the meantime. This never changes another client's focus.
        if(!keyboard || keyboard->focusClient())return;
        if(auto *entry=m_clients.value(surface->waylandClient())){
            for(auto binding=entry->keyboards.cbegin();binding!=entry->keyboards.cend();++binding){
                if(binding->seat!=seat || binding->focus!=surface->resource())continue;
                if(auto *resource=wl_client_get_object(entry->client,binding.key())){
                    // The normal relay sends this leave to any remaining
                    // siblings, balancing their following enter events.
                    wl_keyboard_send_leave(resource,seat->compositor()->nextSerial(),surface->resource());
                    break;
                }
            }
        }
        if(!seat || !surface || seat->keyboard()!=keyboard || seat->keyboardFocus()!=surface)return;
        keyboard->setFocus(nullptr);
        // focusChanged is synchronous. A handler may choose another surface
        // or delete one of these objects; respect that newer focus decision.
        if(!keyboard || !seat || !surface || surface->isDestroyed() || seat->keyboard()!=keyboard
            || seat->keyboardFocus() || keyboard->focus())return;
        keyboard->setFocus(surface);
    }
    void message(wl_protocol_logger_type direction,const wl_protocol_logger_message *message){
        if(m_relaying || !message || !message->resource || !message->message)return;
        const auto *type=wl_resource_get_class(message->resource);
        const auto *name=message->message->name;
        auto *owner=wl_resource_get_client(message->resource);
        if(direction==WL_PROTOCOL_LOGGER_REQUEST){
            if(!std::strcmp(type,"wl_seat") && !std::strcmp(name,"get_keyboard") && message->arguments_count==1){
                if(auto *seat=QWaylandSeat::fromSeatResource(message->resource))
                    client(owner)->keyboards.insert(message->arguments[0].n,{seat,nullptr});
            }else if(!std::strcmp(type,"wl_keyboard") && !std::strcmp(name,"release")){
                if(auto *entry=m_clients.value(owner)){
                    auto binding=entry->keyboards.take(wl_resource_get_id(message->resource));
                    const QPointer<QWaylandSeat> seat=binding.seat;
                    const QPointer<QWaylandSurface> surface=seat?seat->keyboardFocus():nullptr;
                    // Run after Qt has actually destroyed the released resource.
                    if(seat && surface)QTimer::singleShot(0,this,[this,seat,surface]{repairReleasedFocus(seat,surface);});
                }
            }
            return;
        }
        if(std::strcmp(type,"wl_keyboard"))return;
        const bool entering=!std::strcmp(name,"enter"),leaving=!std::strcmp(name,"leave"),modifiers=!std::strcmp(name,"modifiers");
        if(!entering && !leaving && !modifiers && std::strcmp(name,"key"))return;
        auto *entry=m_clients.value(owner);if(!entry)return;
        auto source=entry->keyboards.find(wl_resource_get_id(message->resource));
        if(source==entry->keyboards.end() || !source->seat)return;
        auto *seat=source->seat.data();
        auto *focus=entering || leaving?reinterpret_cast<wl_resource *>(message->arguments[1].o):source->focus;
        if(entering)source->focus=focus;
        else if(leaving)source->focus=nullptr;
        QList<wl_resource *> destinations;
        for(auto binding=entry->keyboards.begin();binding!=entry->keyboards.end();++binding){
            if(binding.key()==wl_resource_get_id(message->resource) || binding->seat!=seat)continue;
            auto *resource=wl_client_get_object(owner,binding.key());
            if(!resource || std::strcmp(wl_resource_get_class(resource),"wl_keyboard"))continue;
            if(entering){if(binding->focus==focus)continue;binding->focus=focus;}
            else if(leaving){if(binding->focus!=focus)continue;binding->focus=nullptr;}
            // Qt sends the initial modifier state before enter. Deliver that
            // state to every binding too, including the not-yet-focused ones.
            else if(!modifiers && (!focus || binding->focus!=focus))continue;
            destinations.append(resource);
        }
        std::array<wl_argument,8> arguments;
        if(message->arguments_count<0 || message->arguments_count>int(arguments.size()))return;
        std::copy_n(message->arguments,message->arguments_count,arguments.begin());
        m_relaying=true;
        for(auto *destination:destinations){
            wl_resource_post_event_array(destination,uint32_t(message->message_opcode),arguments.data());
            ++m_events;
            if(m_clients.value(owner)!=entry)break;
        }
        m_relaying=false;
    }
public:
    explicit NativeKeyboardRelay(QWaylandCompositor *server){
        m_logger=wl_display_add_protocol_logger(server->display(),[](void *data,wl_protocol_logger_type direction,const wl_protocol_logger_message *message){
            static_cast<NativeKeyboardRelay *>(data)->message(direction,message);
        },this);
    }
    ~NativeKeyboardRelay(){
        if(m_logger)wl_protocol_logger_destroy(m_logger);
        while(!m_clients.isEmpty()){auto it=m_clients.begin();auto *value=it.value();m_clients.erase(it);delete value;}
    }
    quint64 relayedEvents()const{return m_events;}
};
#endif
class NativeRenderControl final : public QQuickRenderControl {
public:
    explicit NativeRenderControl(NativeHostView *host):m_host(host){}
    QWindow *renderWindow(QPoint *offset) override {
        if(offset)*offset=m_host?m_host->mapToScene(QPointF(0,-m_host->topInset())).toPoint():QPoint();
        return m_host?m_host->window():nullptr;
    }
private:
    QPointer<NativeHostView> m_host;
};
}

// This renderer stays on the server's GUI thread. Plasma's scene graph gets
// only immutable CPU images, never Wayland resources or buffer references.
struct NativeHostView::Private {
    NativeHostView *q;
    // A nested delivery agent must not share the outer scene's active grabs.
    QPointingDevice pointer{QStringLiteral("Island embedded pointer"),qintptr(this),QInputDevice::DeviceType::Mouse,QPointingDevice::PointerType::Generic,QInputDevice::Capability::Position|QInputDevice::Capability::Scroll|QInputDevice::Capability::Hover,1,8};
    QPointer<NativeAppSession> session;
    std::unique_ptr<QOpenGLContext> context;
    std::unique_ptr<QOffscreenSurface> surface;
    std::unique_ptr<QQuickRenderControl> control;
    std::unique_ptr<QQuickWindow> window;
    std::unique_ptr<QQmlEngine> engine;
    QPointer<QQuickItem> root;
    QPointer<QObject> compositor;
#if ISLAND_NATIVE_TELEGRAM_ENABLED
    std::unique_ptr<NativeKeyboardRelay> keyboardRelay;
#endif
    std::unique_ptr<QOpenGLFramebufferObject> fbo;
    QTimer timer, resizeTimer, releaseTargetTimer;
    QMetaObject::Connection outerVisibility;
    QPointer<QQuickWindow> observedWindow;
    quint64 outerKeyPresses=0,receivedKeyPresses=0,receivedKeyReleases=0,forwardedKeyPresses=0,forwardedKeyReleases=0;
    bool lastHadNativeScan=false;
    bool hasMouseSnapshot=false,mouseOuterActive=false,mouseOuterActiveAfterForward=false,mouseViewFocus=false,mouseInnerFocus=false;
    bool lastOuterKeyTargetWasView=false,lastForwardInnerHadFocus=false;
    QMutex mutex;
    QImage image;
    qint64 textureFrame=0; // Only accessed from updatePaintNode.
    bool dirty=false,inFrame=false,closing=false;
    explicit Private(NativeHostView *owner):q(owner){
        timer.setSingleShot(true);
        QObject::connect(&timer,&QTimer::timeout,q,[this]{render();});
        resizeTimer.setSingleShot(true);
        resizeTimer.setInterval(70);
        QObject::connect(&resizeTimer,&QTimer::timeout,q,[this]{resize();});
        releaseTargetTimer.setSingleShot(true);
        releaseTargetTimer.setInterval(2000);
        QObject::connect(&releaseTargetTimer,&QTimer::timeout,q,[this]{
            if(visible() || !fbo || !context->makeCurrent(surface.get()))return;
            window->setRenderTarget({});
            fbo.reset();
            context->doneCurrent();
        });
    }
    QElapsedTimer lastFrame;
    bool visible()const{return q->isVisible() && q->window() && q->window()->isVisible();}
    void observeOuter(QQuickWindow *target){
        if(observedWindow)observedWindow->removeEventFilter(q);
        QObject::disconnect(outerVisibility);observedWindow=target;
        if(target){
            target->installEventFilter(q);
            outerVisibility=QObject::connect(target,&QWindow::visibleChanged,q,[this]{syncVisibility();});
        }
        syncVisibility();
    }
    void schedule(){dirty=true;if(!closing && visible() && control && !inFrame && !timer.isActive())
            timer.start(lastFrame.isValid()?int(std::max<qint64>(0,33-lastFrame.elapsed())):0);}
    QSize size()const{
        const qreal w=std::max(1.0,q->width()),h=std::max(1.0,q->height()+q->topInset());const qreal scale=std::min({1.0,2048.0/w,1536.0/h});
        return {std::max(1,qRound(w*scale)),std::max(1,qRound(h*scale))};
    }
    void resize(){
        if(!window)return;
        const auto s=size();
        if(window->size()==s && root && root->size()==QSizeF(s))return;
        window->setGeometry(0,0,s.width(),s.height());
        if(root)root->setSize(s);
        schedule();
    }
    void syncVisibility(){
        if(!control || closing)return;
        if(visible()){
            releaseTargetTimer.stop();
            resize();
            if(dirty)schedule();
            q->update(); // Reuse the last image when the nested scene is unchanged.
        }else{
            timer.stop();
            resizeTimer.stop();
            if(fbo && !releaseTargetTimer.isActive())releaseTargetTimer.start();
        }
    }
    bool initialize(){
        if(control)return true;
        if(!q->window() || q->window()->rendererInterface()->graphicsApi()!=QSGRendererInterface::OpenGL){emit q->hostError("Embedded views need the OpenGL renderer.");return false;}
        context=std::make_unique<QOpenGLContext>();context->setFormat(q->window()->requestedFormat());
        if(!context->create()){shutdown();emit q->hostError("Cannot create the embedded-view graphics context.");return false;}
        surface=std::make_unique<QOffscreenSurface>();surface->setFormat(context->format());surface->create();
        if(!surface->isValid() || !context->makeCurrent(surface.get())){shutdown();emit q->hostError("Cannot initialize the embedded-view render surface.");return false;}
        // Qt admits active focus in an offscreen Quick scene only when the
        // render control identifies the real focused window. Synthetic FocusIn
        // alone cannot activate a dynamically clicked native client.
        control=std::make_unique<NativeRenderControl>(q);window=std::make_unique<QQuickWindow>(control.get());window->setColor(Qt::transparent);
        window->setGraphicsDevice(QQuickGraphicsDevice::fromOpenGLContext(context.get()));
        if(!control->initialize()){shutdown();emit q->hostError("Cannot initialize the embedded-view renderer.");return false;}
        engine=std::make_unique<QQmlEngine>();QQmlComponent component(engine.get(),q->m_source);
        if(!component.isReady()){const auto error=component.errorString();shutdown();emit q->hostError("Cannot load the embedded Wayland scene: "+error);return false;}
        auto *object=component.beginCreate(engine->rootContext());root=qobject_cast<QQuickItem *>(object);
        if(!root){delete object;shutdown();emit q->hostError("The embedded scene is invalid.");return false;}
        component.setInitialProperties(root,{{"session",QVariant::fromValue(session.data())}});root->setParentItem(window->contentItem());resize();component.completeCreate();
        compositor=qvariant_cast<QObject *>(root->property("compositor"));
        if(component.isError() || !compositor){shutdown();emit q->hostError("The embedded Wayland server could not be created.");return false;}
#if ISLAND_NATIVE_TELEGRAM_ENABLED
        if(auto *server=qobject_cast<QWaylandCompositor *>(compositor.data()))keyboardRelay=std::make_unique<NativeKeyboardRelay>(server);
#endif
        QQmlEngine::setObjectOwnership(compositor,QQmlEngine::CppOwnership);compositor->setParent(nullptr);
        session->setHostCompositor(compositor);
        QObject::connect(control.get(),&QQuickRenderControl::renderRequested,q,[this]{schedule();});
        QObject::connect(control.get(),&QQuickRenderControl::sceneChanged,q,[this]{schedule();});
        QObject::connect(root,SIGNAL(activationRequested()),q,SIGNAL(activationRequested()));
        context->doneCurrent();emit q->initializedChanged();schedule();return true;
    }
    void render(){
        Q_ASSERT(QThread::currentThread()==q->thread());
        if(closing || !control || !visible())return;
        if(!context->makeCurrent(surface.get())){emit q->hostError("The embedded-view graphics context is unavailable.");return;}
        inFrame=true;dirty=false;lastFrame.start();const auto s=window->size();
        if(!fbo || fbo->size()!=s){
            // Only its color texture is supplied to Qt Quick. The nested
            // renderer manages its own depth/stencil buffer.
            fbo=std::make_unique<QOpenGLFramebufferObject>(s);
            if(!fbo->isValid()){inFrame=false;context->doneCurrent();emit q->hostError("Cannot allocate the embedded-view frame.");return;}
            window->setRenderTarget(QQuickRenderTarget::fromOpenGLTexture(fbo->texture(),s));
        }
        control->polishItems();
        if(session && root)session->constrainPopups(root,inset());
        control->beginFrame();control->sync();control->render();control->endFrame();
        auto frame=fbo->toImage();{QMutexLocker lock(&mutex);image=std::move(frame);}
        context->doneCurrent();inFrame=false;q->update();emit q->frameReady();if(dirty)schedule();
    }
    static void providers(QQuickItem *item,QList<QPointer<QObject>> &list){if(item->isTextureProvider())if(auto *p=item->textureProvider())list.append(p);for(auto *child:item->childItems())providers(child,list);}
    void shutdown(){
        if(closing)return;closing=true;timer.stop();resizeTimer.stop();releaseTargetTimer.stop();
        if(session){
            // Protocol resources can die before their Qt wrappers. Once host
            // teardown starts, stop the owned process without dispatching xdg events.
            session->setHostCompositor(nullptr);
            session->stop();
        }
#if ISLAND_NATIVE_TELEGRAM_ENABLED
        keyboardRelay.reset();
#endif
        const bool current=context && surface && context->makeCurrent(surface.get());
        QList<QPointer<QObject>> retired;if(root)providers(root,retired);
        if(root){root->setParentItem(nullptr);delete root.data();}
        if(control && current)control->invalidate();
        // Drain these providers while the server/resources are still alive.
        for(const auto &p:retired)if(p && p->thread()==QThread::currentThread())QCoreApplication::sendPostedEvents(p,QEvent::DeferredDelete);
#if ISLAND_NATIVE_TELEGRAM_ENABLED
        // A surface already removed from the scene may still have a pending
        // texture-provider deletion. Disconnect this host's clients while Qt's
        // buffer manager can still notify those references that wl_buffer is gone.
        if(auto *server=qobject_cast<QWaylandCompositor *>(compositor.data()); server && server->display())
            wl_display_destroy_clients(server->display());
#endif
        if(compositor)delete compositor.data();
        fbo.reset();window.reset();control.reset();engine.reset();if(current)context->doneCurrent();surface.reset();context.reset();
        {QMutexLocker lock(&mutex);image={};}
        dirty=false;lastFrame.invalidate();closing=false;
    }
    qreal inset()const{return window?q->topInset()*window->height()/std::max(1.0,q->height()+q->topInset()):0;}
    QPointF point(QPointF p)const{return window?QPointF(p.x()*window->width()/std::max(1.0,q->width()),inset()+p.y()*(window->height()-inset())/std::max(1.0,q->height())):p;}
    void focusShellForPress(const QPointF &position){
#if ISLAND_NATIVE_TELEGRAM_ENABLED
        auto *hit=window->contentItem();QPointF local=position;
        while(auto *child=hit->childAt(local.x(),local.y())){local=child->mapFromItem(hit,local);hit=child;}
        QList<QWaylandQuickItem *> subsurfaces;
        for(auto *item=hit;item;item=item->parentItem()){
            if(auto *shell=qobject_cast<QWaylandQuickShellSurfaceItem *>(item)){
                // Browser render buffers are wl_subsurfaces, not application
                // windows. Keep their pointer input, but send keyboard focus
                // to the nearest Xdg shell surface (including real popups).
                for(auto *subsurface:subsurfaces)subsurface->setFocusOnClick(false);
                QMetaObject::invokeMethod(shell,"takeFocus",Qt::DirectConnection);
                return;
            }
            if(auto *surface=qobject_cast<QWaylandQuickItem *>(item))subsurfaces.append(surface);
        }
#else
        Q_UNUSED(position);
#endif
    }
    void mouse(QMouseEvent *event){if(!window)return;const auto p=point(event->position());if(event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonDblClick)focusShellForPress(p);QMouseEvent copy(event->type(),p,p,window->mapToGlobal(p),event->button(),event->buttons(),event->modifiers(),&pointer);copy.setTimestamp(event->timestamp());QCoreApplication::sendEvent(window.get(),&copy);event->accept();}
    void key(QKeyEvent *event){if(!window)return;if(event->type()==QEvent::KeyPress)++forwardedKeyPresses;else if(event->type()==QEvent::KeyRelease)++forwardedKeyReleases;QKeyEvent copy(event->type(),event->key(),event->modifiers(),event->nativeScanCode(),event->nativeVirtualKey(),event->nativeModifiers(),event->text(),event->isAutoRepeat(),event->count());copy.setTimestamp(event->timestamp());QCoreApplication::sendEvent(window.get(),&copy);lastForwardInnerHadFocus=window->activeFocusItem();event->accept();}
};
NativeHostView::NativeHostView(QQuickItem *parent):QQuickItem(parent),d(std::make_unique<Private>(this)){
    setAcceptedMouseButtons(Qt::AllButtons);setAcceptHoverEvents(true);setActiveFocusOnTab(true);setFlag(ItemAcceptsInputMethod,true);setClip(true);setFlag(ItemHasContents,true);
    connect(this,&QQuickItem::visibleChanged,this,[this]{d->syncVisibility();});
    connect(this,&QQuickItem::windowChanged,this,[this](QQuickWindow *window){d->observeOuter(window);});
    d->observeOuter(window());
}
NativeHostView::~NativeHostView(){disconnect(this,nullptr,this,nullptr);d->observeOuter(nullptr);d->shutdown();}
QObject *NativeHostView::session()const{return d->session;}
void NativeHostView::setSession(QObject *value){auto *session=qobject_cast<NativeAppSession *>(value);if(d->session==session)return;d->shutdown();d->session=session;emit sessionChanged();}
bool NativeHostView::initialized()const{return bool(d->control);}
QSize NativeHostView::frameSize()const{QMutexLocker lock(&d->mutex);return d->image.size();}
bool NativeHostView::start(){Q_ASSERT(QThread::currentThread()==thread());if(!d->session || !d->initialize())return false;return d->session->start();}
void NativeHostView::fit(){d->resize();if(d->root)QMetaObject::invokeMethod(d->root,"fit");}
void NativeHostView::focusClient(){
    if(!isVisible() || !d->root)return;
    emit activationRequested();
    forceActiveFocus(Qt::TabFocusReason);
    QMetaObject::invokeMethod(d->root,"focusClient");
}
QVariantMap NativeHostView::inputDiagnostics()const{
    bool seatFocus=false,shellFocus=false;
    quint64 relayed=0;
#if ISLAND_NATIVE_TELEGRAM_ENABLED
    if(d->keyboardRelay)relayed=d->keyboardRelay->relayedEvents();
    auto *server=qobject_cast<QWaylandCompositor *>(d->compositor.data());
    auto *seat=server?server->defaultSeat():nullptr;auto *surface=seat?seat->keyboardFocus():nullptr;seatFocus=surface;
    if(surface && d->root){
        const auto visit=[&](auto &&self,QQuickItem *item)->bool{
            if(auto *shell=qobject_cast<QWaylandQuickShellSurfaceItem *>(item);shell && shell->surface()==surface)return true;
            for(auto *child:item->childItems())if(self(self,child))return true;
            return false;
        };shellFocus=visit(visit,d->root);
    }
#endif
    // This is deliberately an on-demand snapshot of counts and booleans.
    // Never retain or expose text, key values, scan codes or clipboard data.
    return {{"viewVisible",isVisible()},{"outerWindowActive",window() && window()->isActive()},
        {"viewActiveFocus",hasActiveFocus()},{"innerActiveFocus",d->window && d->window->activeFocusItem()},
        {"seatHasFocus",seatFocus},{"seatFocusIsShellRoot",shellFocus},
        {"keyboardEventsRelayed",QVariant::fromValue(relayed)},
        {"outerWindowKeyPresses",QVariant::fromValue(d->outerKeyPresses)},
        {"receivedKeyPresses",QVariant::fromValue(d->receivedKeyPresses)},
        {"receivedKeyReleases",QVariant::fromValue(d->receivedKeyReleases)},
        {"forwardedKeyPresses",QVariant::fromValue(d->forwardedKeyPresses)},
        {"forwardedKeyReleases",QVariant::fromValue(d->forwardedKeyReleases)},
        {"lastHadNativeScanCode",d->lastHadNativeScan},{"hasMousePressSnapshot",d->hasMouseSnapshot},
        {"mousePressOuterActive",d->mouseOuterActive},{"mousePressOuterActiveAfterForward",d->mouseOuterActiveAfterForward},
        {"mousePressViewFocus",d->mouseViewFocus},{"mousePressInnerFocus",d->mouseInnerFocus},
        {"lastOuterKeyTargetWasView",d->lastOuterKeyTargetWasView},{"lastForwardInnerHadFocus",d->lastForwardInnerHadFocus}};
}
void NativeHostView::geometryChange(const QRectF &a,const QRectF &b){
    QQuickItem::geometryChange(a,b);
    if(a.size()==b.size())return;
    // Let the scene graph scale the last frame while the panel is moving.
    // Configure the nested client and allocate its buffer at the settled size.
    if(d->window && isVisible())d->resizeTimer.start();
    update();
}
void NativeHostView::setTopInset(int value){value=std::clamp(value,0,64);if(m_topInset==value)return;m_topInset=value;if(d->visible())d->resize();update();emit topInsetChanged();}
QSGNode *NativeHostView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *){
    QImage frame;
    {QMutexLocker lock(&d->mutex);frame=d->image;}
    if(frame.isNull()){delete old;return nullptr;}
    // Wayland objects stay on the GUI thread. Only the immutable readback
    // crosses into the outer window's render thread.
    auto *node=static_cast<QSGImageNode *>(old);
    if(!node){
        node=window()->createImageNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
    }
    if(!old || d->textureFrame!=frame.cacheKey()){
        auto *texture=window()->createTextureFromImage(frame);
        if(!texture){delete node;return nullptr;}
        node->setTexture(texture);
        d->textureFrame=frame.cacheKey();
    }
    const qreal inset=topInset()*frame.height()/std::max(1.0,height()+topInset());
    node->setSourceRect(QRectF(0,inset,frame.width(),frame.height()-inset));
    node->setRect(boundingRect());
    return node;
}
bool NativeHostView::event(QEvent *e){if(e->type()==QEvent::ShortcutOverride && hasActiveFocus()){e->accept();return true;}return QQuickItem::event(e);}
bool NativeHostView::eventFilter(QObject *object,QEvent *event){if(object==d->observedWindow && d->visible() && event->type()==QEvent::KeyPress){++d->outerKeyPresses;auto *focus=d->observedWindow->activeFocusItem();d->lastOuterKeyTargetWasView=focus && (focus==this || isAncestorOf(focus));}return false;}
void NativeHostView::mousePressEvent(QMouseEvent *e){
    d->hasMouseSnapshot=true;d->mouseOuterActive=window() && window()->isActive();
    forceActiveFocus(Qt::MouseFocusReason);emit activationRequested();if(d->window){QFocusEvent focus(QEvent::FocusIn,Qt::MouseFocusReason);QCoreApplication::sendEvent(d->window.get(),&focus);}d->mouse(e);
    d->mouseOuterActiveAfterForward=window() && window()->isActive();d->mouseViewFocus=hasActiveFocus();d->mouseInnerFocus=d->window && d->window->activeFocusItem();
}
void NativeHostView::mouseMoveEvent(QMouseEvent *e){d->mouse(e);}
void NativeHostView::mouseReleaseEvent(QMouseEvent *e){d->mouse(e);}
void NativeHostView::mouseDoubleClickEvent(QMouseEvent *e){d->mouse(e);}
void NativeHostView::hoverMoveEvent(QHoverEvent *e){if(!d->window)return;const auto p=d->point(e->position());QMouseEvent copy(QEvent::MouseMove,p,p,d->window->mapToGlobal(p),Qt::NoButton,Qt::NoButton,e->modifiers(),&d->pointer);QCoreApplication::sendEvent(d->window.get(),&copy);}
void NativeHostView::wheelEvent(QWheelEvent *e){if(!d->window)return;const auto point=d->point(e->position());QWheelEvent copy(point,d->window->mapToGlobal(point),e->pixelDelta(),e->angleDelta(),e->buttons(),e->modifiers(),e->phase(),e->inverted(),e->source(),&d->pointer);copy.setTimestamp(e->timestamp());QCoreApplication::sendEvent(d->window.get(),&copy);e->accept();}
void NativeHostView::keyPressEvent(QKeyEvent *e){++d->receivedKeyPresses;d->lastHadNativeScan=e->nativeScanCode()!=0;d->key(e);}
void NativeHostView::keyReleaseEvent(QKeyEvent *e){++d->receivedKeyReleases;d->key(e);}
void NativeHostView::focusInEvent(QFocusEvent *e){QQuickItem::focusInEvent(e);if(d->window){QFocusEvent copy(QEvent::FocusIn,e->reason());QCoreApplication::sendEvent(d->window.get(),&copy);}}
void NativeHostView::focusOutEvent(QFocusEvent *e){if(d->window){QFocusEvent copy(QEvent::FocusOut,e->reason());QCoreApplication::sendEvent(d->window.get(),&copy);}QQuickItem::focusOutEvent(e);}
void NativeHostView::inputMethodEvent(QInputMethodEvent *e){if(d->window)QCoreApplication::sendEvent(d->window.get(),e);}
QVariant NativeHostView::inputMethodQuery(Qt::InputMethodQuery query)const{
    if(!d->window || !d->window->activeFocusItem())return QQuickItem::inputMethodQuery(query);
    auto result=d->window->activeFocusItem()->inputMethodQuery(query);
    if(query==Qt::ImCursorRectangle && result.canConvert<QRectF>()){
        const auto rect=result.toRectF();const double sx=width()/std::max(1,d->window->width()),sy=height()/std::max(1.,d->window->height()-d->inset());
        return QRectF(rect.x()*sx,(rect.y()-d->inset())*sy,rect.width()*sx,rect.height()*sy);
    }return result;
}
