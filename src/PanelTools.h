#pragma once
#include <QQuickItem>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include "DesktopActions.h"
#include "QuickControls.h"

// Dashboard shortcuts to the real native applets; never reparents or removes them.
class PanelTools:public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *layout READ layout WRITE setLayout NOTIFY changed)
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QObject *desktopActions READ desktopActions CONSTANT)
    Q_PROPERTY(QObject *quickControls READ quickControls CONSTANT)
public:
    explicit PanelTools(QObject *parent=nullptr);
    QQuickItem *layout()const{return m_layout;}
    void setLayout(QQuickItem *);
    QVariantList items()const{return m_items;}
    bool active()const{return m_active;}
    void setActive(bool);
    QObject *desktopActions(){return &m_desktopActions;}
    QObject *quickControls(){return &m_quickControls;}
    Q_INVOKABLE void refresh();
    Q_INVOKABLE bool activate(const QString &id);
signals:
    void changed();
    void activeChanged();
private:
    QPointer<QQuickItem> m_layout;
    QHash<QString,QPointer<QQuickItem>> m_targets;
    QVariantList m_items;
    bool m_active = false;
    QTimer m_timer;
    DesktopActions m_desktopActions{this};
    QuickControls m_quickControls{this};
};
