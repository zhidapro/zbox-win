// The installed session pins the checked generation, including record.json,
// until the WebView process exits. Never resolve a URL outside its inventory.
constexpr UINT SaveOfflineFile=WM_APP+83;
constexpr UINT_PTR OfflineActionTimer=6;
offline::Policy policy;
std::set<std::string> installedGrants;
offline::ResourceIndex inventory;
std::string activationToken,settingsJSON;
struct PendingAction {ControlMessage request;ULONGLONG deadline;};
std::map<std::string,PendingAction> actions;
struct PendingSave {uint64_t id;std::string message;};
std::optional<PendingSave> pendingSave;
bool saving=false;
using JsonDocument=std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)>;
std::string JsonText(yyjson_val* v){
    if(!yyjson_is_str(v))throw std::runtime_error("invalid_arguments");
    return {yyjson_get_str(v),yyjson_get_len(v)};
}
std::string Field(yyjson_val* object,const char* name){return JsonText(yyjson_obj_get(object,name));}
std::wstring OfflineURL(const std::string& path){
    return std::wstring(LocalOrigin)+Wide(offline::EncodePath(path));
}
std::wstring PublicContext(){
    return std::wstring(L"{language:")+(appearance.english?L"'en'":L"'zh-CN'")+
        L",theme:"+(ui::IsDark(appearance)?L"'dark'":L"'light'")+
        L",icon:"+Quote(OfflineURL(manifest.icon.value_or("")))+L"}";
}
std::string GrantsJSON(){
    std::string out="[";
    for(const auto& grant:policy.Grants()){
        if(out.size()>1)out+=',';
        out+=webservices::Quote(grant);
    }
    return out+"]";
}
std::string PublicSettings(){
    if(!policy.Allows("settings.read"))return "{}";
    auto stored=ReadLightAppSettings(Business().parent_path().parent_path(),manifest.id);
    std::string out="{";
    for(const auto& field:manifest.settings){
        auto it=stored.find("web."+field.key);
        const auto& value=it!=stored.end()&&field.Accepts(it->second)?it->second:field.defaultValue;
        if(out.size()>1)out+=',';
        out+=webservices::Quote(field.key)+":";
        if(field.type=="integer")out+=std::to_string(std::stoi(value));
        else if(field.type=="boolean")out+=value=="true"?"true":"false";
        else out+=webservices::Quote(value);
    }
    return out+"}";
}
void OfflineContext(){
    bool changed=policy.Refresh(manifest,values,installedGrants);
    if(changed){
        if(services)services->RevokeTransfers();
        if(pendingSave){DataReply(pendingSave->id,"permission_revoked",false);pendingSave.reset();}
        for(const auto& [id,action]:actions)
            endpoint->Reject(action.request,"permission_revoked","Permissions changed.");
        actions.clear();
        KillTimer(window,OfflineActionTimer);
    }
    if(!web)return;
    Eval(L"window.__zboxContext?.("+PublicContext()+L")");
    if(changed)Eval(L"window.__zboxLifecycle?.('capabilities',"+Wide(GrantsJSON())+L")");
    std::string next="{}";
    try{next=PublicSettings();}catch(...){/* Do not retain settings that are no longer available. */}
    if(changed||next!=settingsJSON){
        settingsJSON=next;
        Eval(L"window.__zboxLifecycle?.('settings',"+Wide(next)+L")");
    }
}
void IndexOfflinePackage(){
    const auto path=IoPath(root.parent_path()/L"record.json");
    auto size=std::filesystem::file_size(path);
    if(!size||size>8*1024*1024)throw std::runtime_error("package_changed");
    std::string bytes(static_cast<size_t>(size),'\0');
    std::ifstream input(path,std::ios::binary);
    if(!input.read(bytes.data(),bytes.size()))throw std::runtime_error("package_changed");
    JsonDocument doc(yyjson_read(bytes.data(),bytes.size(),0),yyjson_doc_free);
    if(!doc)throw std::runtime_error("package_changed");
    auto record=yyjson_doc_get_root(doc.get());
    if(Field(record,"id")!=manifest.id||Field(record,"version")!=manifest.version||
       Field(record,"source")!="local"||!yyjson_is_true(yyjson_obj_get(record,"installed"))||
       !yyjson_is_true(yyjson_obj_get(record,"enabled")))throw std::runtime_error("package_changed");
    // A stale host context may narrow the pinned consent, never widen it.
    auto allowed=yyjson_obj_get(yyjson_obj_get(record,"offline"),"grants");
    if(!yyjson_is_arr(allowed))throw std::runtime_error("package_changed");
    size_t i,n;yyjson_val* grant;
    yyjson_arr_foreach(allowed,i,n,grant)installedGrants.insert(JsonText(grant));
    auto files=yyjson_obj_get(record,"files");
    yyjson_val* file;
    yyjson_arr_foreach(files,i,n,file){
        if(!yyjson_is_false(yyjson_obj_get(file,"directory")))continue;
        auto name=Field(file,"path");
        auto length=yyjson_obj_get(file,"size");
        if(!yyjson_is_uint(length))throw std::runtime_error("package_changed");
        inventory.Add(name,static_cast<size_t>(yyjson_get_uint(length)));
    }
    if(inventory.Get(manifest.entry).name!=manifest.entry)throw std::runtime_error("package_changed");
    activationToken=Utf8(RandomPipeName());
}
HRESULT OfflineResource(ICoreWebView2WebResourceRequest* request,
        ICoreWebView2WebResourceRequestedEventArgs* args,const std::wstring& address){
    ComPtr<IStream> stream;
    std::wstring mime=L"application/octet-stream";
    try{
        LPWSTR raw{};const auto hr=request->get_Method(&raw);
        const bool get=SUCCEEDED(hr)&&raw&&std::wstring_view(raw)==L"GET";CoTaskMemFree(raw);
        if(!get||!policy.Active()||!address.starts_with(LocalOrigin))throw std::runtime_error("origin");
        auto name=offline::DecodePath(Utf8(address.substr(LocalOrigin.size())));
        const auto& resource=inventory.Get(name);
        const auto type=OfflineWebMimeType(resource.name);
        if(type.empty()||(type=="text/html"&&name!=manifest.entry))throw std::runtime_error("type");
        const auto path=IoPath(root/ValidatePluginRelativePath(resource.name,"resource"));
        auto length=resource.length;
        if(length>PluginExpandedLimit||length!=std::filesystem::file_size(path))throw std::runtime_error("size");
        std::vector<unsigned char> bytes(length);
        std::ifstream file(path,std::ios::binary);
        if(!file||(length&&!file.read(reinterpret_cast<char*>(bytes.data()),length)))throw std::runtime_error("read");
        mime=Wide(std::string(type));
        if(type.starts_with("text/"))mime+=L"; charset=utf-8";
        stream.Attach(SHCreateMemStream(bytes.data(),static_cast<UINT>(length)));
    }catch(...){stream.Reset();}
    std::wstring headers=L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nContent-Type: "+mime+
        L"\r\nX-DNS-Prefetch-Control: off\r\nReferrer-Policy: no-referrer\r\n"
        L"Permissions-Policy: camera=(), microphone=(), geolocation=(), display-capture=(), clipboard-read=(), clipboard-write=(), payment=(), usb=()\r\n"
        L"Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
        L"img-src 'self' data:; font-src 'self' data:; connect-src 'none'; worker-src 'none'; "
        L"frame-src 'none'; frame-ancestors 'none'; object-src 'none'; base-uri 'none'; form-action 'none'; manifest-src 'none'\r\n";
    ComPtr<ICoreWebView2WebResourceResponse> response;
    auto hr=environment->CreateWebResourceResponse(stream.Get(),stream?200:403,stream?L"OK":L"Blocked",headers.c_str(),&response);
    if(SUCCEEDED(hr))hr=args->put_Response(response.Get());
    if(FAILED(hr))Failed();
    return hr;
}
HRESULT RestrictOfflineView(ICoreWebView2Settings* settings){
    ComPtr<ICoreWebView2_22> view;
    ComPtr<ICoreWebView2Controller4> drop;
    ComPtr<ICoreWebView2Settings4> options;
    EventRegistrationToken token{};
    if(FAILED(web.As(&view))||FAILED(controller.As(&drop))||FAILED(settings->QueryInterface(IID_PPV_ARGS(&options)))||
       FAILED(options->put_AreDefaultContextMenusEnabled(FALSE))||FAILED(options->put_AreBrowserAcceleratorKeysEnabled(FALSE))||
       FAILED(options->put_IsPasswordAutosaveEnabled(FALSE))||FAILED(options->put_IsGeneralAutofillEnabled(FALSE))||
       FAILED(drop->put_AllowExternalDrop(FALSE)))return E_FAIL;
    if(FAILED(view->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>(
        [](ICoreWebView2*,ICoreWebView2DownloadStartingEventArgs* args){return args->put_Cancel(TRUE);}
    ).Get(),&token)))return E_FAIL;
    if(FAILED(view->add_LaunchingExternalUriScheme(Callback<ICoreWebView2LaunchingExternalUriSchemeEventHandler>(
        [](ICoreWebView2*,ICoreWebView2LaunchingExternalUriSchemeEventArgs* args){return args->put_Cancel(TRUE);}
    ).Get(),&token)))return E_FAIL;
    return view->AddWebResourceRequestedFilterWithRequestSourceKinds(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
        COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL);
}
void InvokeOfflineAction(const ControlMessage& request){
    if(!loaded||!policy.Active()||actions.size()>=32||actions.contains(request.id)){
        endpoint->Reject(request,"invalid_action","The page is not ready for this action.");return;
    }
    std::string arguments="{";
    for(const auto& [key,value]:request.values){
        if(arguments.size()>1)arguments+=',';
        arguments+=webservices::Quote(key)+":"+webservices::Quote(value);
    }
    auto script=L"window.__zboxInvoke({id:"+Quote(Wide(request.id))+L",action:"+Quote(Wide(request.action))+
                L",arguments:"+Wide(arguments)+L"}})";
    actions.emplace(request.id,PendingAction{request,GetTickCount64()+5000});
    if(!SetTimer(window,OfflineActionTimer,200,nullptr)||FAILED(web->ExecuteScript(script.c_str(),nullptr))){
        actions.erase(request.id);
        endpoint->Reject(request,"action_failed","Could not dispatch the action.");
    }
}
void ExpireOfflineActions(){
    for(auto it=actions.begin();it!=actions.end();){
        if(GetTickCount64()<it->second.deadline){++it;continue;}
        auto request=std::move(it->second.request);
        it=actions.erase(it);
        endpoint->Reject(request,"timeout","Action timed out.");
    }
    if(actions.empty())KillTimer(window,OfflineActionTimer);
}
void FinishOfflineAction(yyjson_val* object){
    auto item=actions.extract(Field(object,"id"));
    if(item.empty())return;
    auto& request=item.mapped().request;
    auto result=yyjson_obj_get(object,"values");
    try{
        policy.Authorize("action.result",false,GetTickCount64());
        if(!yyjson_is_true(yyjson_obj_get(object,"ok"))||!yyjson_is_obj(result))throw std::runtime_error("invalid_action_result");
        size_t i,n;yyjson_val *key,*value;
        std::map<std::string,std::string> output;
        yyjson_obj_foreach(result,i,n,key,value){
            if(!output.emplace(JsonText(key),JsonText(value)).second)throw std::runtime_error("invalid_action_result");
        }
        // NativeEndpoint also checks the result against the declared output keys.
        endpoint->Reply(request,std::move(output));
    }catch(...){endpoint->Reject(request,"invalid_action_result","The action failed or returned invalid output.");}
}
bool IsForeground(){return window==GetForegroundWindow()&&IsWindowVisible(window)&&!IsIconic(window)&&!saving;}
void ShowOfflineSave(){
    if(!pendingSave)return;
    auto job=std::move(*pendingSave);pendingSave.reset();
    saving=true;
    try{
        JsonDocument doc(yyjson_read(job.message.data(),job.message.size(),0),yyjson_doc_free);
        if(!doc||!policy.Allows("file.export"))throw std::runtime_error("permission_revoked");
        Services();
        auto keepAlive=services; // The native dialog can pump WM_DESTROY.
        DataReply(job.id,keepAlive->Call("file.save",yyjson_obj_get(yyjson_doc_get_root(doc.get()),"value")));
    }catch(const std::exception& e){DataError(job.id,e);}
    saving=false;
}
void OfflineMessage(yyjson_val* object,const std::string& bytes){
    if(yyjson_is_str(object)){
        if(JsonText(object)==activationToken)policy.Activate(IsForeground(),GetTickCount64());
        return;
    }
    auto kind=yyjson_obj_get(object,"type");
    if(!yyjson_is_str(kind))return;
    if(JsonText(kind)=="result"){
        if(bytes.size()<=65536)FinishOfflineAction(object);
        return;
    }
    auto id=yyjson_obj_get(object,"id");
    if(JsonText(kind)!="service"||!yyjson_is_uint(id))return;
    const auto request=yyjson_get_uint(id);
    try{
        const auto method=Field(object,"method");
        const auto value=yyjson_obj_get(object,"value");
        policy.Authorize(method,IsForeground(),GetTickCount64());
        const size_t limit=method=="clipboard.writeText"?24001000:method=="storage.writeText"?1024*1024:65536;
        if(bytes.size()>limit)throw std::runtime_error("too_large");
        std::string result="true";
        if(method=="capabilities.get")result=GrantsJSON();
        else if(method=="settings.read")result=PublicSettings();
        else if(method=="settings.open")endpoint->OpenSettings();
        else if(method=="lifecycle.setDirty"){
            if(!yyjson_is_bool(value))throw std::runtime_error("invalid_arguments");
            dirty=!manifest.web->readOnly&&yyjson_get_bool(value);
        }else if(method=="clipboard.writeText"){
            auto text=JsonText(value);
            if(text.size()>16000000)throw std::runtime_error("too_large");
            if(text.find('\0')!=text.npos)throw std::runtime_error("invalid_arguments");
            try{Clipboard(Wide(text));}catch(...){throw std::runtime_error("clipboard_failed");}
        }else if(method=="file.save"){
            // Never open a modal dialog inside a WebView2 callback.
            if(saving||pendingSave||!PostMessageW(window,SaveOfflineFile,0,0))throw std::runtime_error("busy");
            pendingSave=PendingSave{request,bytes};return;
        }else if(method=="storage.readText"||method=="storage.writeText"||method.starts_with("transfer."))
            result=Services().Call(method,value);
        else if(method!="lifecycle.ready")throw std::runtime_error("unsupported_capability");
        DataReply(request,result);
    }catch(const std::exception& e){DataError(request,e);}
}
