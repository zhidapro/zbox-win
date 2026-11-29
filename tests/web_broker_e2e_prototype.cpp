// Custom-scheme experiment only; not a product container or security sandbox.
#include <windows.h>
#include <shlwapi.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <wrl.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "web_json_fixture_policy.hpp"
#include "web_handle_fixture_resources.hpp"
#include "web_handle_broker_fixture.hpp"
#include <map>
#include "../src/plugin_install.hpp"
#include <algorithm>
#include <atomic>
#include <thread>
#include "web_json_fixture_bridge.hpp"
#include "web_json_fixture_navigation.hpp"
#ifdef ZBOX_TEST_SOURCE_KINDS
#include "web_source_filter.hpp"
#ifndef __ICoreWebView2_22_INTERFACE_DEFINED__
#error Source-kind fixture requires an SDK with ICoreWebView2_22.
#endif
#endif

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
namespace {
ComPtr<ICoreWebView2Environment> environment;
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> view;
std::wstring packageRoot,profileRoot,logPath;
bool failed=false;
bool Directory(const std::wstring& path);
int Supervisor(const std::wstring& fixtureRoot);
std::unique_ptr<zbox::InstalledPluginLease> installedLease;
std::filesystem::path installedData;
std::filesystem::path fixturePath;
std::unique_ptr<web_broker_fixture::Client> broker;
constexpr UINT ResourceDone=WM_APP+101;
struct ResourceTask {HWND owner=nullptr;ComPtr<ICoreWebView2WebResourceRequestedEventArgs> args;ComPtr<ICoreWebView2Deferral> deferral;std::wstring name;std::vector<BYTE> bytes;bool success=false;std::thread worker;};
std::map<ResourceTask*,std::unique_ptr<ResourceTask>> tasks;
web_handle_fixture::Resources resources;
void Trace(const char* event){if(logPath.empty())return;std::ofstream log(std::filesystem::path(logPath),std::ios::app);if(log)log<<event<<'\n';}
std::filesystem::path ExecutableDirectory(){std::vector<wchar_t> buf(32768);DWORD n=GetModuleFileNameW(nullptr,buf.data(),static_cast<DWORD>(buf.size()));if(!n||n>=buf.size())return {};return std::filesystem::path(std::wstring(buf.data(),n)).parent_path();}
bool PrepareFixture(const std::wstring& input){
    namespace fs=std::filesystem;fs::path root(input),exe=ExecutableDirectory();
    if(!root.is_absolute()||root!=root.lexically_normal()||root.parent_path()!=exe||root.filename().wstring().rfind(L"fixture-",0)!=0||!Directory(root.wstring()))return false;
    fixturePath=root;auto data=root/L"data",staging=root/L"staging",decoy=root/L"decoy",alias=root/L"alias";
    if(!Directory(data.wstring())||!Directory(staging.wstring())||!Directory(decoy.wstring())||GetFileAttributesW(alias.c_str())!=INVALID_FILE_ATTRIBUTES)return false;
    try{
        zbox::HostCompatibility host{"0.1.0","windows-x86_64",1};
        auto package=zbox::PreparePluginPackage(root/L"synthetic.zhplugin",staging,host,zbox::PackageSource::LocalImport);
        zbox::PluginInstaller::Install(package,data,host,zbox::InstallIntent::Install);
        zbox::PluginInstaller::SetEnabled(data,"example.synthetic-web",true);
        installedLease=std::make_unique<zbox::InstalledPluginLease>(zbox::PluginInstaller::AcquireForRun(data,"example.synthetic-web",host));
        installedData=data;
    }catch(...){return false;}
    auto original=data/L"plugins"/L"example.synthetic-web"/L"current";
    if(!Directory(original.wstring())||!CreateDirectoryW(alias.c_str(),nullptr)||!web_handle_fixture::Junction(alias,original))return false;
    if(!resources.Prepare(original,alias))return false;
    Trace("broker: lease_acquired_and_handles_pinned");return true;
}
std::wstring Env(const wchar_t* key){DWORD size=GetEnvironmentVariableW(key,nullptr,0);if(!size)return {};std::vector<wchar_t> buffer(size);return GetEnvironmentVariableW(key,buffer.data(),size)?buffer.data():L"";}
bool Directory(const std::wstring& path){if(path.size()<3||path[1]!=L':'||(path[2]!=L'\\'&&path[2]!=L'/'))return false;DWORD a=GetFileAttributesW(path.c_str());return a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY)&&!(a&FILE_ATTRIBUTE_REPARSE_POINT);}
void Fail(HWND window){failed=true;if(IsWindow(window))DestroyWindow(window);}
void FinishResource(ResourceTask* task){
    if(task->worker.joinable())task->worker.join();
    if(task->name==L"index.html")SetWindowTextW(task->owner,L"JSON brokered handle fixture");
    ComPtr<IStream> stream;int code=403;const wchar_t* reason=L"Blocked";std::wstring headers=L"Cache-Control: no-store\r\n";
    if(task->success){stream.Attach(SHCreateMemStream(task->bytes.data(),static_cast<UINT>(task->bytes.size())));if(stream){code=200;reason=L"OK";const wchar_t* mime=task->name==L"index.html"?L"text/html; charset=utf-8":task->name==L"icon.png"?L"image/png":std::filesystem::path(task->name).extension()==L".css"?L"text/css; charset=utf-8":L"application/javascript; charset=utf-8";headers+=L"Content-Type: ";headers+=mime;headers+=L"\r\nX-Content-Type-Options: nosniff\r\nContent-Security-Policy: default-src 'self'; connect-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; frame-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'\r\n";}}
    ComPtr<ICoreWebView2WebResourceResponse> response;HRESULT status=environment->CreateWebResourceResponse(stream.Get(),code,reason,headers.c_str(),&response);if(SUCCEEDED(status))status=task->args->put_Response(response.Get());task->deferral->Complete();
    std::ofstream log(std::filesystem::path(logPath),std::ios::app);if(log)log<<"child: resource="<<(code==200?std::filesystem::path(task->name).string():"blocked")<<" status="<<code<<" applied="<<(SUCCEEDED(status)?"yes":"no")<<'\n';
}
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_SIZE&&controller){RECT rect{};GetClientRect(window,&rect);controller->put_Bounds(rect);return 0;}
    if(message==ResourceDone){auto* pointer=reinterpret_cast<ResourceTask*>(lp);auto it=tasks.find(pointer);if(it!=tasks.end()){FinishResource(pointer);tasks.erase(it);}return 0;}
    if(message==WM_DESTROY){
        if(broker)broker->Cancel();for(auto& [pointer,task]:tasks){(void)pointer;if(task->worker.joinable())task->worker.join();task->deferral->Complete();}
        MSG stale{};while(PeekMessageW(&stale,window,ResourceDone,ResourceDone,PM_REMOVE)){}tasks.clear();
        if(controller)controller->Close();view.Reset();controller.Reset();environment.Reset();if(broker)broker->Close();Trace("child: closed");PostQuitMessage(failed?1:0);return 0;
    }
    return DefWindowProcW(window,message,wp,lp);
}
HRESULT ReplyResource(HWND window,ICoreWebView2WebResourceRequestedEventArgs* args){
    ComPtr<ICoreWebView2WebResourceRequest> request;LPWSTR uri=nullptr;auto status=args->get_Request(&request);if(SUCCEEDED(status)&&request)status=request->get_Uri(&uri);else status=E_FAIL;
    const wchar_t* name=SUCCEEDED(status)&&uri?JsonFixtureFile(uri):nullptr;std::wstring fileName=name?name:L"";CoTaskMemFree(uri);
    if(fileName==L"index.html"&&Env(L"ZBOX_WEB_DELAY_FIRST")==L"1"){SetWindowTextW(window,L"JSON broker fixture: REQUEST PENDING");Trace("child: index_request_pending");}
    auto task=std::make_unique<ResourceTask>();task->owner=window;task->args=args;task->name=fileName;status=args->GetDeferral(&task->deferral);if(FAILED(status))return status;
    auto raw=task.get();tasks.emplace(raw,std::move(task));
    try{raw->worker=std::thread([window,raw]{try{if(!raw->name.empty()){raw->bytes=broker->Fetch(raw->name);raw->success=true;}}catch(const zbox::ControlChannelError& e){raw->success=false;if(e.code=="cancelled")Trace("child: resource_cancelled");}catch(...){raw->success=false;}PostMessageW(window,ResourceDone,0,reinterpret_cast<LPARAM>(raw));});}
    catch(...){raw->deferral->Complete();tasks.erase(raw);return E_FAIL;}
    return S_OK;
}
HRESULT Configure(HWND window,ICoreWebView2Controller* created){
    controller=created;HRESULT result=controller->get_CoreWebView2(&view);if(FAILED(result))return result;
    ComPtr<ICoreWebView2Settings> settings;result=view->get_Settings(&settings);if(FAILED(result))return result;
    result=settings->put_IsWebMessageEnabled(FALSE);if(FAILED(result))return result;
    EventRegistrationToken token{};
    result=view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args)->HRESULT{LPWSTR uri=nullptr;HRESULT s=args->get_Uri(&uri);bool allowed=SUCCEEDED(s)&&uri&&std::wstring_view(uri)==L"zbox-test://package/index.html";CoTaskMemFree(uri);return allowed?S_OK:args->put_Cancel(TRUE);}).Get(),&token);if(FAILED(result))return result;
    result=view->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args)->HRESULT{return args->put_Cancel(TRUE);}).Get(),&token);if(FAILED(result))return result;
    result=view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* args)->HRESULT{return args->put_Handled(TRUE);}).Get(),&token);if(FAILED(result))return result;
    result=view->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>([](ICoreWebView2*,ICoreWebView2PermissionRequestedEventArgs* args)->HRESULT{return args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);}).Get(),&token);if(FAILED(result))return result;
    ComPtr<ICoreWebView2_4> v4;result=view.As(&v4);if(FAILED(result))return result;
    result=v4->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>([](ICoreWebView2*,ICoreWebView2DownloadStartingEventArgs* args)->HRESULT{return args->put_Cancel(TRUE);}).Get(),&token);if(FAILED(result))return result;
#ifdef ZBOX_TEST_SOURCE_KINDS
    ComPtr<ICoreWebView2_22> v22;
    result=RequireSourceFilter([&]{return view.As(&v22);},[&]{return v22->AddWebResourceRequestedFilterWithRequestSourceKinds(
        L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL);});
#else
    result=view->AddWebResourceRequestedFilter(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
#endif
    if(FAILED(result))return result;
    result=view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>([window](ICoreWebView2*,ICoreWebView2WebResourceRequestedEventArgs* args)->HRESULT{
        try {auto status=ReplyResource(window,args);if(FAILED(status))Fail(window);return status;}
        catch(...){Fail(window);return E_FAIL;}
    }).Get(),&token);if(FAILED(result))return result;
    RECT rect{};GetClientRect(window,&rect);result=controller->put_Bounds(rect);if(FAILED(result))return result;
    return view->AddScriptToExecuteOnDocumentCreated(kJsonFixtureBridge,
        Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>([window](HRESULT code,LPCWSTR id)->HRESULT{
            if(!IsWindow(window))return S_OK;
            const bool navigated=JsonFixtureAfterBridge(SUCCEEDED(code),id&&*id,[&]{return view&&SUCCEEDED(view->Navigate(L"zbox-test://package/index.html"));});
            if(!navigated)Fail(window);
            return S_OK;
        }).Get());
}
int Supervisor(const std::wstring& root){
    try{
        if(Env(L"ZBOX_WEB_SELFTEST").empty()&&!Directory(profileRoot)){Trace("broker: profile_invalid");return 2;}
        if(!PrepareFixture(root)){Trace("broker: prepare_failed");return 2;}
        auto name=zbox::RandomPipeName();auto pipe=zbox::CreateServerPipe(name);zbox::Handle job(CreateJobObjectW(nullptr,nullptr));if(!job)throw std::runtime_error("job");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;zbox::Check(SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)),"job limits");
        auto exe=ExecutableDirectory()/L"web-broker-e2e.exe";auto command=L"\""+exe.wstring()+L"\" --broker-child 1 --zbox-control-pipe \""+name+L"\" --zbox-parent-pid "+std::to_wstring(GetCurrentProcessId());
        STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION info{};zbox::Check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,exe.parent_path().c_str(),&startup,&info),"child spawn");
        zbox::Handle process(info.hProcess),thread(info.hThread);if(!AssignProcessToJobObject(job.get(),process.get())){TerminateProcess(process.get(),1);throw std::runtime_error("job assignment");}
        if(ResumeThread(thread.get())==static_cast<DWORD>(-1))throw std::runtime_error("resume");zbox::AcceptPipe(pipe.get(),info.dwProcessId);BOOL member=FALSE;zbox::Check(IsProcessInJob(process.get(),job.get(),&member),"job membership");if(!member)throw std::runtime_error("job identity");
        Trace(("broker: child_pid="+std::to_string(info.dwProcessId)).c_str());web_broker_fixture::Send(pipe.get(),{1,"bootstrap","bootstrap",{{"id","example.synthetic-web"},{"entry","index.html"}}});
        auto ready=web_broker_fixture::ReadOne(pipe.get());if(ready.action!="ready")throw std::runtime_error("ready");bool redirected=false;
        try{for(;;){auto request=web_broker_fixture::ReadOne(pipe.get(),nullptr,INFINITE);if(request.action!="resource.open"||request.values.size()!=1)throw std::runtime_error("invalid_request");
            auto resource=zbox::Wide(request.values.at("name"));HANDLE source=resources.FindHandle(resource);if(source==INVALID_HANDLE_VALUE)throw std::runtime_error("unknown_resource");
            if(!redirected){auto alias=fixturePath/L"alias",decoy=fixturePath/L"decoy";if(!RemoveDirectoryW(alias.c_str())||!CreateDirectoryW(alias.c_str(),nullptr)||!web_handle_fixture::Junction(alias,decoy))throw std::runtime_error("redirect");std::ifstream probe(alias/L"index.html",std::ios::binary);std::string text((std::istreambuf_iterator<char>(probe)),{});if(text!="SYNTHETIC DECOY index.html")throw std::runtime_error("decoy");redirected=true;Trace("broker: request_received_alias_redirected");if(Env(L"ZBOX_WEB_DELAY_FIRST")==L"1"){Trace("broker: request_pending_start");auto wait=WaitForSingleObject(process.get(),30000);if(wait==WAIT_OBJECT_0){Trace("broker: pending_child_exited");break;}if(wait!=WAIT_TIMEOUT)throw std::runtime_error("pending_wait");Trace("broker: request_pending_end");}}
            HANDLE remote{};zbox::Check(DuplicateHandle(GetCurrentProcess(),source,process.get(),&remote,0,FALSE,DUPLICATE_SAME_ACCESS),"duplicate handle");auto fields=web_broker_fixture::Identity(source);fields["handle"]=std::to_string(reinterpret_cast<uintptr_t>(remote));web_broker_fixture::Send(pipe.get(),{1,request.id,"resource.handle",fields});
        }}catch(const zbox::ControlChannelError& e){if(e.code!="peer_eof")Trace("broker: pipe_error");}catch(...){Trace("broker: service_error");}
        pipe.reset();if(WaitForSingleObject(process.get(),10000)!=WAIT_OBJECT_0)TerminateJobObject(job.get(),1);
        WaitForSingleObject(process.get(),5000);DWORD code=1;GetExitCodeProcess(process.get(),&code);TerminateJobObject(job.get(),0);
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};auto deadline=GetTickCount64()+5000;do{zbox::Check(QueryInformationJobObject(job.get(),JobObjectBasicAccountingInformation,&accounting,sizeof(accounting),nullptr),"job accounting");if(!accounting.ActiveProcesses)break;Sleep(20);}while(GetTickCount64()<deadline);
        if(accounting.ActiveProcesses){Trace("broker: job_not_empty");return 4;}Trace("broker: job_empty");
        installedLease.reset();try{zbox::PluginInstaller::SetEnabled(installedData,"example.synthetic-web",false);Trace("broker: lease_released");}catch(...){Trace("broker: lease_release_failed");return 4;}
        return static_cast<int>(code);
    }catch(...){Trace("broker: startup_failed");return 3;}
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    auto fixtureRoot=Env(L"ZBOX_WEB_FIXTURE_ROOT");profileRoot=Env(L"ZBOX_WEB_PROTOTYPE_PROFILE");logPath=Env(L"ZBOX_WEB_RESPONSE_LOG");
    if(zbox::Argument(L"--broker-child")!=L"1")return Supervisor(fixtureRoot);
    try{auto pipe=zbox::ConnectControlPipe(zbox::Argument(L"--zbox-control-pipe"),static_cast<DWORD>(std::stoul(zbox::Argument(L"--zbox-parent-pid"))));auto boot=web_broker_fixture::ReadOne(pipe.get());if(boot.action!="bootstrap"||boot.values!=std::map<std::string,std::string>{{"id","example.synthetic-web"},{"entry","index.html"}})return 3;web_broker_fixture::Send(pipe.get(),{1,"ready","ready",{}});broker=std::make_unique<web_broker_fixture::Client>(std::move(pipe));}
    catch(...){return 3;}
    if(Env(L"ZBOX_WEB_SELFTEST")==L"cancel"){
        std::atomic<bool> cancelled{false};std::thread worker([&]{try{(void)broker->Fetch(L"index.html");}catch(const zbox::ControlChannelError& e){cancelled=e.code=="cancelled";}catch(...){}});
        Sleep(300);broker->Cancel();worker.join();broker->Close();Trace(cancelled?"child: cancel_selftest_passed":"child: cancel_selftest_failed");return cancelled?0:3;
    }
    if(Env(L"ZBOX_WEB_SELFTEST")==L"idle"){
        try{bool ok=!broker->Fetch(L"index.html").empty();Sleep(11000);ok=ok&&!broker->Fetch(L"json.css").empty();Trace(ok?"child: idle_selftest_passed":"child: idle_selftest_failed");broker->Close();return ok?0:3;}catch(...){Trace("child: idle_selftest_failed");return 3;}
    }
    if(Env(L"ZBOX_WEB_SELFTEST")==L"1"){try{bool ok=true;for(const auto* name:web_handle_fixture::names){auto bytes=broker->Fetch(name);if(bytes.empty())ok=false;if(std::wstring_view(name)==L"index.html"){const std::string marker="JSON\xe5\x8a\xa9\xe6\x89\x8b";if(std::search(bytes.begin(),bytes.end(),marker.begin(),marker.end(),[](BYTE a,char b){return a==static_cast<unsigned char>(b);})==bytes.end())ok=false;}}Trace(ok?"child: selftest_passed":"child: selftest_failed");broker->Close();return ok?0:3;}catch(...){Trace("child: selftest_failed");return 3;}}
    if(!Directory(profileRoot)){Trace("child: profile_invalid");return 2;}
    HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(init))return 3;
    LPWSTR version=nullptr;HRESULT status=GetAvailableCoreWebView2BrowserVersionString(nullptr,&version);CoTaskMemFree(version);if(FAILED(status)){CoUninitialize();return 2;}
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=WindowProc;cls.lpszClassName=L"zBox.WebBrokerFixture";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&cls)){CoUninitialize();return 3;}
    HWND window=CreateWindowW(cls.lpszClassName,L"JSON brokered handle fixture",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,720,480,nullptr,nullptr,instance,nullptr);
    if(!window){CoUninitialize();return 3;}ShowWindow(window,show);UpdateWindow(window);
    auto options=Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    auto scheme=Microsoft::WRL::Make<CoreWebView2CustomSchemeRegistration>(L"zbox-test");
    if(!options||!scheme){DestroyWindow(window);CoUninitialize();return 3;}
    ComPtr<ICoreWebView2EnvironmentOptions4> options4;
    status=options.As(&options4);
    if(SUCCEEDED(status))status=scheme->put_TreatAsSecure(TRUE);
    if(SUCCEEDED(status))status=scheme->put_HasAuthorityComponent(TRUE);
    ICoreWebView2CustomSchemeRegistration* registrations[]={scheme.Get()};
    if(SUCCEEDED(status))status=options4->SetCustomSchemeRegistrations(1,registrations);
    if(FAILED(status)){DestroyWindow(window);CoUninitialize();return 3;}
    status=CreateCoreWebView2EnvironmentWithOptions(nullptr,profileRoot.c_str(),options.Get(),Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([window](HRESULT code,ICoreWebView2Environment* created)->HRESULT{
        if(!IsWindow(window))return S_OK;if(FAILED(code)||!created){Fail(window);return S_OK;}environment=created;
        HRESULT start=created->CreateCoreWebView2Controller(window,Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([window](HRESULT result,ICoreWebView2Controller* value)->HRESULT{
            if(!IsWindow(window)){if(value)value->Close();return S_OK;}if(FAILED(result)||!value||FAILED(Configure(window,value)))Fail(window);return S_OK;
        }).Get());if(FAILED(start))Fail(window);return S_OK;
    }).Get());if(FAILED(status))Fail(window);
    MSG message{};int received;while((received=GetMessageW(&message,nullptr,0,0))>0){TranslateMessage(&message);DispatchMessageW(&message);}
    int result=received<0?3:static_cast<int>(message.wParam);CoUninitialize();return result;
}
