#pragma once
#include <QPointer>
#include <QQuickItem>

// Observe window events before child controls dispatch them. Never grab input.
class PointerPresence : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(bool containsPointer READ containsPointer NOTIFY containsPointerChanged)
public:
    explicit PointerPresence(QQuickItem *parent=nullptr);
    ~PointerPresence() override;
    bool containsPointer() const {return m_inside;}
signals:
    void containsPointerChanged();
protected:
    bool eventFilter(QObject *object,QEvent *event) override;
private:
    void observe(QQuickWindow *window);
    void updatePresence();
    QPointer<QQuickWindow> m_window;
    QPointF m_position;
    bool m_known=false,m_inside=false;
};
void registerPointerTypes();
