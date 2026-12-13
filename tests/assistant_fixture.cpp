#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <iostream>
#include <string>
#include <unistd.h>
static void emitJson(QJsonObject o){auto bytes=QJsonDocument(o).toJson(QJsonDocument::Compact);const int half=bytes.size()/2;std::cout.write(bytes.constData(),half);std::cout.flush();std::cout.write(bytes.constData()+half,bytes.size()-half);std::cout<<std::endl;}
int main(int argc,char **argv){QCoreApplication app(argc,argv);auto args=app.arguments();
    if(args.contains("--model")){std::cout<<"ISLAND_SELECTED_MODEL "<<args.value(args.indexOf("--model")+1).toStdString()<<std::endl;std::string line;while(std::getline(std::cin,line)){}return 0;}
    if(args.contains("-p")){std::string text,line;while(std::getline(std::cin,line))text+=line;QFile f("claude-arguments.json");f.open(QIODevice::WriteOnly);f.write(QJsonDocument(QJsonArray::fromStringList(args)).toJson());emitJson({{"type","system"},{"subtype","init"},{"session_id","fixture-session"}});emitJson({{"type","stream_event"},{"event",QJsonObject{{"type","content_block_delta"},{"delta",QJsonObject{{"type","text_delta"},{"text","Claude answer"}}}}}});emitJson({{"type","assistant"},{"message",QJsonObject{{"content",QJsonArray{QJsonObject{{"type","text"},{"text","Claude answer"}}}}}}});emitJson({{"type","result"},{"is_error",false},{"result","Claude answer"}});return 0;}
    auto notify=[](QString method,QJsonObject params){emitJson({{"method",method},{"params",params}});};
    auto complete=[&]{notify("turn/completed",{{"threadId","thread-fixture"},{"turn",QJsonObject{{"id","turn-fixture"},{"status","completed"}}}});};
    std::string line;while(std::getline(std::cin,line)){auto o=QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();QFile f("wire.jsonl");f.open(QIODevice::WriteOnly|QIODevice::Append);f.write(QByteArray::fromStdString(line)+'\n');f.close();auto method=o["method"].toString();auto p=o["params"].toObject();auto reply=[&](QJsonObject value){emitJson({{"id",o["id"]},{"result",value}});};
        if(method=="initialize")reply({});
        else if(method=="model/list")reply({{"data",QJsonArray{QJsonObject{{"id","hidden"},{"model","hidden"},{"hidden",true}},QJsonObject{{"id","codex-account-default"},{"model","codex-account-default"},{"displayName","Account default"},{"isDefault",true}}}},{"nextCursor",QJsonValue()}});
        else if(method=="thread/start"){if(p["model"]!="codex-account-default"||p["sandbox"]!="read-only"){emitJson({{"id",o["id"]},{"error",QJsonObject{{"message","Wrong model or sandbox"}}}});continue;}reply({{"thread",QJsonObject{{"id","thread-fixture"}}}});}
        else if(method=="turn/start"){
            reply({{"turn",QJsonObject{{"id","turn-fixture"}}}});notify("turn/started",{{"threadId","thread-fixture"},{"turn",QJsonObject{{"id","turn-fixture"}}}});
            auto text=p["input"].toArray().first().toObject()["text"].toString();if(text=="malformed"){std::cout<<"not json"<<std::endl;continue;}
            notify("item/agentMessage/delta",{{"threadId","stale-thread"},{"turnId","old-turn"},{"delta","MUST_NOT_APPEAR"}});
            if(text=="approval"||text=="question"){
                QJsonObject request{{"threadId","thread-fixture"},{"turnId","turn-fixture"},{"itemId","item-1"},{"command","touch needs-approval"}};
                if(text=="question")request["questions"]=QJsonArray{QJsonObject{{"id","color"},{"header","Color"},{"question","Which color?"}},QJsonObject{{"id","token"},{"header","Token"},{"question","Secret?"},{"isSecret",true}}};
                emitJson({{"id","request-1"},{"method",text=="approval"?"item/commandExecution/requestApproval":"item/tool/requestUserInput"},{"params",request}});
            }else if(text=="unknown"){emitJson({{"id","unknown-1"},{"method","new/unsupported"},{"params",QJsonObject()}});}
            else {notify("item/agentMessage/delta",{{"threadId","thread-fixture"},{"turnId","turn-fixture"},{"itemId","message-1"},{"delta","Hello "}});notify("item/agentMessage/delta",{{"threadId","thread-fixture"},{"turnId","turn-fixture"},{"itemId","message-1"},{"delta","Island"}});notify("item/completed",{{"threadId","thread-fixture"},{"turnId","turn-fixture"},{"item",QJsonObject{{"id","message-1"},{"type","agentMessage"},{"text","Hello Island"}}}});complete();}
        }else if(method=="turn/interrupt"){reply({});notify("turn/completed",{{"threadId","thread-fixture"},{"turn",QJsonObject{{"id","turn-fixture"},{"status","interrupted"}}}});}
        else if(o["id"]=="request-1"||o["id"]=="unknown-1")complete();
    }return 0;
}
