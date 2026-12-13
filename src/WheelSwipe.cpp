#include "WheelSwipe.h"
#include <QQuickWindow>
#include <QWheelEvent>
#include <cmath>

WheelSwipe::WheelSwipe(QQuickItem *parent):QQuickItem(parent) {
    setAcceptedMouseButtons(Qt::NoButton);
    m_idle.setSingleShot(true);m_idle.setInterval(220);
    connect(&m_idle,&QTimer::timeout,this,&WheelSwipe::reset);
    connect(this,&QQuickItem::windowChanged,this,&WheelSwipe::observe);
    connect(this,&QQuickItem::enabledChanged,this,[this]{if(!isEnabled())reset();});
    connect(this,&QQuickItem::visibleChanged,this,[this]{if(!isVisible())reset();});
    if(window())observe(window());
}
WheelSwipe::~WheelSwipe(){if(m_window)m_window->removeEventFilter(this);}
void WheelSwipe::observe(QQuickWindow *window) {
    if(m_window)m_window->removeEventFilter(this);
    m_window=window;reset();
    if(m_window)m_window->installEventFilter(this);
}
void WheelSwipe::reset() {
    const bool was=gesturing();m_idle.stop();m_axis=Undecided;m_total={};m_latched=false;
    if(was)emit gesturingChanged();
}
bool WheelSwipe::eventFilter(QObject *object,QEvent *event) {
    if(object!=m_window || event->type()!=QEvent::Wheel)return false;
    auto *wheel=static_cast<QWheelEvent *>(event);
    if(!isVisible() || !isEnabled() || wheel->modifiers()!=Qt::NoModifier
            || !contains(mapFromScene(wheel->position()))) {reset();return false;}
    if(wheel->phase()==Qt::ScrollBegin)reset();
    if(wheel->phase()==Qt::ScrollEnd) {
        const bool claimed=gesturing();reset();if(claimed)wheel->accept();return claimed;
    }
    m_idle.start();
    // Momentum belongs to the completed gesture and must never change another page.
    if(wheel->phase()==Qt::ScrollMomentum) {
        if(gesturing())wheel->accept();return gesturing();
    }
    const QPointF delta=wheel->pixelDelta().isNull()?QPointF(wheel->angleDelta())*0.5:QPointF(wheel->pixelDelta());
    m_total+=delta;
    if(m_axis==Undecided) {
        const auto x=std::abs(m_total.x()),y=std::abs(m_total.y());
        if(x>=12 && x>y*1.35){m_axis=Horizontal;emit gesturingChanged();}
        else if(y>=12 && y>x*1.35)m_axis=Vertical;
    }
    if(!gesturing())return false;
    wheel->accept();
    if(!m_latched && std::abs(m_total.x())>=56) {
        m_latched=true;emit swipeRequested(m_total.x()<0?1:-1);
    }
    return true;
}
