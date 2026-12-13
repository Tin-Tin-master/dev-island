#include "PanelTools.h"
#include <QQuickWindow>

namespace {QObject *object(QObject *value,const char *name){return value?qvariant_cast<QObject *>(value->property(name)):nullptr;}}
PanelTools::PanelTools(QObject *parent):QObject(parent){m_timer.setInterval(1000);connect(&m_timer,&QTimer::timeout,this,&PanelTools::refresh);}
void PanelTools::setActive(bool value) {
    if (value == m_active) return;
    m_active = value;
    if (value) {
        refresh();
        m_desktopActions.refresh();
    }
    if (value && m_layout) m_timer.start();
    else m_timer.stop();
    emit activeChanged();
}
void PanelTools::setLayout(QQuickItem *value){if(m_layout==value)return;if(m_layout)disconnect(m_layout,nullptr,this,nullptr);m_layout=value;if(value)connect(value,&QQuickItem::childrenChanged,this,&PanelTools::refresh);if (value && m_active) m_timer.start(); else m_timer.stop();refresh();}
void PanelTools::refresh(){
    QVariantList rows;m_targets.clear();
    if(m_layout)for(auto *item:m_layout->childItems()){
        if(!item->property("isAppletContainer").toBool())continue;
        QObject *applet=object(item,"applet"),*p=object(applet,"plasmoid");if(!p)p=object(item,"plasmoid");if(!p)p=applet;
        QString plugin=p?p->property("pluginName").toString():QString();
        if(plugin.contains("devisland") || plugin.contains("panelspacer") || plugin.contains("marginsseparator") || plugin.contains("colorizer") || plugin=="org.kde.plasma.lock_logout")continue;
        QString title=p?p->property("title").toString():QString(),icon=p?p->property("icon").toString():QString();
        if(title.isEmpty())title=plugin.section('.',-1);if(title.isEmpty())title=item->objectName();if(title.isEmpty())title="Panel widget "+QString::number(rows.size()+1);
        auto id=p?p->property("id").toString():QString();if(id.isEmpty())id=plugin+'-'+QString::number(rows.size());
        m_targets.insert(id,item);rows.append(QVariantMap{{"canActivate",p && p->metaObject()->indexOfSignal("activated()")>=0},{"id",id},{"title",title},{"plugin",plugin},{"iconName",icon}});
    }
    if(rows!=m_items){m_items=rows;emit changed();}
}
bool PanelTools::activate(const QString &id){
    auto *target=m_targets.value(id).data();if(!target || !target->isVisible() || !target->window() || !target->window()->isVisible())return false;
    QObject *applet=object(target,"applet"),*p=object(applet,"plasmoid");if(!p)p=object(target,"plasmoid");if(!p)p=applet;
    // Plasma's public Applet::activated signal is the same request used by a
    // global shortcut. Queue it after the dashboard button releases its grab.
    return p && p->metaObject()->indexOfSignal("activated()")>=0 && QMetaObject::invokeMethod(p,"activated",Qt::QueuedConnection);
}
