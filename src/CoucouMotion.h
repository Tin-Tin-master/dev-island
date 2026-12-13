#pragma once
#include "CoucouAnimation.h"
#include <QObject>
#include <QQuickWindow>
#include <QPointer>
#include <QElapsedTimer>

// Driven only by the GUI animation phase of the selected QQuickWindow.
// No steady timer, render-thread QObject mutation, native-window resize or web snapshot loop.
class CoucouMotion:public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(double target READ target WRITE setTarget NOTIFY targetChanged)
    Q_PROPERTY(double value READ value NOTIFY valueChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(double response MEMBER m_response)
    Q_PROPERTY(double damping MEMBER m_damping)
    Q_PROPERTY(int delay MEMBER m_delay)
    Q_PROPERTY(int closeDuration MEMBER m_duration)
    Q_PROPERTY(bool cubicIn MEMBER m_cubicIn)
    Q_PROPERTY(bool springOnly MEMBER m_springOnly)
public:
    explicit CoucouMotion(QObject *parent=nullptr);
    QQuickWindow *window()const{return m_window;}
    void setWindow(QQuickWindow *);
    bool enabled()const{return m_enabled;}
    void setEnabled(bool);
    double target()const{return m_target;}
    void setTarget(double);
    double value()const{return m_tracked.value()/1000.;}
    bool running()const{return m_running;}
    Q_INVOKABLE void jump(double value);
signals:
    void windowChanged();void enabledChanged();void targetChanged();void valueChanged();void runningChanged();
private:
    void start();void frame();void active(bool);
    QPointer<QQuickWindow> m_window;
    QMetaObject::Connection m_frame,m_visible,m_destroyed;
    Coucou::Tracked m_tracked;
    QElapsedTimer m_clock;
    double m_target=0,m_response=.5,m_damping=.72;
    qint64 m_previous=0,m_waitUntil=0;
    int m_delay=0,m_duration=340;
    bool m_enabled=true,m_running=false,m_waiting=false,m_cubicIn=false,m_springOnly=false;
};
