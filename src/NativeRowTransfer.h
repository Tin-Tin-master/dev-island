#pragma once
#include <QQuickItem>
#include <QPointer>
#include <QRegion>

// Adds only our visual transform. The native row keeps its real parent,
// original transforms, object identities, layout and popup anchors.
class NativeRowTransfer : public QQuickTransform {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *item READ item WRITE setItem NOTIFY itemChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(qreal offset READ offset WRITE setOffset NOTIFY offsetChanged)
public:
    explicit NativeRowTransfer(QObject *parent=nullptr):QQuickTransform(parent){}
    ~NativeRowTransfer() override;
    QQuickItem *item() const {return m_item;}
    bool active() const {return m_active;}
    qreal offset() const {return m_offset;}
    Q_INVOKABLE QRegion inputRegion(QRectF rect) const { return QRegion(rect.toAlignedRect()); }
    void setItem(QQuickItem *item);
    void setActive(bool active);
    void setOffset(qreal offset);
    void applyTo(QMatrix4x4 *matrix) const override;
signals:
    void itemChanged();
    void activeChanged();
    void offsetChanged();
private:
    void detach();
    void attach();
    QPointer<QQuickItem> m_item;
    bool m_active=false,m_attached=false;
    qreal m_offset=0;
};
