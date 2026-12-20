// Generic, capability-gated settings and bounded request services for Web light apps.
struct RequestJob {uint64_t bridge;std::string id;std::stop_source stop;std::future<webrequest::Reply> result;};
std::vector<RequestJob> requestJobs;
std::unique_ptr<webrequest::Client> requestClient;
std::string settingsSnapshot,clipboardGrant,lastUserOpen;
ULONGLONG clipboardDeadline=0;
bool Capability(const char* name){return std::find(manifest.capabilities.begin(),manifest.capabilities.end(),name)!=manifest.capabilities.end();}
std::filesystem::path DataRoot(){return Business().parent_path().parent_path();}
std::string WebAppSettings(){
    if(!webtools::BuiltIn(manifest.id))return models::Settings(DataRoot(),manifest.id);
    const auto settings=ReadLightAppSettings(DataRoot(),manifest.id);
    std::string json="{";
    for(const auto& [key,value]:settings){
        if(!webtools::SettingAllowed(manifest.id,key))continue;
        if(json.size()>1)json+=',';
        json+=webservices::Quote(key)+":"+webservices::Quote(value);
    }
    return json+"}";
}
void TranslationContext(){if(!Capability("settings.read"))return;try{auto next=WebAppSettings();if(next!=settingsSnapshot){for(auto& job:requestJobs)job.stop.request_stop();clipboardGrant.clear();settingsSnapshot=next;Eval(L"window.__zboxSettings?.("+Wide(next)+L")");}}catch(...) {}}
void TranslationOpened(){if(!Capability("clipboard.readText"))return;auto token=values["userOpenToken"];bool user=!token.empty()&&token!=lastUserOpen;lastUserOpen=token;auto settings=ReadLightAppSettings(DataRoot(),manifest.id);bool read=user&&settings["readClipboardOnOpen"]=="true";clipboardGrant=read?std::to_string(GetTickCount64()):"";clipboardDeadline=GetTickCount64()+10000;Eval(L"window.__zboxOpen?.({id:"+Quote(Wide(clipboardGrant))+L",readClipboard:"+(read?L"true":L"false")+L"})");}
bool TranslationService(uint64_t id,const std::string& name,yyjson_val* value){
    if(name=="settings.get"){if(!Capability("settings.read"))throw std::runtime_error("permission_denied");DataReply(id,WebAppSettings());return true;}
    if(name=="clipboard.readText"){
        auto token=models::String(value,"id");auto settings=ReadLightAppSettings(DataRoot(),manifest.id);
        bool allowed=Capability("clipboard.readText")&&!token.empty()&&token==clipboardGrant&&GetTickCount64()<=clipboardDeadline&&settings["readClipboardOnOpen"]=="true";clipboardGrant.clear();
        if(!allowed)throw std::runtime_error("permission_denied");if(!OpenClipboard(window))throw std::runtime_error("clipboard_failed");struct Close{~Close(){CloseClipboard();}} close;
        auto data=GetClipboardData(CF_UNICODETEXT);if(!data){DataReply(id,"clipboard_empty",false);return true;}auto bytes=GlobalSize(data);if(bytes>32768){DataReply(id,"too_large",false);return true;}auto text=static_cast<const wchar_t*>(GlobalLock(data));if(!text)throw std::runtime_error("clipboard_failed");size_t length=0;while(length<bytes/sizeof(wchar_t)&&text[length])++length;std::wstring copy(text,length);GlobalUnlock(data);if(length==bytes/sizeof(wchar_t))throw std::runtime_error("clipboard_failed");DataReply(id,models::Quote(Utf8(copy)));return true;
    }
    if(name=="network.cancel"){if(!Capability("network.request"))throw std::runtime_error("permission_denied");auto key=models::String(value,"requestID");for(auto& job:requestJobs)if(job.id==key)job.stop.request_stop();DataReply(id,"true");return true;}
    if(name!="network.request")return false;
    auto key=models::String(value,"requestID");if(key.empty()||key.size()>128||requestJobs.size()>=8||std::any_of(requestJobs.begin(),requestJobs.end(),[&](auto& j){return j.id==key;}))throw std::runtime_error("invalid_arguments");
    auto plan=webrequest::Prepare(manifest,DataRoot(),value);if(!requestClient)requestClient=std::make_unique<webrequest::Client>();std::stop_source stop;auto token=stop.get_token();auto client=requestClient.get();
    requestJobs.push_back({id,key,std::move(stop),std::async(std::launch::async,[client,plan=std::move(plan),token]()mutable{return client->Send(std::move(plan),token);})});SetTimer(window,3,50,nullptr);return true;
}
void TranslationPoll(){for(auto it=requestJobs.begin();it!=requestJobs.end();){if(it->result.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready){++it;continue;}try{auto reply=it->result.get();if(it->stop.stop_requested())DataReply(it->bridge,"cancelled",false);else DataReply(it->bridge,"{\"status\":"+std::to_string(reply.status)+",\"text\":"+models::Quote(reply.text)+"}");}catch(const std::exception& error){DataReply(it->bridge,error.what(),false);}it=requestJobs.erase(it);}if(requestJobs.empty())KillTimer(window,3);}
void TranslationStop(){clipboardGrant.clear();for(auto& job:requestJobs)job.stop.request_stop();requestJobs.clear();requestClient.reset();}
