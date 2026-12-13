#pragma once
#include <QQuickItem>
#include <QPointer>

// Route editing Backspace to the actual focused WebEngine delegate. Never
// edit a page with JavaScript or intercept another control's keyboard input.
class WebKeyboardGuard:public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *target READ target WRITE setTarget NOTIFY targetChanged)
    Q_PROPERTY(bool bridgeClipboard MEMBER m_clipboard)
public:
    explicit WebKeyboardGuard(QQuickItem *parent=nullptr);
    ~WebKeyboardGuard() override;
    QQuickItem *target()const{return m_target;}
    void setTarget(QQuickItem *target);
signals:
    void targetChanged();
    void pasteRequested();
    void copyRequested();
protected:
    bool eventFilter(QObject *object,QEvent *event)override;
private:
    void observe(QQuickWindow *window);
    QPointer<QQuickItem> m_target;
    QPointer<QQuickWindow> m_window;
    bool m_clipboard=false;
};
