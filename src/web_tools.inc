// The WebView never receives a general-purpose HTTP or shell bridge.
// Network jobs have a per-window limit and release their handles on close.
struct ToolJob {
    uint64_t id;
    std::stop_source stop;
    std::future<std::string> result;
};
std::vector<ToolJob> toolJobs;
void PollTools(){
    for(auto it=toolJobs.begin();it!=toolJobs.end();){
        if(it->result.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready){++it;continue;}
        try{DataReply(it->id,it->result.get());}
        catch(const std::exception&){DataReply(it->id,"network_failed",false);}
        it=toolJobs.erase(it);
    }
    if(toolJobs.empty())KillTimer(window,5);
}
void StopTools(){
    KillTimer(window,5);
    for(auto& job:toolJobs)job.stop.request_stop();
    toolJobs.clear();
}
template<class F> void QueueTool(uint64_t id,F work){
    if(toolJobs.size()>=16)throw std::runtime_error("network_failed");
    std::stop_source stop;
    auto task=std::async(std::launch::async,std::move(work),stop.get_token());
    toolJobs.push_back({id,std::move(stop),std::move(task)});
    SetTimer(window,5,20,nullptr);
}
bool ToolService(uint64_t id,const std::string& name,yyjson_val* value){
    if(name=="window.close"&&webtools::BuiltIn(manifest.id)){
        DataReply(id,"true");
        PostMessageW(window,WM_CLOSE,0,0);
        return true;
    }
    if(name!="assistant.request"&&name!="news.fetch"&&name!="links.open"&&name!="computer.snapshot")return false;
    if(!Capability(name.c_str()))throw std::runtime_error("permission_denied");
    if(name=="computer.snapshot"&&manifest.id=="official.computer-info"){
        if(!yyjson_is_obj(value)||yyjson_obj_size(value))throw std::runtime_error("invalid_arguments");
        if(!toolJobs.empty())throw std::runtime_error("busy");
        QueueTool(id,computer_info::Snapshot);
        return true;
    }
    if(name=="links.open"){
        auto link=models::String(value,"url");
        if(!webtools::AllowsLink(manifest.id,link))throw std::runtime_error("invalid_url");
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",Wide(link).c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            throw std::runtime_error("invalid_url");
        DataReply(id,"true");
        return true;
    }
    if(name=="news.fetch"&&manifest.id=="official.hot-news"){
        auto source=models::String(value,"source");
        auto step=yyjson_obj_get(value,"step");
        if(!yyjson_is_uint(step)||yyjson_get_uint(step)>3)throw std::runtime_error("invalid_arguments");
        QueueTool(id,[source,index=static_cast<int>(yyjson_get_uint(step))](std::stop_token token){
            return webservices::Quote(news::Fetch(source,index,token));
        });
        return true;
    }
    if(name=="assistant.request"&&manifest.id=="official.network-assistant"){
        if(!yyjson_is_str(value))throw std::runtime_error("invalid_arguments");
        const std::string bytes(yyjson_get_str(value),yyjson_get_len(value));
        std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)> doc(yyjson_read(bytes.data(),bytes.size(),0),yyjson_doc_free);
        if(!doc)throw std::runtime_error("invalid_arguments");
        // Serialize control messages on the UI thread: a rapid cancel must not
        // overtake begin. Only the individual probes need network worker threads.
        if(models::String(yyjson_doc_get_root(doc.get()),"action")=="probe"){
            QueueTool(id,[app=root,request=bytes](std::stop_token token){
                return assistant::Request(app,request,token);
            });
        }else DataReply(id,assistant::Request(root,bytes,{}));
        return true;
    }
    throw std::runtime_error("permission_denied");
}
