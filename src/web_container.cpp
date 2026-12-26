#include "native_endpoint.hpp"
#include "light_app_titlebar.hpp"
#include "recovery_ui.hpp"
#include <objbase.h>
#include <shlwapi.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <wrl.h>
#include <fstream>
#include "yyjson.h"
#include "web_services.hpp"
#include "web_bridge.hpp"
#include "web_offline.hpp"
#include "plugin_package.hpp"
#include "web_offline_bridge.hpp"
#include "host_preferences.hpp"
#include "io_path.hpp"
#include "host_version.h"
#include "web_tools.hpp"
#include "network_assistant.hpp"
#include "computer_info.hpp"
#include "hot_news.hpp"
#include <shellapi.h>
#include "web_request.hpp"
#include <future>

using namespace zbox;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Callback;
namespace {
constexpr UINT Request=WM_APP+81,ParentClosed=WM_APP+82;
// Chromium resolves .localhost internally. The resources still come from the package handler.
constexpr std::wstring_view LocalOrigin=L"https://zbox.localhost/";
constexpr int Header=ui::LightAppTitleBar::Height;
HWND window{};
ui::LightAppTitleBar titleBar;
PluginManifest manifest;
bool Offline(){return manifest.schemaVersion==3;}
std::filesystem::path root;
std::wstring entryURL;
std::unique_ptr<NativeEndpoint> endpoint;
std::unique_ptr<ControlMessage> opening;
ComPtr<ICoreWebView2Environment> environment;
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> web;
std::map<std::string,std::string> values;
ui::ReminderContext appearance;
bool loaded=false,visible=false,dirty=false;
std::shared_ptr<webservices::Services> services;
struct ImageJob {uint64_t id;std::stop_source stop;std::future<webservices::ImageDownload> result;};
std::vector<ImageJob> imageJobs;
struct TextJob {uint64_t id;std::stop_source stop;std::future<webservices::TextDownload> result;};
std::vector<TextJob> textJobs;
bool sized=false;
std::filesystem::path Business(){auto it=values.find("dataRoot");if(it==values.end()||it->second.empty())throw std::runtime_error("storage_unavailable");return std::filesystem::path(Wide(it->second))/L"business"/Wide(manifest.id);}
std::filesystem::path DefaultArchiveParent(){
    wchar_t home[32768]{};
    if(!GetEnvironmentVariableW(L"USERPROFILE",home,32768))throw std::runtime_error("storage_unavailable");
    return std::filesystem::path(home)/L"zBox";
}
webservices::Services& Services(){
    if(!services)services=std::make_shared<webservices::Services>(window,manifest,Business(),Offline()?std::filesystem::path{}:DefaultArchiveParent());
    return *services;
}
void WindowSize(){if(sized)return;sized=true;auto dpi=GetDpiForWindow(window);auto options=manifest.web.value_or(PluginManifest::Web{});MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor);auto work=monitor.rcWork;int width=MulDiv(options.width,dpi,96),height=MulDiv(options.height+Header,dpi,96),x=work.left,y=work.top;if(manifest.web){RECT outer{},client{};GetWindowRect(window,&outer);GetClientRect(window,&client);width+=outer.right-outer.left-client.right;height+=outer.bottom-outer.top-client.bottom;}UINT savedDpi{};try{std::ifstream file(Business()/L"web-window.txt");if(file>>x>>y>>width>>height>>savedDpi&&savedDpi){width=MulDiv(width,dpi,savedDpi);height=MulDiv(height,dpi,savedDpi);}else{if(options.initialHeightFraction>0)height=std::max(MulDiv(options.minimumHeight+Header,dpi,96),static_cast<int>((work.bottom-work.top)*options.initialHeightFraction));x=work.left+(work.right-work.left-width)/2;y=work.top+(work.bottom-work.top-height)/2;}}catch(...){}width=std::min(width,static_cast<int>(work.right-work.left));height=std::min(height,static_cast<int>(work.bottom-work.top));x=std::clamp(x,static_cast<int>(work.left),static_cast<int>(work.right)-width);y=std::clamp(y,static_cast<int>(work.top),static_cast<int>(work.bottom)-height);SetWindowPos(window,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE);}
void RememberWindow(){if(!sized||IsIconic(window)||IsZoomed(window))return;try{auto business=Business();std::filesystem::create_directories(business);RECT r{};GetWindowRect(window,&r);std::ofstream file(business/L"web-window.txt");file<<r.left<<' '<<r.top<<' '<<r.right-r.left<<' '<<r.bottom-r.top<<' '<<GetDpiForWindow(window);}catch(...){}}
void LayoutContent(){if(controller){RECT bounds{};GetClientRect(window,&bounds);bounds.top=Scale(window,Header);controller->put_Bounds(bounds);}}
std::wstring Quote(const std::wstring& value){std::wstring out=L"\"";for(auto c:value){if(c==L'"'||c==L'\\'){out+=L'\\';out+=c;}else if(c<32){wchar_t b[7];swprintf_s(b,L"\\u%04x",c);out+=b;}else out+=c;}return out+L'"';}
void Eval(const std::wstring& script){if(web)web->ExecuteScript(script.c_str(),nullptr);}
void OfflineContext();
void TranslationContext();
void TranslationOpened();
void Context(){
    appearance=ui::ContextFromValues(values);ui::ThemeWindow(window,appearance);
    EnumThreadWindows(GetCurrentThreadId(),[](HWND candidate,LPARAM){wchar_t type[64]{};GetClassNameW(candidate,type,64);if(GetWindow(candidate,GW_OWNER)==window&&std::wstring_view(type)==ui::RecoveryWindowClass)SendMessageW(candidate,ui::ReminderContextChanged,0,reinterpret_cast<LPARAM>(&appearance));return TRUE;},0);
    if(manifest.icon){ui::UseLightAppIcon(root/ui::ManifestIcon(manifest,appearance));ui::ApplyLightAppIcon(window,appearance);}
    SetWindowTextW(window,appearance.english?(manifest.web&&!manifest.web->englishTitle.empty()?Wide(manifest.web->englishTitle):ui::Localize(Wide(manifest.name),true)).c_str():Wide(manifest.name).c_str());
    titleBar.SetAppearance(appearance);
    if(Offline()){
        OfflineContext();
        auto locale=manifest.locales.find(appearance.english?"en":"zh-CN");
        if(locale!=manifest.locales.end()&&!locale->second.name.empty()&&
           (!appearance.english||manifest.web->englishTitle.empty()))SetWindowTextW(window,Wide(locale->second.name).c_str());
        return;
    }
    auto indent=values.contains("jsonIndent")?values.at("jsonIndent"):"2";
    auto icon=manifest.icon?ui::ManifestIcon(manifest,appearance).generic_wstring():L"";
    Eval(L"window.__zboxContext?.({skin:"+Quote(Wide(values["skin"]))+L",theme:"+Quote(ui::IsDark(appearance)?L"dark":L"light")+L",language:"+Quote(appearance.english?L"en":L"zh")+L",jsonIndent:"+Quote(Wide(indent))+L",icon:"+Quote(std::wstring(LocalOrigin)+icon)+L"})");
    TranslationContext();
}
void Opened(){KillTimer(window,1);Context();WindowSize();ShowWindow(window,IsIconic(window)?SW_RESTORE:SW_SHOW);SetForegroundWindow(window);if(controller)controller->put_IsVisible(TRUE);if(controller)controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);if(!visible){visible=true;endpoint->Usage("main",true);}if(opening){
        if(Offline())Eval(L"window.__zboxLifecycle?.('open',{id:"+Quote(Wide(opening->id))+L",readClipboard:false})");
        else TranslationOpened();
        auto action=std::find_if(manifest.actions.begin(),manifest.actions.end(),[](const auto& a){return a.id=="open";});std::map<std::string,std::string> result;if(action!=manifest.actions.end()&&action->output.contains("status"))result["status"]="opened";endpoint->Reply(*opening,result);opening.reset();}}
void Failed(){KillTimer(window,1);if(Offline()&&!loaded)dirty=false;if(opening){endpoint->Reject(*opening,"web_runtime_failed","Could not start the WebView2 light app. Install or repair Microsoft Edge WebView2 Runtime and retry.");opening.reset();}PostMessageW(window,WM_CLOSE,0,0);}
void ShowError(HWND owner,const std::exception& error){
    auto detail=Wide(error.what());
    ui::ConfirmReminder(owner,{{L"操作失败",detail,L"",L"",L"返回"},{L"Operation failed",detail,L"",L"Back"}},appearance);
}
bool AllowClose(){
    if(manifest.id=="official.prompt-library"&&dirty)
        return ui::ConfirmReminder(window,{{L"放弃未保存的更改？",L"关闭后，当前编辑的内容将丢失。",L"",L"放弃并关闭",L"继续编辑"},
            {L"Discard unsaved changes?",L"Closing the window will discard your edits.",L"",L"Discard and close",L"Keep editing"}},appearance);
    if((manifest.web&&manifest.web->readOnly)||!dirty||!manifest.preparesClose.value_or(false)||values["closeReminder"]!="true")return true;return ui::ConfirmReminder(window,{{L"关闭当前窗口？",L"关闭后，当前输入将被清空且无法恢复。",L"可在轻应用设置中关闭此提醒。",L"放弃并关闭",L"继续编辑"},{L"Close this window?",L"Closing clears your current input. It cannot be restored.",L"You can turn off this reminder in the light app’s settings.",L"Discard and close",L"Keep editing"}},appearance);}

void Clipboard(const std::wstring& text){
    Check(OpenClipboard(window),"clipboard_open");struct Close{~Close(){CloseClipboard();}} close;
    auto memory=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t));Check(memory!=nullptr,"clipboard_allocate");auto data=GlobalLock(memory);if(!data){GlobalFree(memory);throw std::runtime_error("clipboard_lock");}memcpy(data,text.c_str(),(text.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);
    if(!EmptyClipboard()||!SetClipboardData(CF_UNICODETEXT,memory)){GlobalFree(memory);throw std::runtime_error("clipboard_write");}
}
void DataReply(uint64_t id,const std::string& json,bool success=true){Eval(L"window.__zboxDataReply("+std::to_wstring(id)+L","+Wide(success?"{\"ok\":true,\"value\":"+json+"}":"{\"ok\":false,\"code\":"+webservices::Quote(json)+"}")+L")");}
void DataError(uint64_t id,const std::exception& error){std::string code=error.what();const std::vector<std::string> known={"invalid_text","unsupported_capability","busy","permission_revoked","too_large","configuration_changed","credential_missing","invalid_configuration","invalid_name","invalid_url","invalid_model","invalid_parameters","cancelled","archive_missing","archive_revision_changed","archive_resource_missing","directory_unavailable","destination_exists","nested_destination","migration_verification_failed","transfer_failed","image_download_failed","permission_denied","invalid_arguments","clipboard_failed","unsafe_entry","storage_unavailable","network_failed","quota_exceeded","invalid_filename","file_export_failed","directory_not_selected"};if(std::find(known.begin(),known.end(),code)==known.end())code=Offline()?"io_error":"archive_failed";DataReply(id,code,false);}
// Each batch reads one locked snapshot. Requests arriving during that read get a fresh one.
std::future<std::string> articleList;
std::stop_source articleListStop;
std::vector<uint64_t> listingIDs,waitingListIDs;
void StartArticleList(){
    auto task=std::async(std::launch::async,[app=manifest,business=Business(),parent=DefaultArchiveParent(),stop=articleListStop.get_token()]{
        webservices::Services reader(nullptr,app,business,parent);
        return reader.ListArticles(stop);
    });
    articleList=std::move(task);
    listingIDs.swap(waitingListIDs);
    SetTimer(window,4,15,nullptr);
}
void QueueArticleList(uint64_t id){
    if(std::find(manifest.capabilities.begin(),manifest.capabilities.end(),"archive.manage")==manifest.capabilities.end())throw std::runtime_error("permission_denied");
    if(waitingListIDs.size()>=256)throw std::runtime_error("busy");
    waitingListIDs.push_back(id);
    if(!articleList.valid())try{StartArticleList();}catch(...){waitingListIDs.pop_back();throw;}
}
void PollArticleList(){
    if(!articleList.valid()||articleList.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
    try{auto result=articleList.get();for(auto id:listingIDs)DataReply(id,result);}
    catch(const std::exception& e){for(auto id:listingIDs)DataError(id,e);}
    listingIDs.clear();
    if(!waitingListIDs.empty())try{StartArticleList();return;}
    catch(const std::exception& e){for(auto id:waitingListIDs)DataError(id,e);waitingListIDs.clear();}
    KillTimer(window,4);
}

#include "web_offline.inc"
#include "web_translation.inc"
#include "web_tools.inc"
HRESULT Configure(ICoreWebView2Controller* value){
    controller=value;
    if(FAILED(controller->get_CoreWebView2(&web))||!web)return E_FAIL;
    LayoutContent();
    ComPtr<ICoreWebView2Settings> settings;
    if(FAILED(web->get_Settings(&settings))||!settings)return E_FAIL;
    settings->put_AreDevToolsEnabled(FALSE);settings->put_IsStatusBarEnabled(FALSE);
    settings->put_AreDefaultScriptDialogsEnabled(FALSE);settings->put_AreHostObjectsAllowed(FALSE);
    EventRegistrationToken token{};
    auto setup=web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args){
        // Reloading would bypass the host's draft confirmation and reset running checks.
        LPWSTR uri{};args->get_Uri(&uri);
        args->put_Cancel(!uri||entryURL!=uri||(loaded&&(Offline()||webtools::BuiltIn(manifest.id))));
        CoTaskMemFree(uri);return S_OK;
    }).Get(),&token);
    if(FAILED(setup))return setup;
    setup=web->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args){args->put_Cancel(TRUE);return S_OK;}).Get(),&token);
    if(FAILED(setup))return setup;
    setup=web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* args){args->put_Handled(TRUE);return S_OK;}).Get(),&token);
    if(FAILED(setup))return setup;
    setup=web->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>([](ICoreWebView2*,ICoreWebView2PermissionRequestedEventArgs* args){args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);return S_OK;}).Get(),&token);
    if(FAILED(setup))return setup;
    const bool editorWorker=manifest.id=="official.json"||manifest.id=="official.diff";
    ComPtr<ICoreWebView2_22> sourceFilter;
    const auto filter=Offline()?RestrictOfflineView(settings.Get()):editorWorker&&SUCCEEDED(web.As(&sourceFilter))
        ?sourceFilter->AddWebResourceRequestedFilterWithRequestSourceKinds(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL)
        :web->AddWebResourceRequestedFilter(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    if(FAILED(filter))return filter;
    const auto handler=web->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>([](ICoreWebView2*,ICoreWebView2WebResourceRequestedEventArgs* args){
        ComPtr<ICoreWebView2WebResourceRequest> request;args->get_Request(&request);LPWSTR uri{};request->get_Uri(&uri);std::wstring address=uri?uri:L"";CoTaskMemFree(uri);
        if(Offline())return OfflineResource(request.Get(),args,address);
        const bool textEditor=manifest.id=="official.json"||manifest.id=="official.sql";
        const bool imageExport=!textEditor&&std::find(manifest.capabilities.begin(),manifest.capabilities.end(),"file.export")!=manifest.capabilities.end();
        const bool wasm=imageExport||manifest.id=="official.sql";
        const bool editorWorker=manifest.id=="official.json"||manifest.id=="official.diff";
        if(imageExport&&address.starts_with(L"blob:")&&std::wstring_view(address).substr(5).starts_with(LocalOrigin))return S_OK;
        ComPtr<IStream> stream;std::wstring mime;int status=403;
        try{if(!address.starts_with(LocalOrigin))throw std::runtime_error("origin");auto name=Utf8(address.substr(LocalOrigin.size()));auto relative=ValidatePluginRelativePath(name,"resource");auto extension=relative.extension().string();
            if(extension==".html")mime=L"text/html; charset=utf-8";else if(extension==".js")mime=L"application/javascript; charset=utf-8";else if(extension==".css")mime=L"text/css; charset=utf-8";else if(extension==".png")mime=L"image/png";else throw std::runtime_error("type");
            auto path=root/relative;auto size=std::filesystem::file_size(path);if(size>16000000)throw std::runtime_error("size");std::ifstream input(path,std::ios::binary);std::vector<char> bytes(static_cast<size_t>(size));if(!input.read(bytes.data(),bytes.size()))throw std::runtime_error("read");stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()),static_cast<UINT>(bytes.size())));if(stream)status=200;
        }catch(...){}
        auto rich=std::find(manifest.capabilities.begin(),manifest.capabilities.end(),"archive.manage")!=manifest.capabilities.end();
        std::wstring headers=L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nContent-Type: "+mime+L"\r\nContent-Security-Policy: default-src 'none'; script-src 'self'"+(wasm?std::wstring(L" 'wasm-unsafe-eval'"):L"")+L"; style-src 'self'"+(rich?std::wstring(L" 'unsafe-inline'"):L"")+L"; img-src 'self' data:"+((rich||imageExport)?std::wstring(L" blob:"):L"")+L"; connect-src 'none'; frame-src 'none'; worker-src "+(imageExport?std::wstring(L"blob:"):editorWorker?std::wstring(L"'self'"):std::wstring(L"'none'"))+L"; object-src 'none'; base-uri 'none'; form-action 'none'\r\n";
        ComPtr<ICoreWebView2WebResourceResponse> response;environment->CreateWebResourceResponse(stream.Get(),status,status==200?L"OK":L"Blocked",headers.c_str(),&response);args->put_Response(response.Get());return S_OK;
    }).Get(),&token);
    if(FAILED(handler))return handler;
    setup=web->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>([](ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs* args){
        LPWSTR source{};args->get_Source(&source);
        const bool trusted=source&&(Offline()?offline::IsEntrySource(source,entryURL):entryURL==source);
        CoTaskMemFree(source);if(!trusted)return S_OK;
        LPWSTR json{};args->get_WebMessageAsJson(&json);if(!json)return S_OK;auto bytes=Utf8(json);CoTaskMemFree(json);if(bytes.size()>24001000)return S_OK;
        auto doc=yyjson_read(bytes.data(),bytes.size(),0);if(!doc)return S_OK;auto obj=yyjson_doc_get_root(doc);
        if(Offline()){
            try{OfflineMessage(obj,bytes);}catch(...){/* Invalid unsolicited data has no reply target. */}
            yyjson_doc_free(doc);return S_OK;
        }
        auto type=yyjson_obj_get(obj,"type");std::string kind=yyjson_is_str(type)?yyjson_get_str(type):"";
        if(kind=="dirty"){auto v=yyjson_obj_get(obj,"value");if(yyjson_is_bool(v))dirty=yyjson_get_bool(v);}
        else if(kind=="service"&&bytes.size()<=65536){auto id=yyjson_obj_get(obj,"id"),method=yyjson_obj_get(obj,"method"),value=yyjson_obj_get(obj,"value");if(yyjson_is_uint(id)&&yyjson_is_str(method)){auto requestID=yyjson_get_uint(id);std::string name=yyjson_get_str(method);try{if(ToolService(requestID,name,value)||TranslationService(requestID,name,value)){}else if(name=="settings.open"){if(std::find(manifest.capabilities.begin(),manifest.capabilities.end(),name)==manifest.capabilities.end())throw std::runtime_error("permission_denied");endpoint->OpenSettings();DataReply(requestID,"true");}else if(name=="network.fetch"){
            auto url=yyjson_obj_get(value,"url");if(std::find(manifest.capabilities.begin(),manifest.capabilities.end(),name)==manifest.capabilities.end()||!manifest.web||!yyjson_is_str(url))throw std::runtime_error("permission_denied");
            auto address=std::string(yyjson_get_str(url),yyjson_get_len(url));if(!AllowsWebURL(*manifest.web,address))throw std::runtime_error("permission_denied");if(textJobs.size()+imageJobs.size()>=8)throw std::runtime_error("network_failed");
            std::stop_source stop;auto token=stop.get_token();textJobs.push_back({requestID,std::move(stop),std::async(std::launch::async,[address,token]{try{return webservices::FetchText(address,token);}catch(...){throw std::runtime_error("network_failed");}})});SetTimer(window,2,50,nullptr);
        }else if(name=="network.image"){if(std::find(manifest.capabilities.begin(),manifest.capabilities.end(),name)==manifest.capabilities.end())throw std::runtime_error("permission_denied");auto url=yyjson_obj_get(value,"url");if(!yyjson_is_str(url)||yyjson_get_len(url)>8192)throw std::runtime_error("invalid_arguments");if(imageJobs.size()>=4)throw std::runtime_error("image_download_failed");auto address=std::string(yyjson_get_str(url),yyjson_get_len(url));std::stop_source stop;auto token=stop.get_token();imageJobs.push_back({requestID,std::move(stop),std::async(std::launch::async,[address,token]{ComApartment apartment;return webservices::DownloadImage(address,token);})});SetTimer(window,2,50,nullptr);}else if(name=="archive.list")QueueArticleList(requestID);else DataReply(requestID,Services().Call(name,value));}catch(const std::exception& error){try{std::ofstream log(Business()/L"last-service-error.txt",std::ios::binary);log<<name<<": "<<std::string(error.what()).substr(0,1024);}catch(...){}DataError(requestID,error);}}}
        else if(kind=="copy"){auto id=yyjson_obj_get(obj,"id"),text=yyjson_obj_get(obj,"text");bool ok=false;if(yyjson_is_uint(id)&&yyjson_is_str(text)&&yyjson_get_len(text)<=16000000&&std::find(manifest.capabilities.begin(),manifest.capabilities.end(),"clipboard.writeText")!=manifest.capabilities.end()){try{auto content=Wide(std::string(yyjson_get_str(text),yyjson_get_len(text)));if(content.size()<=4000000){Clipboard(content);ok=true;}}catch(...){} }if(yyjson_is_uint(id))Eval(L"window.__zboxReply("+std::to_wstring(yyjson_get_uint(id))+L","+(ok?L"true":L"false")+L")");}
        yyjson_doc_free(doc);return S_OK;
    }).Get(),&token);
    if(FAILED(setup))return setup;
    setup=web->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>([](ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs* args){
        if(loaded&&(Offline()||webtools::BuiltIn(manifest.id)))return S_OK; // A cancelled reload leaves the live document intact.
        BOOL ok{};args->get_IsSuccess(&ok);ComPtr<ICoreWebView2NavigationCompletedEventArgs2> details;int status=0;if(SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&details))))details->get_HttpStatusCode(&status);if(!ok||status!=200){Failed();return S_OK;}
        if(Offline()){
            const auto check=L"window.__zboxOffline===true && window.__zboxStartupFailed===false && window.toolbox?.bridgeVersion===1 && typeof window.toolbox.getContext==='function'";
            const auto hr=web->ExecuteScript(check,Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                [](HRESULT status,LPCWSTR result){
                    if(FAILED(status)||!result||std::wstring_view(result)!=L"true"||!policy.Active())Failed();
                    else{loaded=true;Opened();}
                    return S_OK;
                }).Get());
            if(FAILED(hr))Failed();
        }else{loaded=true;Opened();}
        return S_OK;}).Get(),&token);
    if(FAILED(setup))return setup;
    setup=web->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>([](ICoreWebView2*,ICoreWebView2ProcessFailedEventArgs*){Failed();return S_OK;}).Get(),&token);
    if(FAILED(setup))return setup;
    std::wstring offlineScript;
    if(Offline())offlineScript=std::wstring(OfflineWebSDK)+L"("+Quote(Wide(activationToken))+L","+PublicContext()+L")";
    return web->AddScriptToExecuteOnDocumentCreated(Offline()?offlineScript.c_str():WebServiceSDK,Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>([](HRESULT hr,LPCWSTR){if(FAILED(hr)||FAILED(web->Navigate(entryURL.c_str())))Failed();return S_OK;}).Get());
}
void Start(){SetTimer(window,1,20000,nullptr);
    auto profile=Business()/L"webview2-profile";
    std::error_code profileError;
    std::filesystem::create_directories(IoPath(profile),profileError);
    if(profileError){Failed();return;}
    auto options=Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    auto fixedRuntime=ExeDirectory()/L"WebView2Runtime";
    auto hr=CreateCoreWebView2EnvironmentWithOptions(std::filesystem::is_regular_file(fixedRuntime/L"msedgewebview2.exe")?fixedRuntime.c_str():nullptr,profile.c_str(),options.Get(),Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT result,ICoreWebView2Environment* env){
        if(FAILED(result)||!env){Failed();return S_OK;}environment=env;ComPtr<ICoreWebView2Environment10> extended;if(FAILED(environment.As(&extended))){Failed();return S_OK;}ComPtr<ICoreWebView2ControllerOptions> options;
        if(FAILED(extended->CreateCoreWebView2ControllerOptions(&options))||!options||
           FAILED(options->put_IsInPrivateModeEnabled(TRUE))){Failed();return S_OK;}
        auto hr=extended->CreateCoreWebView2ControllerWithOptions(window,options.Get(),Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([](HRESULT result,ICoreWebView2Controller* value){if(FAILED(result)||!value||FAILED(Configure(value)))Failed();return S_OK;}).Get());if(FAILED(hr))Failed();return S_OK;
    }).Get());if(FAILED(hr))Failed();
}
LRESULT CALLBACK Proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp){
    try{
        if(auto result=titleBar.Message(message,wp,lp))return *result;
        if(message==Request){
            auto request=endpoint->Take(lp);
            if(request->action=="context"){
                values=request->values;Context();
            }else if(request->action=="prepareClose")endpoint->PreparedClose(*request,AllowClose());
            else if(request->action=="stop"){if(endpoint->Reply(*request))DestroyWindow(hwnd);}
            else if(request->action=="open"){
                if(Offline()&&!policy.Active()){
                    endpoint->Reject(*request,"permission_revoked","Missing offline policy.");return 0;
                }
                opening=std::move(request);
                if(loaded){
                    if(Offline())Eval(L"window.__zboxLifecycle?.('resume')");
                    Opened();
                }else Start();
            }else if(Offline())InvokeOfflineAction(*request);
            else endpoint->Reject(*request,"unsupported_action","Action is not supported by this container.");
            return 0;
        }
        if(message==WM_ACTIVATE&&LOWORD(wp)==WA_INACTIVE&&Offline())policy.Blur();
        if(message==SaveOfflineFile&&Offline()){ShowOfflineSave();return 0;}
        if(message==WM_TIMER&&wp==OfflineActionTimer&&Offline()){ExpireOfflineActions();return 0;}
        if(message==WM_TIMER&&wp==5){PollTools();return 0;}
        if(message==WM_TIMER&&wp==4){PollArticleList();return 0;}
        if(message==WM_TIMER&&wp==3){TranslationPoll();return 0;}
        if(message==WM_TIMER&&wp==1){Failed();return 0;}
        if(message==WM_TIMER&&wp==2){for(auto it=imageJobs.begin();it!=imageJobs.end();){if(it->result.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready){++it;continue;}try{auto result=it->result.get();DataReply(it->id,Services().Insert(std::move(result.bytes),result.mime));}catch(const std::exception& error){DataError(it->id,error);}it=imageJobs.erase(it);}for(auto it=textJobs.begin();it!=textJobs.end();){if(it->result.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready){++it;continue;}try{auto result=it->result.get();DataReply(it->id,"{\"status\":"+std::to_string(result.status)+",\"text\":"+webservices::Quote(result.text)+"}");}catch(const std::exception& error){DataError(it->id,error);}it=textJobs.erase(it);}if(imageJobs.empty()&&textJobs.empty())KillTimer(window,2);return 0;}
        if(message==ParentClosed){DestroyWindow(hwnd);return 0;}
        if(message==WM_CLOSE){if(AllowClose())DestroyWindow(hwnd);return 0;}
        if(message==WM_SIZE){LayoutContent();return 0;}
        if(message==WM_TIMECHANGE){Eval(L"window.__zboxLifecycle?.('clockChanged')");return 0;}
        if(message==WM_POWERBROADCAST&&(wp==PBT_APMRESUMEAUTOMATIC||wp==PBT_APMRESUMESUSPEND)){Eval(L"window.__zboxLifecycle?.('resume')");return TRUE;}
        if(message==WM_EXITSIZEMOVE){RememberWindow();return 0;}
        if(message==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);titleBar.Paint(dc);EndPaint(hwnd,&ps);return 0;}
        if(message==WM_ERASEBKGND)return 1;
        if(message==WM_GETMINMAXINFO){auto info=reinterpret_cast<MINMAXINFO*>(lp);auto options=manifest.web.value_or(PluginManifest::Web{});RECT outer{},client{};GetWindowRect(hwnd,&outer);GetClientRect(hwnd,&client);int extraX=manifest.web?outer.right-outer.left-client.right:0,extraY=manifest.web?outer.bottom-outer.top-client.bottom:0;info->ptMinTrackSize={Scale(hwnd,options.minimumWidth)+extraX,Scale(hwnd,options.minimumHeight+Header)+extraY};return 0;}
        if(message==WM_DPICHANGED){auto rect=reinterpret_cast<RECT*>(lp);SetWindowPos(hwnd,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER);LayoutContent();return 0;}
        if(message==WM_SETTINGCHANGE||message==WM_THEMECHANGED){Context();return 0;}
        if(message==WM_SETFOCUS&&controller){controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);return 0;}
        if(message==WM_DESTROY){if(Offline()&&services)services->RevokeTransfers();StopTools();articleListStop.request_stop();if(articleList.valid())articleList.wait();TranslationStop();RememberWindow();for(auto& job:textJobs)job.stop.request_stop();textJobs.clear();for(auto& job:imageJobs)job.stop.request_stop();imageJobs.clear();services.reset();if(visible)endpoint->Usage("main",false);if(controller)controller->Close();web.Reset();controller.Reset();environment.Reset();PostQuitMessage(0);return 0;}
    }catch(const std::exception& error){ShowError(hwnd,error);}
    return DefWindowProcW(hwnd,message,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
    try{ComApartment apartment;SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);if(!NativeEndpoint::Requested())return 1;
        root=Argument(L"--zbox-web-root");if(!root.is_absolute())return 1;
        std::ifstream file(IoPath(root/L"manifest.json"),std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(file)),{});
        file.close();
        const bool local=Argument(L"--zbox-web-source")==L"local";
        manifest=ReadPluginManifest(text,{ZBOX_HOST_VERSION,"windows-x86_64",1},
            local?PackageSource::LocalImport:PackageSource::Bundled,root);
        if(manifest.runtime!="web"||Offline()!=local)return 1;
        if(Offline())IndexOfflinePackage();
        entryURL=Offline()?OfflineURL(manifest.entry):std::wstring(LocalOrigin)+Wide(manifest.entry);
        WNDCLASSW cls{};cls.lpfnWndProc=Proc;cls.hInstance=instance;cls.lpszClassName=L"zBoxWebContainer";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
        auto dpi=GetDpiForSystem();RECT rect{0,0,MulDiv(1080,dpi,96),MulDiv(804,dpi,96)};
        window=CreateWindowExW(WS_EX_TOOLWINDOW,cls.lpszClassName,Wide(manifest.name).c_str(),WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,instance,nullptr);Check(window!=nullptr,"web_window");titleBar.Attach(window,[]{endpoint->OpenSettings();});endpoint=std::make_unique<NativeEndpoint>(window,Request,ParentClosed,manifest);auto code=MessageLoop();endpoint.reset();return code;
    }catch(const std::exception& error){ShowError(nullptr,error);return 1;}
}
