#pragma once
#include <QPointer>
#include <QQuickItem>
#include <QTimer>

// Wayland touchpads send two-finger scrolling as wheel events, not mouse drags.
// Observe before child dispatch; claim only a deliberate horizontal gesture.
class WheelSwipe : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(bool gesturing READ gesturing NOTIFY gesturingChanged)
public:
    explicit WheelSwipe(QQuickItem *parent=nullptr);
    ~WheelSwipe() override;
    bool gesturing() const {return m_axis==Horizontal;}
signals:
    void swipeRequested(int direction);
    void gesturingChanged();
protected:
    bool eventFilter(QObject *object,QEvent *event) override;
private:
    void observe(QQuickWindow *window);
    void reset();
    enum Axis {Undecided, Horizontal, Vertical};
    QPointer<QQuickWindow> m_window;
    QTimer m_idle;
    QPointF m_total;
    Axis m_axis=Undecided;
    bool m_latched=false;
};
