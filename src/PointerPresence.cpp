#include "PointerPresence.h"
#include "DesktopActivity.h"
#include "CalendarAgenda.h"
#include "CoucouMotion.h"
#include "SystemMonitor.h"
#include "PanelTools.h"
#include "NativeRowTransfer.h"
#include "WheelSwipe.h"
#include "WebKeyboardGuard.h"
#include "NativeHostView.h"
#include "FolderBrowser.h"
#include <QHoverEvent>
#include <QMouseEvent>
#include <QQuickWindow>
#include <qqml.h>

void registerPointerTypes(){qmlRegisterType<CalendarAgenda>("DevIslandFeaturesV0350",1,0,"CalendarAgenda");qmlRegisterType<DesktopActivity>("DevIslandFeaturesV0350",1,0,"DesktopActivity");qmlRegisterType<SystemMonitor>("DevIslandFeaturesV0350",1,0,"SystemMonitor");qmlRegisterType<PanelTools>("DevIslandFeaturesV0350",1,0,"PanelTools");qmlRegisterType<CoucouMotion>("DevIslandFeaturesV0350",1,0,"CoucouMotion");qmlRegisterType<FolderBrowser>("DevIslandFeaturesV0350",1,0,"FolderBrowser");qmlRegisterType<NativeHostView>("DevIslandFeaturesV0350",1,0,"NativeHostView");qmlRegisterType<PointerPresence>("DevIslandFeaturesV0350",1,0,"PointerPresence");qmlRegisterType<NativeRowTransfer>("DevIslandFeaturesV0350",1,0,"NativeRowTransfer");qmlRegisterType<WheelSwipe>("DevIslandFeaturesV0350",1,0,"WheelSwipe");qmlRegisterType<WebKeyboardGuard>("DevIslandFeaturesV0350",1,0,"WebKeyboardGuard");}
PointerPresence::PointerPresence(QQuickItem *parent):QQuickItem(parent) {
    setAcceptedMouseButtons(Qt::NoButton);
    connect(this,&QQuickItem::windowChanged,this,&PointerPresence::observe);
    for(auto signal:{&QQuickItem::visibleChanged,&QQuickItem::widthChanged,&QQuickItem::heightChanged,&QQuickItem::xChanged,&QQuickItem::yChanged})
        connect(this,signal,this,&PointerPresence::updatePresence);
    if(window())observe(window());
}
PointerPresence::~PointerPresence(){if(m_window)m_window->removeEventFilter(this);}
void PointerPresence::observe(QQuickWindow *window) {
    if(m_window)m_window->removeEventFilter(this);
    m_window=window;m_known=false;
    if(m_window)m_window->installEventFilter(this);
    updatePresence();
}
void PointerPresence::updatePresence() {
    const bool inside=m_known && m_window && m_window->isVisible() && isVisible()
        && width()>0 && height()>0 && contains(mapFromScene(m_position));
    if(m_inside==inside)return;m_inside=inside;emit containsPointerChanged();
}
bool PointerPresence::eventFilter(QObject *object,QEvent *event) {
    if(object!=m_window)return false;
    switch(event->type()) {
    case QEvent::MouseMove: case QEvent::MouseButtonPress: case QEvent::MouseButtonRelease:
        m_position=static_cast<QMouseEvent*>(event)->position();m_known=true;break;
    case QEvent::HoverMove: case QEvent::HoverEnter:
        m_position=static_cast<QHoverEvent*>(event)->position();m_known=true;break;
    case QEvent::Enter:
        m_position=static_cast<QEnterEvent*>(event)->position();m_known=true;break;
    case QEvent::Leave: case QEvent::Hide:
        m_known=false;break;
    case QEvent::Resize: case QEvent::Show: break;
    default:return false;
    }
    updatePresence();return false;
}
