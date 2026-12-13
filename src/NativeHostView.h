#pragma once
#include <QQuickItem>
#include <QPointer>
#include <QUrl>
#include <QVariantMap>
#include <memory>
class NativeHostView:public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(int topInset READ topInset WRITE setTopInset NOTIFY topInsetChanged)
    Q_PROPERTY(QObject *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QUrl sceneSource MEMBER m_source)
    Q_PROPERTY(bool initialized READ initialized NOTIFY initializedChanged)
    Q_PROPERTY(QSize frameSize READ frameSize NOTIFY frameReady)
public:
    explicit NativeHostView(QQuickItem *parent=nullptr);
    ~NativeHostView()override;
    QObject *session()const;
    void setSession(QObject *value);
    bool initialized()const;
    QSize frameSize()const;
    int topInset()const{return m_topInset;}
    void setTopInset(int value);
    Q_INVOKABLE bool start();
    Q_INVOKABLE void fit();
    Q_INVOKABLE void focusClient();
    Q_INVOKABLE QVariantMap inputDiagnostics()const;
signals:
    void topInsetChanged();
    void sessionChanged();
    void initializedChanged();
    void frameReady();
    void activationRequested();
    void hostError(QString message);
protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &,const QRectF &)override;
    bool event(QEvent *)override;
    bool eventFilter(QObject *,QEvent *)override;
    void mousePressEvent(QMouseEvent *)override;
    void mouseMoveEvent(QMouseEvent *)override;
    void mouseReleaseEvent(QMouseEvent *)override;
    void mouseDoubleClickEvent(QMouseEvent *)override;
    void hoverMoveEvent(QHoverEvent *)override;
    void wheelEvent(QWheelEvent *)override;
    void keyPressEvent(QKeyEvent *)override;
    void keyReleaseEvent(QKeyEvent *)override;
    void focusInEvent(QFocusEvent *)override;
    void focusOutEvent(QFocusEvent *)override;
    void inputMethodEvent(QInputMethodEvent *)override;
    QVariant inputMethodQuery(Qt::InputMethodQuery)const override;
private:
    QUrl m_source;
    int m_topInset=0;
    struct Private;
    std::unique_ptr<Private> d;
};
