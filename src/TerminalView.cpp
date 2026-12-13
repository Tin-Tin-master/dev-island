#include "TerminalView.h"
#include "PointerPresence.h"
#include <QClipboard>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QQuickWindow>
#include <QWheelEvent>
#include <qqml.h>
#include <algorithm>
#include <cmath>

void registerTerminalTypes(){registerPointerTypes();qmlRegisterType<TerminalView>("DevIslandTerminalV0350",1,0,"TerminalView");}
TerminalView::TerminalView(QQuickItem *parent):QQuickPaintedItem(parent) {
    setAcceptedMouseButtons(Qt::LeftButton|Qt::RightButton);setAcceptHoverEvents(true);setActiveFocusOnTab(true);setFlag(ItemAcceptsInputMethod,true);setClip(true);
    m_font=QFontDatabase::systemFont(QFontDatabase::FixedFont);m_font.setStyleHint(QFont::Monospace);m_font.setPixelSize(14);
    QFontMetricsF metrics(m_font);m_cellWidth=metrics.horizontalAdvance('M');m_cellHeight=std::ceil(metrics.height()+1);m_ascent=metrics.ascent();
    connect(this,&QQuickItem::windowChanged,this,[this](QQuickWindow *window){
        disconnect(m_windowConnection);
        if(window)m_windowConnection=connect(window,&QWindow::activeChanged,this,[this,window]{
            if(m_focusPending && isVisible() && window->isActive()){forceActiveFocus(Qt::MouseFocusReason);m_focusPending=false;}
        });
    });
}
void TerminalView::requestInputFocus(){
    m_focusPending=true;emit activationRequested();
    if(window())window()->requestActivate();
    forceActiveFocus(Qt::MouseFocusReason);
    QTimer::singleShot(0,this,[this]{if(m_focusPending && isVisible())forceActiveFocus(Qt::MouseFocusReason);});
    QTimer::singleShot(350,this,[this]{m_focusPending=false;});
}
bool TerminalView::event(QEvent *event){
    if(event->type()==QEvent::ShortcutOverride){event->accept();return true;}
    return QQuickPaintedItem::event(event);
}
void TerminalView::setSession(QObject *value){
    auto *session=qobject_cast<TerminalSession*>(value);if(m_session==session)return;
    if(m_session)disconnect(m_session,nullptr,this,nullptr);m_session=session;m_lastHistory=session?session->historySize():0;
    if(session)connect(session,&TerminalSession::screenChanged,this,[this] {
        if(!m_session)return;const auto history=m_session->historySize();if(m_scroll>0)m_scroll=std::clamp(m_scroll+std::max(0,history-m_lastHistory),0,history);m_lastHistory=history;
        emit scrollChanged();update();
    });fit();emit sessionChanged();update();
}
void TerminalView::fit(){if(m_session && width()>20 && height()>20)m_session->resize(int(height()/m_cellHeight),int(width()/m_cellWidth));}
void TerminalView::geometryChange(const QRectF &n,const QRectF &o){QQuickPaintedItem::geometryChange(n,o);fit();}
void TerminalView::setScrollOffset(int value){m_scroll=std::clamp(value,0,m_session?m_session->historySize():0);emit scrollChanged();update();}
QPoint TerminalView::gridPoint(QPointF point) const{return {std::clamp(int(point.x()/m_cellWidth),0,m_session?m_session->columns()-1:0),std::clamp(int(point.y()/m_cellHeight),0,m_session?m_session->rows()-1:0)+(m_session?m_session->historySize():0)-m_scroll};}
void TerminalView::paint(QPainter *p){
    p->fillRect(boundingRect(),m_background);if(!m_session)return;
    const int start=std::max(0,m_session->historySize()-m_scroll);const auto cursor=m_session->cursor();
    auto a=m_anchor,b=m_end;if(a.y()>b.y() || (a.y()==b.y() && a.x()>b.x()))std::swap(a,b);
    for(int row=0;row<m_session->rows();++row)for(int col=0;col<m_session->columns();++col){
        const auto cell=m_session->cell(start+row,col);if(cell.width==0)continue;
        auto fg=VTERM_COLOR_IS_DEFAULT_FG(&cell.fg)?m_foreground:m_session->color(cell.fg);
        auto bg=VTERM_COLOR_IS_DEFAULT_BG(&cell.bg)?m_background:m_session->color(cell.bg);if(cell.attrs.reverse)std::swap(fg,bg);
        const bool selected=a.x()>=0 && (start+row>a.y() || (start+row==a.y() && col>=a.x())) && (start+row<b.y() || (start+row==b.y() && col<=b.x()));
        if(selected){bg=QColor("#426b88");fg=Qt::white;}
        QRectF rect(col*m_cellWidth,row*m_cellHeight,std::max(1,int(cell.width))*m_cellWidth,m_cellHeight);p->fillRect(rect,bg);
        QString text;for(auto ch:cell.chars){if(!ch)break;const char32_t cp=char32_t(ch);text+=QString::fromUcs4(&cp,1);}if(!text.isEmpty() && !cell.attrs.conceal){
            auto font=m_font;font.setBold(cell.attrs.bold);font.setItalic(cell.attrs.italic);font.setUnderline(cell.attrs.underline);font.setStrikeOut(cell.attrs.strike);p->setFont(font);p->setPen(fg);p->drawText(QPointF(rect.x(),rect.y()+m_ascent),text);
        }
    }
    if(m_scroll==0 && m_session->cursorVisible() && hasActiveFocus()){
        QColor cursorColor=m_foreground;cursorColor.setAlpha(100);p->fillRect(QRectF(cursor.col*m_cellWidth,cursor.row*m_cellHeight,m_cellWidth,m_cellHeight),cursorColor);
        if(!m_preedit.isEmpty()){p->setPen(m_foreground);p->setFont(m_font);p->drawText(QPointF(cursor.col*m_cellWidth,cursor.row*m_cellHeight+m_ascent),m_preedit);}
    }
}
void TerminalView::keyPressEvent(QKeyEvent *e){
    if(!m_session){e->ignore();return;}
    if((e->modifiers()&(Qt::ControlModifier|Qt::ShiftModifier))==(Qt::ControlModifier|Qt::ShiftModifier)){
        if(e->key()==Qt::Key_C){copySelection();e->accept();return;}if(e->key()==Qt::Key_V){pasteClipboard();e->accept();return;}
    }
    if((e->modifiers()&Qt::ShiftModifier) && (e->key()==Qt::Key_PageUp || e->key()==Qt::Key_PageDown)){setScrollOffset(m_scroll+(e->key()==Qt::Key_PageUp?1:-1)*std::max(1,m_session->rows()-1));e->accept();return;}
    m_anchor=m_end=QPoint(-1,-1);setScrollOffset(0);m_session->key(e->key(),e->text(),int(e->modifiers()));e->accept();
}
void TerminalView::mousePressEvent(QMouseEvent *e){requestInputFocus();if(e->button()==Qt::RightButton){pasteClipboard();e->accept();return;}m_anchor=m_end=gridPoint(e->position());update();e->accept();}
void TerminalView::mouseMoveEvent(QMouseEvent *e){if(e->buttons()&Qt::LeftButton){m_end=gridPoint(e->position());update();}e->accept();}
void TerminalView::mouseReleaseEvent(QMouseEvent *e){m_end=gridPoint(e->position());update();e->accept();}
void TerminalView::wheelEvent(QWheelEvent *e){setScrollOffset(m_scroll+(e->angleDelta().y()/120)*3);e->accept();}
void TerminalView::copySelection(){
    if(!m_session || m_anchor.x()<0)return;auto a=m_anchor,b=m_end;if(a.y()>b.y() || (a.y()==b.y() && a.x()>b.x()))std::swap(a,b);
    QString out;for(int r=a.y();r<=b.y();++r){QString line;for(int c=(r==a.y()?a.x():0);c<=(r==b.y()?b.x():m_session->columns()-1);++c){const auto v=m_session->cell(r,c);if(v.width==0)continue;for(auto ch:v.chars){if(!ch)break;const char32_t cp=char32_t(ch);line+=QString::fromUcs4(&cp,1);}if(!v.chars[0])line+=' ';}out+=line;if(r<b.y())out+='\n';}QGuiApplication::clipboard()->setText(out);
}
void TerminalView::pasteClipboard(){if(m_session){setScrollOffset(0);m_session->paste(QGuiApplication::clipboard()->text());}}
void TerminalView::inputMethodEvent(QInputMethodEvent *e){m_preedit=e->preeditString();if(m_session && !e->commitString().isEmpty())m_session->key(0,e->commitString(),0);update();e->accept();}
QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery q)const{if(q==Qt::ImEnabled)return true;if(q==Qt::ImCursorRectangle && m_session){auto c=m_session->cursor();return QRectF(c.col*m_cellWidth,c.row*m_cellHeight,m_cellWidth,m_cellHeight);}return QQuickPaintedItem::inputMethodQuery(q);}
