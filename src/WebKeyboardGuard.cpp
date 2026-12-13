#include "WebKeyboardGuard.h"
#include <QCoreApplication>
#include <QKeyEvent>
#include <QQuickWindow>

WebKeyboardGuard::WebKeyboardGuard(QQuickItem *parent):QQuickItem(parent){setAcceptedMouseButtons(Qt::NoButton);connect(this,&QQuickItem::windowChanged,this,&WebKeyboardGuard::observe);if(window())observe(window());}
WebKeyboardGuard::~WebKeyboardGuard(){disconnect(this,nullptr,this,nullptr);if(m_window)m_window->removeEventFilter(this);}
void WebKeyboardGuard::observe(QQuickWindow *window){if(m_window)m_window->removeEventFilter(this);m_window=window;if(m_window)m_window->installEventFilter(this);}
void WebKeyboardGuard::setTarget(QQuickItem *target){if(m_target==target)return;m_target=target;emit targetChanged();}
bool WebKeyboardGuard::eventFilter(QObject *object,QEvent *event){
    if(object!=m_window || !m_target || !m_target->isVisible() || !m_target->isEnabled() || !isVisible() || !isEnabled())return false;
    if(event->type()!=QEvent::ShortcutOverride && event->type()!=QEvent::KeyPress && event->type()!=QEvent::KeyRelease)return false;
    auto *key=static_cast<QKeyEvent *>(event);
    auto *focus=m_window->activeFocusItem();if(!focus || (focus!=m_target && !m_target->isAncestorOf(focus)))return false;
    const bool control=key->modifiers().testFlag(Qt::ControlModifier) && !(key->modifiers()&(Qt::AltModifier|Qt::MetaModifier));
    if(m_clipboard && control && (key->key()==Qt::Key_V || key->key()==Qt::Key_C)){
        if(key->key()==Qt::Key_V){if(event->type()==QEvent::KeyPress)emit pasteRequested();event->accept();return true;}
        if(event->type()==QEvent::KeyPress)emit copyRequested();
    }
    if(key->key()!=Qt::Key_Backspace)return false;
    if(event->type()==QEvent::ShortcutOverride){event->accept();return true;}
    // Linux Wayland supplies XKB scan/symbol data. Preserve real hardware data,
    // with the standard Backspace symbol for IME/synthetic events that omit it.
    QKeyEvent normalized(event->type(),Qt::Key_Backspace,key->modifiers(),key->nativeScanCode()?key->nativeScanCode():22,
        key->nativeVirtualKey()?key->nativeVirtualKey():0xff08,key->nativeModifiers(),QString(QChar(8)),key->isAutoRepeat(),key->count());
    normalized.setTimestamp(key->timestamp());
    QCoreApplication::sendEvent(focus,&normalized);event->accept();return true;
}
