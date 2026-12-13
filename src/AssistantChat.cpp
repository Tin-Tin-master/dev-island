#include "AssistantChat.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUuid>
#include <QSet>
#include <algorithm>
#include <signal.h>
#include <unistd.h>

AssistantChat::AssistantChat(QString provider,bool preview,QObject *parent,QNetworkAccessManager *network):QAbstractListModel(parent),m_provider(std::move(provider)),m_preview(preview),m_http(network?network:&m_network){
    m_clock.start();m_textTimer.setSingleShot(true);m_textTimer.setInterval(33);
    connect(&m_textTimer,&QTimer::timeout,this,[this]{if(m_dirtyFirst>=0 && m_dirtyFirst<m_messages.size())emit dataChanged(index(m_dirtyFirst),index(int(m_messages.size())-1));m_dirtyFirst=-1;});
    m_deadline.setInterval(500);connect(&m_deadline,&QTimer::timeout,this,&AssistantChat::deadline);
}
AssistantChat::~AssistantChat(){dispose();m_key.fill(QChar());}
QVariant AssistantChat::data(const QModelIndex &i,int role)const{if(!i.isValid()||i.row()<0||i.row()>=m_messages.size())return {};const auto &m=m_messages[i.row()];return role==Qt::UserRole?m.role:role==Qt::UserRole+1?m.text:QVariant();}
QHash<int,QByteArray> AssistantChat::roleNames()const{return {{Qt::UserRole,"speaker"},{Qt::UserRole+1,"body"}};}
QString AssistantChat::clean(QString text)const{if(!m_key.isEmpty())text.replace(m_key,"[redacted]");text.remove(QRegularExpression("[\\x00-\\x08\\x0b\\x0c\\x0e-\\x1f\\x7f]"));return text.left(8192);}
void AssistantChat::state(QString name,QString message,bool busy){m_state=std::move(name);m_status=clean(std::move(message));m_busy=busy;if(busy)m_deadline.start();else m_deadline.stop();emit changed();}
void AssistantChat::fail(QString message){cancelRequests();m_prompt.clear();state("error",std::move(message));}
void AssistantChat::append(QString role,QString text,QString item){
    if(m_messages.size()>=100){beginRemoveRows({},0,1);m_messages.removeFirst();m_messages.removeFirst();endRemoveRows();m_dirtyFirst=-1;}
    const int row=int(m_messages.size());beginInsertRows({},row,row);m_messages.append({std::move(role),text.left(262144),std::move(item)});endInsertRows();
}
void AssistantChat::scheduleTextChange(int row){m_dirtyFirst=m_dirtyFirst<0?row:std::min(row,m_dirtyFirst);if(!m_textTimer.isActive())m_textTimer.start();}
void AssistantChat::delta(QString text,QString item){
    if(text.isEmpty())return;
    if(m_messages.isEmpty()||m_messages.last().role!="assistant"||(!item.isEmpty()&&m_messages.last().item!=item))append("assistant",{},item);
    auto &target=m_messages.last().text;if(target.size()+text.size()>262144){stop();fail("Response limit reached. Start a new conversation.");return;}
    target+=text;scheduleTextChange(int(m_messages.size())-1);
}
void AssistantChat::configure(QString executable,QString directory){if(m_busy)return;if(m_program==executable&&m_directory==directory)return;dispose();m_program=std::move(executable);m_directory=std::move(directory);m_thread.clear();m_claudeSession.clear();m_models.clear();m_model.clear();m_connected=false;emit changed();}
void AssistantChat::setModel(QString value){if(m_busy||value==m_model)return;for(const auto &v:m_models)if(v.toMap()["id"]==value){m_model=value;m_thread.clear();emit changed();return;}}
QVariantList AssistantChat::catalog(const QJsonArray &items){QVariantList rows;QSet<QString> seen;for(const auto &v:items){auto o=v.toObject();auto id=o["model"].toString(o["id"].toString());if(id.isEmpty()||id.size()>200||o["hidden"].toBool()||seen.contains(id)||id.contains(QRegularExpression("[\\s\\x00-\\x1f]")))continue;seen.insert(id);rows.append(QVariantMap{{"id",id},{"title",o["displayName"].toString(o["name"].toString(id)).left(160)},{"default",o["isDefault"].toBool()},{"effort",o["defaultReasoningEffort"].toString()}});if(rows.size()==2000)break;}return rows;}
QString AssistantChat::reasoningEffort()const{for(const auto &v:m_models){auto row=v.toMap();if(row["id"]==m_model){auto e=row["effort"].toString();return QStringList{"none","minimal","low","medium","high","xhigh"}.contains(e)?e:QString();}}return {};}
void AssistantChat::setApiKey(QString key){if(m_busy||m_reply)return;m_key.fill(QChar());m_key=key.trimmed().left(4096);emit changed();}
QStringList AssistantChat::claudeArguments(const QString &session){QStringList args{"-p","--output-format","stream-json","--verbose","--include-partial-messages","--tools","","--disallowedTools","mcp__*"};if(!session.isEmpty())args<<"--resume"<<session;return args;}
void AssistantChat::dispose(){
    m_stopping=true;m_calls.clear();m_items.clear();m_pending.clear();emit requestsChanged();m_buffer.clear();m_httpBuffer.clear();
    if(m_reply){auto *r=m_reply.data();m_reply=nullptr;r->abort();r->deleteLater();}
    if(m_process){auto *p=m_process.data();m_process=nullptr;p->disconnect(this);if(p->state()!=QProcess::NotRunning){const auto pid=p->processId();if(pid>0)::kill(-pid,SIGKILL);p->kill();p->waitForFinished(200);}p->deleteLater();}
    m_initialized=false;m_connected=false;m_stopping=false;
}
void AssistantChat::connectService(){if(m_preview){state("error","Chat connections are disabled in preview.");return;}if(m_busy)return;
    if(needsKey()){httpModels();return;}if(m_provider=="claude-code"){m_connected=!m_program.isEmpty();state(m_connected?"ready":"error",m_connected?"Claude Chat uses your CLI sign-in. Tools are disabled here; use Terminal for project actions.":"Claude CLI was not found. Choose Web or install the official CLI.");return;}
    if(m_process&&m_initialized){m_activity=m_clock.elapsed();m_catalogPages=0;m_models.clear();rpc("model/list",{{"limit",100}});state("connecting","Refreshing the installed Codex model catalog…",true);return;}launch(true);
}
void AssistantChat::launch(bool){
    if(m_program.isEmpty()){fail("The official CLI was not found. Use Find installed tools or Web.");return;}
    if(m_directory.isEmpty()&&!m_emptyDirectory.isValid()){fail("Cannot create the temporary Chat folder. Choose an existing project folder.");return;}
    dispose();m_thread.clear();m_turn.clear();m_activity=m_clock.elapsed();
    auto *p=new QProcess(this);m_process=p;
    // Isolate only this owned CLI and its children, so Stop cannot target a normal desktop CLI.
    p->setChildProcessModifier([]{if(::setsid()<0)::_exit(126);});p->setProgram(m_program);p->setWorkingDirectory(m_directory.isEmpty()?m_emptyDirectory.path():m_directory);
    p->setArguments(m_provider=="claude-code"?claudeArguments(m_claudeSession):QStringList{"app-server"});
    connect(p,&QProcess::readyReadStandardOutput,this,[this,p]{if(m_process==p)consume(p->readAllStandardOutput());});
    connect(p,&QProcess::readyReadStandardError,this,[this,p]{if(m_process!=p)return;m_diagnostics=clean((m_diagnostics+QString::fromUtf8(p->readAllStandardError())).right(8192));emit changed();});
    connect(p,&QProcess::errorOccurred,this,[this,p](QProcess::ProcessError e){if(m_process==p&&e==QProcess::FailedToStart){m_process=nullptr;p->deleteLater();fail("Cannot start the installed CLI: "+p->errorString());}});
    connect(p,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this,p](int code,QProcess::ExitStatus exit){if(m_process!=p)return;consume(p->readAllStandardOutput());if(!m_buffer.trimmed().isEmpty())consume("\n");if(m_process!=p)return;m_process=nullptr;m_initialized=false;m_connected=false;p->deleteLater();if(m_busy)fail(exit==QProcess::NormalExit&&code==0?"The CLI exited before completing the response.":"The CLI stopped. Check Details; its sign-in, MCP and managed settings remain unchanged.");emit changed();});
    connect(p,&QProcess::started,this,[this,p]{if(m_process!=p)return;if(m_provider=="claude-code"){p->write(m_prompt.toUtf8());p->closeWriteChannel();state("working","Claude is responding…",true);}else rpc("initialize",{{"clientInfo",QJsonObject{{"name","dev_island"},{"title","Dev Island"},{"version","0.35.0"}}},{"capabilities",QJsonObject{{"experimentalApi",true}}}});});
    state("connecting","Connecting to the installed CLI…",true);p->start();
}
int AssistantChat::rpc(QString method,QJsonObject params){int id=++m_nextId;m_calls.insert(id,method);write({{"id",id},{"method",method},{"params",params}});return id;}
void AssistantChat::write(QJsonObject o){if(m_process&&m_process->state()==QProcess::Running)m_process->write(QJsonDocument(o).toJson(QJsonDocument::Compact)+'\n');}
void AssistantChat::consume(QByteArray bytes){m_activity=m_clock.elapsed();m_buffer+=bytes;if(m_buffer.size()>1048576){dispose();fail("CLI protocol exceeded the input limit.");return;}int end;while((end=m_buffer.indexOf('\n'))>=0){auto line=m_buffer.left(end);m_buffer.remove(0,end+1);if(line.trimmed().isEmpty())continue;QJsonParseError e;auto doc=QJsonDocument::fromJson(line,&e);if(e.error!=QJsonParseError::NoError||!doc.isObject()){dispose();fail("The installed CLI returned an incompatible protocol. Use Terminal or update its official package.");return;}dispatch(doc.object());}}
void AssistantChat::dispatch(const QJsonObject &o){if(m_provider=="claude-code")claude(o);else codex(o);}
void AssistantChat::codex(const QJsonObject &o){
    const auto method=o["method"].toString();auto params=o["params"].toObject();
    if(method.isEmpty()&&o.contains("id")){
        const auto call=m_calls.take(o["id"].toInt());if(call.isEmpty())return;
        if(o.contains("error")){fail(o["error"].toObject()["message"].toString("Codex request failed.")+" Choose Refresh models or Terminal for CLI diagnostics.");return;}
        auto result=o["result"].toObject();
        if(call=="initialize"){m_initialized=true;write({{"method","initialized"},{"params",QJsonObject()}});m_catalogPages=0;m_models.clear();rpc("model/list",{{"limit",100}});}
        else if(call=="model/list"){
            m_models+=catalog(result["data"].toArray());const auto cursor=result["nextCursor"].toString();
            if(!cursor.isEmpty()&&m_models.size()<2000&&++m_catalogPages<20){rpc("model/list",{{"limit",100},{"cursor",cursor}});return;}
            bool found=false;for(const auto &v:m_models)if(v.toMap()["id"]==m_model)found=true;
            if(!found){m_model.clear();for(const auto &v:m_models)if(v.toMap()["default"].toBool()){m_model=v.toMap()["id"].toString();break;}if(m_model.isEmpty()&&!m_models.isEmpty())m_model=m_models.first().toMap()["id"].toString();}
            m_connected=!m_model.isEmpty();state(m_connected?"ready":"error",m_connected?"Model catalog loaded. This selection overrides the CLI model for this Island session.":"Codex returned no usable models. Check its sign-in in Terminal.");
        }else if(call=="thread/start"){m_thread=result["thread"].toObject()["id"].toString();if(m_thread.isEmpty()){fail("Codex returned no thread id.");return;}beginCodexTurn();}
        else if(call=="turn/start"){m_turn=result["turn"].toObject()["id"].toString();if(m_turn.isEmpty())fail("Codex returned no turn id.");}
        return;
    }
    if(o.contains("id")&&!method.isEmpty()){
        const bool approval=method=="item/commandExecution/requestApproval"||method=="item/fileChange/requestApproval";
        const bool question=method=="item/tool/requestUserInput"||method=="tool/requestUserInput";
        if(!approval&&!question){write({{"id",o["id"]},{"error",QJsonObject{{"code",-32601},{"message","Unsupported request in Dev Island; continue in Terminal."}}}});return;}
        const bool current=m_busy&&params["threadId"].toString()==m_thread&&(m_turn.isEmpty()||params["turnId"].toString()==m_turn);
        if(!current||!m_visible||m_pending.size()>=5){
            if(approval)write({{"id",o["id"]},{"result",QJsonObject{{"decision","cancel"}}}});else write({{"id",o["id"]},{"error",QJsonObject{{"code",-32000},{"message","Question view unavailable"}}}});
            if(current){cancelRequests();interrupt();state("cancelled","Request cancelled because its card is unavailable. Open Terminal to continue explicitly.");}return;
        }
        if(question&&(params["questions"].toArray().isEmpty()||params["questions"].toArray().size()>8)){write({{"id",o["id"]},{"error",QJsonObject{{"code",-32602},{"message","Unsupported questions"}}}});return;}
        m_pending.append({QUuid::createUuid().toString(QUuid::WithoutBraces),method,o["id"],params,false,m_clock.elapsed()});emit requestsChanged();state("waiting",question?"Your answer is needed.":"Your approval is needed.",true);return;
    }
    if(!m_busy||params["threadId"].toString()!=m_thread)return;
    const auto eventTurn=params["turnId"].toString(params["turn"].toObject()["id"].toString());if(!eventTurn.isEmpty()&&!m_turn.isEmpty()&&eventTurn!=m_turn)return;
    if(method=="item/agentMessage/delta")delta(params["delta"].toString(),params["itemId"].toString());
    else if(method=="turn/started"){m_turn=params["turn"].toObject()["id"].toString();state("working","Codex is working…",true);}
    else if(method=="item/started"){auto item=params["item"].toObject();auto type=item["type"].toString();if(m_items.size()<100&&QJsonDocument(item).toJson(QJsonDocument::Compact).size()<262144)m_items.insert(item["id"].toString(),item);if(type!="agentMessage"&&m_pending.isEmpty())state("working",type=="commandExecution"?"Running a project command…":type=="fileChange"?"Preparing file changes…":"Codex is working…",true);}
    else if(method=="item/completed"){auto item=params["item"].toObject();if(item["type"]=="agentMessage"){auto id=item["id"].toString(),text=item["text"].toString();bool seen=false;for(auto &m:m_messages)if(m.item==id&&m.role=="assistant"){m.text=text.left(262144);seen=true;scheduleTextChange(0);break;}if(!seen&&!text.isEmpty())append("assistant",text,id);}}
    else if(method=="turn/completed"){cancelRequests();auto t=params["turn"].toObject();auto status=t["status"].toString();if(status=="failed")fail(t["error"].toObject()["message"].toString("Codex turn failed."));else state(status=="interrupted"?"cancelled":"finished",status=="interrupted"?"Turn interrupted.":"Response complete.");m_turn.clear();m_prompt.clear();}
    else if(method=="error"&&!params["willRetry"].toBool())fail(params["error"].toObject()["message"].toString("Codex reported an error."));
}
void AssistantChat::beginCodexTurn(){if(m_thread.isEmpty()||m_prompt.isEmpty())return;QJsonObject params{{"threadId",m_thread},{"model",m_model},{"input",QJsonArray{QJsonObject{{"type","text"},{"text",m_prompt}}}}};if(!reasoningEffort().isEmpty())params["effort"]=reasoningEffort();rpc("turn/start",params);state("working","Codex is working…",true);}
void AssistantChat::claude(const QJsonObject &o){
    const auto type=o["type"].toString();if(type=="system"&&o["subtype"]=="init"){m_claudeSession=o["session_id"].toString();m_connected=true;state("working","Claude is responding…",true);}
    else if(type=="stream_event"){auto e=o["event"].toObject();if(e["type"]=="content_block_delta")delta(e["delta"].toObject()["text"].toString());}
    else if(type=="assistant"){QString text;for(const auto &v:o["message"].toObject()["content"].toArray())if(v.toObject()["type"]=="text")text+=v.toObject()["text"].toString();if(!text.isEmpty()){if(m_messages.isEmpty()||m_messages.last().role!="assistant")append("assistant",text);else{m_messages.last().text=text.left(262144);scheduleTextChange(int(m_messages.size())-1);}}}
    else if(type=="result"){if(o["is_error"].toBool()){fail(o["result"].toString("Claude could not complete the response. Check Details or Terminal."));}else{if(m_messages.isEmpty()||m_messages.last().role!="assistant")append("assistant",o["result"].toString());state("finished","Response complete. Claude tools are disabled in Chat.");}m_prompt.clear();}
    else if(type=="control_request"){write({{"type","control_response"},{"response",QJsonObject{{"subtype","error"},{"request_id",o["request_id"]},{"error","Use Terminal for tool permissions."}}}});fail("This Claude version needs an interactive tool request. Use Terminal.");}
}
bool AssistantChat::send(QString text){text=text.trimmed();if(m_busy||m_reply||text.isEmpty()||text.size()>32768||m_preview)return false;if(m_clock.elapsed()<m_retryAt){state("error","The provider asked to wait before retrying.");return false;}
    if(needsKey()){if(m_key.isEmpty()||m_model.isEmpty()){fail("Enter your OpenRouter API key for this session and choose a model.");return false;}append("user",text);httpSend(text);return true;}
    if(m_program.isEmpty()){fail("The official CLI is not installed. Choose Web.");return false;}
    if(m_provider!="claude-code"&&(!m_connected||m_model.isEmpty())){connectService();return false;}
    append("user",text);m_prompt=text;m_activity=m_clock.elapsed();
    if(m_provider=="claude-code"){launch();return true;}
    m_turn.clear();m_items.clear();state("working","Starting the Codex turn…",true);
    if(m_thread.isEmpty()){
        QJsonObject params{{"cwd",m_directory.isEmpty()?m_emptyDirectory.path():m_directory},{"model",m_model},{"sandbox","read-only"},{"approvalPolicy","untrusted"}};
        if(!reasoningEffort().isEmpty())params["config"]=QJsonObject{{"model_reasoning_effort",reasoningEffort()}};
        rpc("thread/start",params);
    }else beginCodexTurn();return true;
}
QVariantList AssistantChat::requests()const{
    QVariantList list;
    for(const auto &p:m_pending){
        auto row=p.params.toVariantMap();auto details=p.params;
        for(const auto *key:{"threadId","turnId","itemId","approvalId","startedAtMs","proposedExecpolicyAmendment","proposedNetworkPolicyAmendments"})details.remove(key);
        const bool file=p.method=="item/fileChange/requestApproval";
        if(file)details["changes"]=m_items.value(p.params["itemId"].toString())["changes"];
        const auto summary=QString::fromUtf8(QJsonDocument(details).toJson(QJsonDocument::Indented));
        const bool concrete=file?(!details["changes"].toArray().isEmpty()&&details["grantRoot"].toString().isEmpty()):(!details["command"].toString().isEmpty()||details["networkApprovalContext"].isObject());
        row["token"]=p.token;row["presented"]=p.shown;row["questionRequest"]=p.method.contains("UserInput");row["reviewable"]=concrete&&summary.size()<=16384;
        row["summary"]=summary.left(16384);row["title"]=file?"Review file changes":"Review command or access";list.append(row);
    }return list;
}
void AssistantChat::response(Pending p,QJsonObject result){write({{"id",p.id},{"result",result}});}
void AssistantChat::acknowledge(QString token){if(!m_visible)return;for(auto &p:m_pending)if(p.token==token&&!p.shown){p.shown=true;emit requestsChanged();return;}}
bool AssistantChat::decide(QString token,bool approve){if(!m_visible)return false;const auto cards=requests();for(int i=0;i<m_pending.size();++i){auto p=m_pending[i];if(p.token!=token||!p.shown||p.method.contains("UserInput"))continue;if(approve&&!cards[i].toMap()["reviewable"].toBool())return false;m_pending.removeAt(i);emit requestsChanged();response(p,{{"decision",approve?"accept":"decline"}});state(m_pending.isEmpty()?"working":"waiting",approve?"Approved once. The CLI still enforces its policies.":"Request declined.",true);return true;}return false;}
bool AssistantChat::answer(QString token,QVariantMap answers){if(!m_visible)return false;for(int i=0;i<m_pending.size();++i){auto p=m_pending[i];if(p.token!=token||!p.shown||!p.method.contains("UserInput"))continue;QJsonObject result;const auto questions=p.params["questions"].toArray();if(answers.size()!=questions.size())return false;for(const auto &v:questions){const auto id=v.toObject()["id"].toString();auto answer=answers[id].toString();if(answer.trimmed().isEmpty()||answer.size()>4096)return false;result[id]=QJsonObject{{"answers",QJsonArray{answer}}};}m_pending.removeAt(i);emit requestsChanged();response(p,{{"answers",result}});state(m_pending.isEmpty()?"working":"waiting","Answer sent.",true);return true;}return false;}
void AssistantChat::cancelRequests(){const auto list=m_pending;m_pending.clear();for(const auto &p:list){if(p.method.contains("UserInput"))write({{"id",p.id},{"error",QJsonObject{{"code",-32000},{"message","User input cancelled"}}}});else response(p,{{"decision","cancel"}});}if(!list.isEmpty())emit requestsChanged();}
void AssistantChat::interrupt(){if(m_process&&!m_thread.isEmpty()&&!m_turn.isEmpty())rpc("turn/interrupt",{{"threadId",m_thread},{"turnId",m_turn}});}
void AssistantChat::setViewActive(bool active){if(m_visible==active)return;m_visible=active;if(!active&&!m_pending.isEmpty()){cancelRequests();interrupt();state("cancelled","The request was cancelled when its card closed. Continue explicitly in Terminal if needed.");}emit changed();}
void AssistantChat::stop(){cancelRequests();interrupt();dispose();m_thread.clear();m_claudeSession.clear();m_prompt.clear();state("cancelled","Stopped. Your draft and conversation remain here.");}
void AssistantChat::newConversation(){if(m_busy)return;dispose();beginResetModel();m_messages.clear();endResetModel();m_dirtyFirst=-1;m_thread.clear();m_turn.clear();m_claudeSession.clear();m_prompt.clear();state("idle","New conversation. Connect when ready.");}
void AssistantChat::deadline(){auto now=m_clock.elapsed();for(const auto &p:m_pending)if((!p.shown&&now-p.created>5000)||now-p.created>300000){cancelRequests();interrupt();state("cancelled","The request expired without an answer. Nothing was approved. Continue in Terminal if needed.");return;}if(m_busy&&m_pending.isEmpty()&&now-m_activity>300000){stop();fail("The provider did not respond for five minutes. Retry or use Terminal.");}}
void AssistantChat::httpModels(){if(m_reply)return;QNetworkRequest req(QUrl("https://openrouter.ai/api/v1/models"));req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);req.setTransferTimeout(30000);auto *r=m_http->get(req);r->setReadBufferSize(1048576);m_reply=r;m_httpBuffer.clear();m_activity=m_clock.elapsed();state("connecting","Loading OpenRouter models…",true);
    connect(r,&QNetworkReply::readyRead,this,[this,r]{if(m_reply!=r)return;m_httpBuffer+=r->readAll();if(m_httpBuffer.size()>8*1024*1024){m_reply=nullptr;r->abort();r->deleteLater();fail("Model catalog exceeded its limit.");}});
    connect(r,&QNetworkReply::finished,this,[this,r]{if(m_reply!=r)return;m_httpBuffer+=r->readAll();m_reply=nullptr;r->deleteLater();if(r->error()!=QNetworkReply::NoError||r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()!=200){fail("OpenRouter model catalog could not load. Check your connection.");return;}m_models=catalog(QJsonDocument::fromJson(m_httpBuffer).object()["data"].toArray());m_httpBuffer.clear();bool found=false;for(const auto &v:m_models)if(v.toMap()["id"]==m_model)found=true;if(!found)m_model.clear();m_connected=true;state("ready","Choose a model. Your API key stays in memory until Island exits.");});
}
void AssistantChat::httpSend(QString){qint64 total=0;for(const auto &m:m_messages)total+=m.text.size();if(total>1048576){fail("Conversation limit reached. Start a new conversation.");return;}QJsonArray messages;for(const auto &m:m_messages)if(m.role=="user"||m.role=="assistant")messages.append(QJsonObject{{"role",m.role},{"content",m.text}});QNetworkRequest req(QUrl("https://openrouter.ai/api/v1/chat/completions"));req.setHeader(QNetworkRequest::ContentTypeHeader,"application/json");req.setRawHeader("Authorization","Bearer "+m_key.toUtf8());req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);req.setTransferTimeout(120000);
    auto *r=m_http->post(req,QJsonDocument(QJsonObject{{"model",m_model},{"messages",messages},{"stream",true}}).toJson(QJsonDocument::Compact));r->setReadBufferSize(1048576);m_reply=r;m_httpBuffer.clear();m_sseDone=false;m_activity=m_clock.elapsed();state("working","OpenRouter is responding…",true);
    connect(r,&QNetworkReply::readyRead,this,[this,r]{if(m_reply==r){auto bytes=r->readAll();if(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200)consumeSse(bytes);}});
    connect(r,&QNetworkReply::finished,this,[this,r]{if(m_reply!=r)return;auto bytes=r->readAll();if(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200)consumeSse(bytes+"\n");if(m_reply!=r)return;m_reply=nullptr;r->deleteLater();const int status=r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();if(status==429){bool ok=false;int sec=r->rawHeader("Retry-After").toInt(&ok);m_retryAt=m_clock.elapsed()+1000*std::clamp(ok?sec:30,1,3600);}if(status!=200||r->error()!=QNetworkReply::NoError){fail(status==401?"OpenRouter rejected the API key.":status==429?"OpenRouter is rate limited. Wait before retrying.":"OpenRouter could not complete the response (HTTP "+QString::number(status)+").");return;}if(m_state=="error")return;if(!m_sseDone){fail("The response ended before the completion marker. Retry if needed.");return;}state("finished","Response complete.");});
}
void AssistantChat::consumeSse(QByteArray bytes){m_activity=m_clock.elapsed();m_httpBuffer+=bytes;if(m_httpBuffer.size()>1048576){stop();fail("Streaming response exceeded its input limit.");return;}int pos;while((pos=m_httpBuffer.indexOf('\n'))>=0){auto line=m_httpBuffer.left(pos).trimmed();m_httpBuffer.remove(0,pos+1);if(!line.startsWith("data:"))continue;auto data=line.mid(5).trimmed();if(data=="[DONE]"){m_sseDone=true;continue;}QJsonParseError e;auto o=QJsonDocument::fromJson(data,&e).object();if(e.error!=QJsonParseError::NoError){fail("OpenRouter returned an invalid response chunk.");continue;}if(o.contains("error")){fail(o["error"].toObject()["message"].toString("OpenRouter stream failed."));continue;}if(m_state=="error")continue;auto choices=o["choices"].toArray();if(!choices.isEmpty())delta(choices.first().toObject()["delta"].toObject()["content"].toString());}}
