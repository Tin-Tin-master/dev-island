#include "CoucouMotion.h"
#include <QThread>
CoucouMotion::CoucouMotion(QObject *parent):QObject(parent){m_clock.start();}
void CoucouMotion::active(bool value){if(value==m_running)return;m_running=value;emit runningChanged();}
void CoucouMotion::setWindow(QQuickWindow *window){if(m_window==window)return;disconnect(m_frame);disconnect(m_visible);disconnect(m_destroyed);m_window=window;
    if(window){m_frame=connect(window,&QQuickWindow::afterAnimating,this,&CoucouMotion::frame);m_visible=connect(window,&QWindow::visibleChanged,this,[this](bool visible){if(!visible)jump(m_target);});m_destroyed=connect(window,&QObject::destroyed,this,[this]{jump(m_target);});}
    emit windowChanged();if(m_running){if(window&&window->isVisible())window->update();else jump(m_target);}
}
void CoucouMotion::setEnabled(bool enabled){if(enabled==m_enabled)return;m_enabled=enabled;if(!enabled)jump(m_target);emit enabledChanged();}
void CoucouMotion::jump(double value){if(!std::isfinite(value))return;m_waiting=false;m_tracked.jump(value*1000.);active(false);emit valueChanged();}
void CoucouMotion::setTarget(double value){if(!std::isfinite(value)||value==m_target)return;m_target=value;emit targetChanged();if(!m_enabled||!m_window||!m_window->isVisible()){jump(value);return;}
    const auto now=m_clock.elapsed();m_previous=now;m_waiting=value>this->value()&&m_delay>0;m_waitUntil=now+std::clamp(m_delay,0,1000);
    if(!m_waiting)start();active(true);m_window->update();
}
void CoucouMotion::start(){m_waiting=false;if(m_springOnly||m_target>value())m_tracked.springTo(m_target*1000.,std::clamp(m_response,.1,2.),std::clamp(m_damping,.3,1.5));else m_tracked.curveTowards(m_target*1000.,std::clamp(m_duration,1,2000),double(m_clock.elapsed()),m_cubicIn);}
void CoucouMotion::frame(){
    Q_ASSERT(QThread::currentThread()==thread());if(!m_running||!m_window)return;
    const auto now=m_clock.elapsed();if(m_waiting){if(now<m_waitUntil){m_window->update();return;}start();m_previous=now;}
    // Upstream substeps keep dropped frames stable. Bound a resumed/stalled GUI's catch-up work.
    const double dt=std::clamp((now-m_previous)/1000.,0.,.25);m_previous=now;m_tracked.step(dt,double(now));emit valueChanged();
    if(!m_tracked.animating()){active(false);return;}m_window->update();
}
