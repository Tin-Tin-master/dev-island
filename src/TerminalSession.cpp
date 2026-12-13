#include "TerminalSession.h"
#include <QDir>
#include <QFileInfo>
#include <QTimer>
#include <QtEndian>
#include <algorithm>

TerminalSession::TerminalSession(bool preview,QObject *parent):QObject(parent),m_helper(QStringLiteral(ISLAND_PTY_EXECUTABLE)),m_preview(preview) {
    m_term=vterm_new(m_rows,m_columns);vterm_set_utf8(m_term,1);m_screen=vterm_obtain_screen(m_term);vterm_screen_enable_altscreen(m_screen,1);
    vterm_output_set_callback(m_term,&TerminalSession::output,this);
    static const VTermScreenCallbacks callbacks={
        [](VTermRect,void *){return 1;},
        nullptr,
        [](VTermPos,VTermPos,int visible,void *p){auto *s=static_cast<TerminalSession*>(p);s->m_cursorVisible=visible;return 1;},
        [](VTermProp prop,VTermValue *value,void *p){auto *s=static_cast<TerminalSession*>(p);if(prop==VTERM_PROP_CURSORVISIBLE)s->m_cursorVisible=value->boolean;return 1;},
        nullptr,nullptr,
        [](int cols,const VTermScreenCell *cells,void *p){auto *s=static_cast<TerminalSession*>(p);s->m_history.append(QVector<VTermScreenCell>(cells,cells+cols));if(s->m_history.size()>2000)s->m_history.removeFirst();return 1;},
        [](int cols,VTermScreenCell *cells,void *p){auto *s=static_cast<TerminalSession*>(p);if(s->m_history.isEmpty())return 0;const auto line=s->m_history.takeLast();for(int i=0;i<cols;++i)cells[i]=i<line.size()?line[i]:VTermScreenCell{};return 1;},
        [](void *p){static_cast<TerminalSession*>(p)->m_history.clear();return 1;}
    };
    vterm_screen_set_callbacks(m_screen,&callbacks,this);vterm_screen_set_damage_merge(m_screen,VTERM_DAMAGE_SCROLL);vterm_screen_reset(m_screen,1);
    connect(&m_process,&QProcess::readyReadStandardOutput,this,[this]{feed(m_process.readAllStandardOutput());});
    connect(&m_process,&QProcess::readyReadStandardError,this,[this]{m_errorOutput+=QString::fromUtf8(m_process.readAllStandardError()).left(2048);m_status=m_errorOutput.left(2048);emit changed();});
    connect(&m_process,&QProcess::started,this,[this]{resize(m_rows,m_columns);m_status=m_title+" running · Ctrl+Shift+C/V to copy/paste";emit changed();});
    connect(&m_process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError){m_status=m_process.errorString();emit changed();});
    connect(&m_process,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](int code,QProcess::ExitStatus){feed(m_process.readAllStandardOutput());m_status=m_title+" exited ("+QString::number(code)+"). "+m_errorOutput.left(2048);emit changed();});
}
TerminalSession::~TerminalSession() {if(running()){m_process.closeWriteChannel();if(!m_process.waitForFinished(400)){m_process.terminate();if(!m_process.waitForFinished(400))m_process.kill();m_process.waitForFinished(200);}}vterm_free(m_term);}
bool TerminalSession::available() const {return !m_preview && QFileInfo(m_helper).isFile() && QFileInfo(m_helper).isExecutable();}
bool TerminalSession::start(QString directory,QString shell) {
    if(shell.isEmpty())shell=qEnvironmentVariable("SHELL","/bin/sh");
    return launch(std::move(directory),std::move(shell),{},true);
}
bool TerminalSession::startProgram(QString program,QStringList arguments,QString directory){return launch(std::move(directory),std::move(program),arguments,false);}
bool TerminalSession::launch(QString directory,QString executable,const QStringList &arguments,bool shell) {
    if(running())return false;m_initialized=true;
    if(!available()) {m_status=m_preview?"Terminal is disabled in preview mode.":"Terminal helper is unavailable in this build.";emit changed();return false;}
    if(directory.isEmpty())directory=QDir::homePath();if(directory=="~")directory=QDir::homePath();else if(directory.startsWith("~/"))directory=QDir::homePath()+directory.mid(1);
    if(!QDir::isAbsolutePath(directory) || !QFileInfo(directory).isDir()) {m_status="Choose an existing absolute folder.";emit changed();return false;}
    if(!QDir::isAbsolutePath(executable) || !QFileInfo(executable).isFile() || !QFileInfo(executable).isExecutable()) {m_status="The selected executable is unavailable.";emit changed();return false;}
    if(arguments.size()>128){m_status="Too many terminal arguments.";emit changed();return false;}
    ++m_serial;m_errorOutput.clear();m_directory=QDir::cleanPath(directory);m_history.clear();vterm_screen_reset(m_screen,1);emit screenChanged();
    m_title=shell?"Shell":QFileInfo(executable).fileName();
    QStringList args{shell?"--shell":"--program",executable,"--cwd",m_directory};if(!shell){args<<"--";args<<arguments;}
    m_status="Starting "+m_title+"…";m_process.start(m_helper,args);emit changed();return true;
}
void TerminalSession::frame(unsigned char type,const QByteArray &data) {
    if(m_process.state()==QProcess::NotRunning || data.size()>65536 || m_process.bytesToWrite()>1024*1024)return;
    QByteArray packet(5,0);packet[0]=char(type);qToBigEndian<quint32>(quint32(data.size()),packet.data()+1);packet+=data;m_process.write(packet);
}
void TerminalSession::output(const char *s,size_t len,void *p) {auto *session=static_cast<TerminalSession*>(p);if(session->m_collecting)session->m_generated.append(s,int(len));else session->frame(1,QByteArray(s,int(len)));}
void TerminalSession::feed(const QByteArray &bytes) {
    for(qsizetype i=0;i<bytes.size();i+=32768)vterm_input_write(m_term,bytes.constData()+i,size_t(std::min(qsizetype(32768),bytes.size()-i)));
    vterm_screen_flush_damage(m_screen);emit screenChanged();
}
void TerminalSession::resize(int rows,int columns) {
    m_rows=std::clamp(rows,2,120);m_columns=std::clamp(columns,10,300);vterm_set_size(m_term,m_rows,m_columns);
    QByteArray data(4,0);qToBigEndian<quint16>(quint16(m_rows),data.data());qToBigEndian<quint16>(quint16(m_columns),data.data()+2);frame(2,data);emit screenChanged();
}
void TerminalSession::stop() {const auto serial=m_serial;frame(3,{});QTimer::singleShot(1000,&m_process,[this,serial]{if(serial==m_serial && running())m_process.terminate();});}
void TerminalSession::paste(const QString &text) {
    if(!running())return;m_collecting=true;m_generated.clear();vterm_keyboard_start_paste(m_term);
    auto clean=text.left(65536);clean.replace(QChar(0x1b),QString());
    const auto chars=clean.toUcs4();for(auto c:chars)vterm_keyboard_unichar(m_term,c,VTERM_MOD_NONE);vterm_keyboard_end_paste(m_term);m_collecting=false;
    for(qsizetype i=0;i<m_generated.size();i+=16384)frame(1,m_generated.mid(i,16384));m_generated.clear();
}
void TerminalSession::key(int key,const QString &text,int flags) {
    if(!running())return;
    auto mod=VTermModifier(0);if(flags&Qt::ShiftModifier)mod=VTermModifier(mod|VTERM_MOD_SHIFT);if(flags&Qt::AltModifier)mod=VTermModifier(mod|VTERM_MOD_ALT);if(flags&Qt::ControlModifier)mod=VTermModifier(mod|VTERM_MOD_CTRL);
    VTermKey special=VTERM_KEY_NONE;
    switch(key) {
    case Qt::Key_Return:case Qt::Key_Enter:special=VTERM_KEY_ENTER;break;case Qt::Key_Backspace:special=VTERM_KEY_BACKSPACE;break;
    case Qt::Key_Tab:special=VTERM_KEY_TAB;break;case Qt::Key_Backtab:special=VTERM_KEY_TAB;mod=VTermModifier(mod|VTERM_MOD_SHIFT);break;
    case Qt::Key_Escape:special=VTERM_KEY_ESCAPE;break;case Qt::Key_Up:special=VTERM_KEY_UP;break;case Qt::Key_Down:special=VTERM_KEY_DOWN;break;
    case Qt::Key_Left:special=VTERM_KEY_LEFT;break;case Qt::Key_Right:special=VTERM_KEY_RIGHT;break;case Qt::Key_Home:special=VTERM_KEY_HOME;break;
    case Qt::Key_End:special=VTERM_KEY_END;break;case Qt::Key_Insert:special=VTERM_KEY_INS;break;case Qt::Key_Delete:special=VTERM_KEY_DEL;break;
    case Qt::Key_PageUp:special=VTERM_KEY_PAGEUP;break;case Qt::Key_PageDown:special=VTERM_KEY_PAGEDOWN;break;
    default:if(key>=Qt::Key_F1 && key<=Qt::Key_F35)special=VTermKey(VTERM_KEY_FUNCTION(key-Qt::Key_F1+1));break;
    }
    if(special!=VTERM_KEY_NONE)vterm_keyboard_key(m_term,special,mod);
    else if((flags&Qt::ControlModifier) && key>=Qt::Key_A && key<=Qt::Key_Z)vterm_keyboard_unichar(m_term,uint32_t('a'+key-Qt::Key_A),mod);
    else for(auto c:text.toUcs4())vterm_keyboard_unichar(m_term,c,VTermModifier(mod&~VTERM_MOD_SHIFT));
}
VTermScreenCell TerminalSession::cell(int row,int column) const {
    VTermScreenCell value{};if(row<0 || column<0)return value;
    if(row<m_history.size()){const auto &line=m_history[row];return column<line.size()?line[column]:value;}
    const auto r=row-int(m_history.size());if(r<m_rows && column<m_columns)vterm_screen_get_cell(m_screen,{r,column},&value);return value;
}
QColor TerminalSession::color(VTermColor value) const {vterm_screen_convert_color_to_rgb(m_screen,&value);return QColor(value.rgb.red,value.rgb.green,value.rgb.blue);}
VTermPos TerminalSession::cursor() const {VTermPos pos{};vterm_state_get_cursorpos(vterm_obtain_state(m_term),&pos);return pos;}
QString TerminalSession::plainText() const {
    QString output;for(int r=0;r<m_history.size()+m_rows;++r){QString line;for(int c=0;c<m_columns;++c){auto v=cell(r,c);if(v.width==0)continue;for(auto ch:v.chars){if(!ch)break;const char32_t cp=char32_t(ch);line+=QString::fromUcs4(&cp,1);}if(!v.chars[0])line+=' ';}output+=line.trimmed()+'\n';}return output;
}
