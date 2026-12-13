// Host an X11 application on a rootful Xwayland connected to Island's private
// compositor. Its display is allocated by Xwayland and requires a fresh cookie.
#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QSocketNotifier>
#include <QTemporaryFile>
#include <QTimer>
#include <xcb/xcb.h>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <unistd.h>

namespace {
using Connection = std::unique_ptr<xcb_connection_t,decltype(&xcb_disconnect)>;
xcb_atom_t atom(xcb_connection_t *c,const QByteArray &name){
    auto *reply=xcb_intern_atom_reply(c,xcb_intern_atom(c,0,name.size(),name.constData()),nullptr);
    const auto result=reply?reply->atom:xcb_atom_t(XCB_NONE);
    free(reply);
    return result;
}

class WindowManager {
public:
    explicit WindowManager(xcb_connection_t *c):connection(c){
        auto it=xcb_setup_roots_iterator(xcb_get_setup(c));
        screen=it.data;
        width=screen->width_in_pixels;
        height=screen->height_in_pixels;
    }
    bool start(){
        uint32_t mask=XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_STRUCTURE_NOTIFY;
        auto cookie=xcb_change_window_attributes_checked(connection,screen->root,XCB_CW_EVENT_MASK,&mask);
        auto *error=xcb_request_check(connection,cookie);
        if(error){free(error);return false;}
        return true;
    }
    void events(){
        while(auto *event=xcb_poll_for_event(connection)){
            switch(event->response_type & 0x7f){
            case XCB_MAP_REQUEST:{
                const auto w=reinterpret_cast<xcb_map_request_event_t *>(event)->window;
                auto *transient=xcb_get_property_reply(connection,xcb_get_property(connection,0,w,XCB_ATOM_WM_TRANSIENT_FOR,XCB_ATOM_WINDOW,0,1),nullptr);
                const bool dialog=transient && xcb_get_property_value_length(transient)>0;
                free(transient);
                if(!dialog){maximized.insert(w);fit(w);}
                xcb_map_window(connection,w);
                xcb_set_input_focus(connection,XCB_INPUT_FOCUS_PARENT,w,XCB_CURRENT_TIME);
                if(!mapped){mapped=true;std::puts("DI_APP_MAPPED");std::fflush(stdout);}
                break;
            }
            case XCB_CONFIGURE_NOTIFY:{
                auto *e=reinterpret_cast<xcb_configure_notify_event_t *>(event);
                if(e->window==screen->root && (width!=e->width || height!=e->height)){
                    width=e->width;height=e->height;for(auto w:maximized)fit(w);
                }
                break;
            }
            case XCB_CONFIGURE_REQUEST:{
                auto *e=reinterpret_cast<xcb_configure_request_event_t *>(event);
                if(maximized.contains(e->window)){fit(e->window);break;}
                // Values in an XCB configure request follow ascending mask bits.
                uint32_t all[]{uint32_t(e->x),uint32_t(e->y),e->width,e->height,e->border_width,e->sibling,e->stack_mode};
                uint32_t values[7];int count=0;
                for(int bit=0;bit<7;++bit)if(e->value_mask&(1<<bit))values[count++]=all[bit];
                xcb_configure_window(connection,e->window,e->value_mask,values);
                break;
            }
            case XCB_DESTROY_NOTIFY:maximized.remove(reinterpret_cast<xcb_destroy_notify_event_t *>(event)->window);break;
            }
            free(event);
        }
        xcb_flush(connection);
    }
    void close(){
        const auto protocols=atom(connection,"WM_PROTOCOLS"),del=atom(connection,"WM_DELETE_WINDOW");
        for(auto w:maximized){
            xcb_client_message_event_t event{};
            event.response_type=XCB_CLIENT_MESSAGE;event.format=32;event.window=w;event.type=protocols;
            event.data.data32[0]=del;event.data.data32[1]=XCB_CURRENT_TIME;
            xcb_send_event(connection,0,w,0,reinterpret_cast<char *>(&event));
        }
        xcb_flush(connection);
    }
private:
    void fit(xcb_window_t w){
        uint32_t values[]{0,0,width,height,0};
        xcb_configure_window(connection,w,XCB_CONFIG_WINDOW_X|XCB_CONFIG_WINDOW_Y|XCB_CONFIG_WINDOW_WIDTH|
                             XCB_CONFIG_WINDOW_HEIGHT|XCB_CONFIG_WINDOW_BORDER_WIDTH,values);
    }
    xcb_connection_t *connection;
    xcb_screen_t *screen;
    uint32_t width,height;
    QSet<xcb_window_t> maximized;
    bool mapped=false;
};

void field(QDataStream &out,const QByteArray &bytes){
    out<<quint16(bytes.size());
    out.writeRawData(bytes.constData(),bytes.size());
}
}

int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    const auto args=app.arguments();
    if(args.size()<2 || !QRegularExpression("^wayland-di-app-[0-9a-f]{16}$").match(qEnvironmentVariable("WAYLAND_DISPLAY")).hasMatch())return 1;
    QTemporaryFile auth;
    if(!auth.open())return 1;
    QByteArray cookie(16,Qt::Uninitialized);
    for(auto &byte:cookie)byte=char(QRandomGenerator::system()->generate() & 0xff);
    QDataStream out(&auth);
    out<<quint16(65535); // FamilyWild, for the display number assigned by -displayfd.
    field(out,{});field(out,{});field(out,"MIT-MAGIC-COOKIE-1");field(out,cookie);
    if(out.status()!=QDataStream::Ok || !auth.flush())return 1;
    // The inode disappears even if the whole process group is stopped abruptly.
    const auto authFile=QString("/proc/%1/fd/%2").arg(QCoreApplication::applicationPid()).arg(auth.handle());
    if(::unlink(QFile::encodeName(auth.fileName()).constData())!=0)return 1;
    QProcess server;
    server.start(QStringLiteral(ISLAND_XWAYLAND),{"-displayfd","1","-auth",authFile,"-nolisten","tcp","-noreset","-fullscreen","-shm"});
    if(!server.waitForReadyRead(8000))return 1;
    const auto number=QString::fromLatin1(server.readLine(32).trimmed());
    if(!QRegularExpression("^[0-9]{1,5}$").match(number).hasMatch())return 1;
    const auto display=":"+number;
    xcb_auth_info_t authInfo{};
    QByteArray protocol("MIT-MAGIC-COOKIE-1");
    authInfo.name=protocol.data();authInfo.namelen=protocol.size();
    authInfo.data=cookie.data();authInfo.datalen=cookie.size();
    Connection connection(xcb_connect_to_display_with_auth_info(display.toLatin1().constData(),&authInfo,nullptr),xcb_disconnect);
    if(xcb_connection_has_error(connection.get()))return 1;
    WindowManager wm(connection.get());
    if(!wm.start())return 1;
    QSocketNotifier events(xcb_get_file_descriptor(connection.get()),QSocketNotifier::Read);
    QObject::connect(&events,&QSocketNotifier::activated,&app,[&]{wm.events();if(xcb_connection_has_error(connection.get()))app.exit(1);});
    QSocketNotifier input(STDIN_FILENO,QSocketNotifier::Read);
    QObject::connect(&input,&QSocketNotifier::activated,&app,[&]{char bytes[64];if(::read(STDIN_FILENO,bytes,sizeof(bytes))<=0)input.setEnabled(false);wm.close();});
    QProcess client;
    auto env=QProcessEnvironment::systemEnvironment();
    env.remove("WAYLAND_DISPLAY");env.remove("WAYLAND_SOCKET");
    env.insert("XDG_SESSION_TYPE","x11");env.insert("DISPLAY",display);env.insert("XAUTHORITY",authFile);
    env.insert("QT_QPA_PLATFORM","xcb");env.insert("GDK_BACKEND","x11");env.insert("SDL_VIDEODRIVER","x11");
    env.insert("MOZ_ENABLE_WAYLAND","0");env.insert("ELECTRON_OZONE_PLATFORM_HINT","x11");
    client.setProcessEnvironment(env);
    client.setStandardOutputFile(QProcess::nullDevice());client.setStandardErrorFile(QProcess::nullDevice());
    QObject::connect(&client,&QProcess::finished,&app,[&](int code){app.exit(code);});
    QObject::connect(&server,&QProcess::finished,&app,[&]{app.exit(1);});
    client.start(args[1],args.mid(2));
    if(!client.waitForStarted(4000))return 1;
    const int result=app.exec();
    if(client.state()!=QProcess::NotRunning){client.terminate();if(!client.waitForFinished(300)){client.kill();client.waitForFinished(200);}}
    server.terminate();if(!server.waitForFinished(500)){server.kill();server.waitForFinished(200);}
    return result;
}
