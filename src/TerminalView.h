#pragma once
#include "TerminalSession.h"
#include <QQuickPaintedItem>
#include <QPointer>
#include <QTimer>

class TerminalView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QObject *session READ sessionObject WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QColor foreground READ foreground WRITE setForeground NOTIFY colorsChanged)
    Q_PROPERTY(QColor background READ background WRITE setBackground NOTIFY colorsChanged)
    Q_PROPERTY(int scrollOffset READ scrollOffset WRITE setScrollOffset NOTIFY scrollChanged)
public:
    explicit TerminalView(QQuickItem *parent=nullptr);
    QObject *sessionObject() const {return m_session;}
    void setSession(QObject *value);
    QColor foreground() const {return m_foreground;}
    QColor background() const {return m_background;}
    void setForeground(QColor c){m_foreground=c;emit colorsChanged();update();}
    void setBackground(QColor c){m_background=c;emit colorsChanged();update();}
    int scrollOffset() const {return m_scroll;}
    void setScrollOffset(int value);
    Q_INVOKABLE void copySelection();
    Q_INVOKABLE void pasteClipboard();
    Q_INVOKABLE void requestInputFocus();
    void paint(QPainter *) override;
signals:
    void sessionChanged();void colorsChanged();void scrollChanged();
    void activationRequested();
protected:
    bool event(QEvent *) override;
    void geometryChange(const QRectF &,const QRectF &) override;
    void keyPressEvent(QKeyEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void inputMethodEvent(QInputMethodEvent *) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery) const override;
private:
    void fit();QPoint gridPoint(QPointF) const;
    QPointer<TerminalSession> m_session;
    QColor m_foreground="#e4e7ef",m_background="#11151e";
    QFont m_font;
    qreal m_cellWidth=8,m_cellHeight=18,m_ascent=14;
    int m_scroll=0,m_lastHistory=0;
    QPoint m_anchor{-1,-1},m_end{-1,-1};
    QString m_preedit;
    bool m_focusPending=false;
    QMetaObject::Connection m_windowConnection;
};
void registerTerminalTypes();
