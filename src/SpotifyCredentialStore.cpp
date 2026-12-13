#include "SpotifyCredentialStore.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QTimer>

namespace {
class KWalletStore final : public QObject,public SpotifyCredentialStore,public std::enable_shared_from_this<KWalletStore> {
    enum Kind {Read,Write,Remove};
    struct Job {Kind kind;QString key;QByteArray value;Done done;};
    QDBusConnection bus=QDBusConnection::sessionBus();
    QQueue<Job> jobs;
    std::shared_ptr<KWalletStore> keepAlive;
    QString service,path;
    bool active=false;
    const QString app="Dev Island",folder="Dev Island Spotify";
    using Reply=std::function<void(QDBusMessage)>;
    void call(QString method,QVariantList args,Reply done,int timeout=3000){
        auto message=QDBusMessage::createMethodCall(service,path,"org.kde.KWallet",method);message.setArguments(args);
        auto *watcher=new QDBusPendingCallWatcher(bus.asyncCall(message,timeout),this);
        connect(watcher,&QDBusPendingCallWatcher::finished,this,[watcher,done=std::move(done)]{const auto reply=watcher->reply();watcher->deleteLater();done(reply);});
    }
    static bool ok(const QDBusMessage &reply){return reply.type()==QDBusMessage::ReplyMessage && !reply.arguments().isEmpty();}
    void finish(bool success,QByteArray value={},QString error={}){
        if(jobs.isEmpty())return;
        // A backend can disappear while the daemon is committing a password.
        // Keep the job (and its file lease) alive until the daemon replies.
        const auto alive=shared_from_this();
        auto done=std::move(jobs.head().done);jobs.dequeue();active=false;
        QPointer<KWalletStore> self(this);done(success,std::move(value),std::move(error));
        if(self){if(jobs.isEmpty())keepAlive.reset();else QTimer::singleShot(0,self,[self]{if(self)self->next();});}
    }
    void unavailable(){finish(false,{},"KWallet is locked or unavailable. This connection stays in memory; unlock KWallet and retry saving.");}
    void discover(int version){
        service=QString("org.kde.kwalletd%1").arg(version);path=QString("/modules/kwalletd%1").arg(version);
        call("networkWallet",{},[this,version](QDBusMessage reply){
            if(!ok(reply)||reply.arguments().first().toString().isEmpty()){
                if(version==6){discover(5);return;}unavailable();return;
            }
            const auto wallet=reply.arguments().first().toString();
            call("open",{wallet,QVariant::fromValue<qlonglong>(0),app},[this](QDBusMessage opened){
                if(!ok(opened)||opened.arguments().first().toInt()<0){unavailable();return;}
                const int handle=opened.arguments().first().toInt();
                call("hasFolder",{handle,folder,app},[this,handle](QDBusMessage found){
                    if(!ok(found)){unavailable();return;}
                    if(found.arguments().first().toBool()){perform(handle);return;}
                    if(jobs.head().kind!=Write){finish(true);return;}
                    call("createFolder",{handle,folder,app},[this,handle](QDBusMessage made){
                        if(!ok(made)||!made.arguments().first().toBool()){unavailable();return;}perform(handle);
                    });
                });
            },30000);
        });
    }
    void perform(int handle){
        const auto job=jobs.head();
        if(job.kind==Read){
            call("readPassword",{handle,folder,job.key,app},[this](QDBusMessage reply){if(!ok(reply)){unavailable();return;}finish(true,reply.arguments().first().toString().toUtf8());});
        }else if(job.kind==Write){
            call("writePassword",{handle,folder,job.key,QString::fromUtf8(job.value),app},[this](QDBusMessage reply){if(!ok(reply)||reply.arguments().first().toInt()!=0){unavailable();return;}finish(true);});
        }else{
            call("hasEntry",{handle,folder,job.key,app},[this,handle,job](QDBusMessage reply){
                if(!ok(reply)){unavailable();return;}if(!reply.arguments().first().toBool()){finish(true);return;}
                call("removeEntry",{handle,folder,job.key,app},[this](QDBusMessage removed){if(!ok(removed)||removed.arguments().first().toInt()!=0){unavailable();return;}finish(true);});
            });
        }
    }
    void next(){
        if(active||jobs.isEmpty())return;active=true;
        if(!bus.isConnected()){unavailable();return;}discover(6);
    }
    void queue(Job job){if(!keepAlive)keepAlive=shared_from_this();jobs.enqueue(std::move(job));QTimer::singleShot(0,this,[this]{next();});}
public:
    void read(QString key,Done done)override{queue({Read,std::move(key),{},std::move(done)});}
    void write(QString key,QByteArray value,Done done)override{queue({Write,std::move(key),std::move(value),std::move(done)});}
    void remove(QString key,Done done)override{queue({Remove,std::move(key),{},std::move(done)});}
};
}
std::shared_ptr<SpotifyCredentialStore> makeSpotifyCredentialStore(){return std::make_shared<KWalletStore>();}
