#pragma once
#include <QCoreApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWheelEvent>
#include <QRegion>
#include <algorithm>

// Model PanelView's Fitts-law input policy, not its KDE implementation. Input
// in a window margin is constrained to the native containment. A plain
// QQuickWindow does not do this and missed the 0.3.2 drawer routing regression.
// Optional input-region enforcement also models PanelView::updateMask: a top
// panel's compositor input rectangle ends at panelMask's bottom edge. Painted
// content outside that region receives neither hover nor clicks on Wayland.
class PanelInputWindow : public QQuickWindow {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *inputContainment READ inputContainment WRITE setInputContainment)
    Q_PROPERTY(int redirectedEvents READ redirectedEvents)
    Q_PROPERTY(QObject *panelShell READ panelShell WRITE setPanelShell)
    Q_PROPERTY(bool enforceInputRegion MEMBER m_enforceInputRegion)
    Q_PROPERTY(int nativeMaskThickness READ nativeMaskThickness WRITE setNativeMaskThickness NOTIFY nativePanelMaskChanged)
    Q_PROPERTY(QRegion nativePanelMask READ nativePanelMask NOTIFY nativePanelMaskChanged)
    Q_PROPERTY(int rejectedPointerEvents READ rejectedPointerEvents)
public:
    explicit PanelInputWindow(QWindow *parent=nullptr) : QQuickWindow(parent) {
        connect(this,&QWindow::widthChanged,this,&PanelInputWindow::nativePanelMaskChanged);
    }
    QObject *panelShell() const { return m_panelShell; }
    void setPanelShell(QObject *shell) { m_panelShell = shell; refreshInputRegion(); }
    int nativeMaskThickness() const { return m_nativeMaskThickness; }
    void setNativeMaskThickness(int height) { m_nativeMaskThickness = height; emit nativePanelMaskChanged(); }
    QRegion nativePanelMask() const { return QRegion(0,0,width(),m_nativeMaskThickness); }
    int rejectedPointerEvents() const { return m_rejectedPointerEvents; }
    Q_INVOKABLE void refreshInputRegion() {
        QRect region(0,0,width(),height());
        if (m_panelShell) {
            const auto value = m_panelShell->property("panelMask");
            if (value.metaType() == QMetaType::fromType<QRegion>()) {
                auto mask = value.value<QRegion>();
                mask.translate(m_panelShell->property("floatingTranslucentItemOffset").toPoint());
                if (!mask.isEmpty()) region.setBottom(mask.boundingRect().bottom());
            }
        }
        m_inputRegion = region;
    }
    bool acceptsPointer(QPointF point) const { return !m_enforceInputRegion || QRectF(m_inputRegion).contains(point); }
    QQuickItem *inputContainment() const { return m_containment; }
    void setInputContainment(QQuickItem *item) { m_containment = item; }
    int redirectedEvents() const { return m_redirected; }
signals:
    void nativePanelMaskChanged();
protected:
    bool event(QEvent *event) override {
        const bool pointer = event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick;
        if (m_enforceInputRegion && pointer) {
            const auto point = static_cast<QMouseEvent *>(event)->position();
            if (!acceptsPointer(point)) {
                ++m_rejectedPointerEvents;
                QEvent leave(QEvent::Leave);
                QCoreApplication::sendEvent(this, &leave);
                m_insideRegion = false;
                return true;
            }
            if (!m_insideRegion) {
                m_insideRegion = true;
                QEnterEvent enter(point, point, mapToGlobal(point));
                QCoreApplication::sendEvent(this, &enter);
            }
        }
        if (!m_containment) return QQuickWindow::event(event);
        const auto rect = m_containment->mapRectToScene(m_containment->boundingRect());
        auto adjusted = [&](QPointF p) {
            return QPointF(std::clamp(p.x(), rect.left(), rect.right() - 1),
                           std::clamp(p.y(), rect.top(), rect.bottom() - 1));
        };
        const bool mouse = event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick;
        if (mouse) {
            auto *input = static_cast<QMouseEvent *>(event);
            const auto p = input->position();
            if (QRectF(0, 0, width(), height()).contains(p) && !rect.contains(p)) {
                ++m_redirected;
                const auto target = adjusted(p);
                QMouseEvent mapped(input->type(), target, target, QPointF(mapToGlobal(target.toPoint())),
                    input->button(), input->buttons(), input->modifiers());
                mapped.setTimestamp(input->timestamp());
                return QQuickWindow::event(&mapped);
            }
        } else if (event->type() == QEvent::Wheel) {
            auto *input = static_cast<QWheelEvent *>(event);
            if (!rect.contains(input->position())) {
                ++m_redirected;
                const auto target = adjusted(input->position());
                QWheelEvent mapped(target, QPointF(mapToGlobal(target.toPoint())), input->pixelDelta(),
                    input->angleDelta(), input->buttons(), input->modifiers(), input->phase(), input->inverted());
                return QQuickWindow::event(&mapped);
            }
        }
        return QQuickWindow::event(event);
    }
private:
    QPointer<QObject> m_panelShell;
    QRect m_inputRegion;
    bool m_enforceInputRegion = false, m_insideRegion = false;
    int m_nativeMaskThickness = 44, m_rejectedPointerEvents = 0;
    QPointer<QQuickItem> m_containment;
    int m_redirected = 0;
};
