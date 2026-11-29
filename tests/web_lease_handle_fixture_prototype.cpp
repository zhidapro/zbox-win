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
std::unique_ptr<zbox::InstalledPluginLease> installedLease;
std::filesystem::path installedData;
web_handle_fixture::Resources resources;
void Trace(const char* event){if(logPath.empty())return;std::ofstream log(std::filesystem::path(logPath),std::ios::app);if(log)log<<event<<'\n';}
std::filesystem::path ExecutableDirectory(){std::vector<wchar_t> buf(32768);DWORD n=GetModuleFileNameW(nullptr,buf.data(),static_cast<DWORD>(buf.size()));if(!n||n>=buf.size())return {};return std::filesystem::path(std::wstring(buf.data(),n)).parent_path();}
bool PrepareFixture(const std::wstring& input){
    namespace fs=std::filesystem;fs::path root(input),exe=ExecutableDirectory();
    if(!root.is_absolute()||root!=root.lexically_normal()||root.parent_path()!=exe||root.filename().wstring().rfind(L"fixture-",0)!=0||!Directory(root.wstring()))return false;
    auto data=root/L"data",staging=root/L"staging",decoy=root/L"decoy",alias=root/L"alias";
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
    if(!RemoveDirectoryW(alias.c_str())||!CreateDirectoryW(alias.c_str(),nullptr)||!web_handle_fixture::Junction(alias,decoy))return false;
    std::ifstream probe(alias/L"index.html",std::ios::binary);std::string text((std::istreambuf_iterator<char>(probe)),{});
    if(text!="SYNTHETIC DECOY index.html")return false;
    Trace("lease-handles: acquired_verified_and_alias_redirected");return true;
}
bool SelfTest(){
    const auto* html=resources.Find(L"index.html");if(!html)return false;
    const std::string utf8="JSON\xe5\x8a\xa9\xe6\x89\x8b";
    if(std::search(html->begin(),html->end(),utf8.begin(),utf8.end(),[](BYTE a,char b){return a==static_cast<unsigned char>(b);})==html->end())return false;
    const auto* javascript=resources.Find(L"app.js");const auto* css=resources.Find(L"json.css");const std::string marker="ToolboxEditors";
    if(!javascript||!css||css->empty()||std::search(javascript->begin(),javascript->end(),marker.begin(),marker.end())==javascript->end())return false;
    std::map<std::wstring,std::vector<BYTE>> baseline;for(const auto* name:web_handle_fixture::names){auto data=resources.Find(name);if(!data||data->empty())return false;baseline.emplace(name,*data);}
    const auto& expected=baseline;std::atomic<bool> valid{true};std::vector<std::thread> workers;
    for(int n=0;n<8;n++)workers.emplace_back([&]{for(int i=0;i<1000;i++)for(const auto* name:web_handle_fixture::names){auto data=resources.Find(name);if(!data||*data!=expected.at(name))valid=false;}});
    for(auto& worker:workers)worker.join();return valid;
}
std::wstring Env(const wchar_t* key){DWORD size=GetEnvironmentVariableW(key,nullptr,0);if(!size)return {};std::vector<wchar_t> buffer(size);return GetEnvironmentVariableW(key,buffer.data(),size)?buffer.data():L"";}
bool Directory(const std::wstring& path){if(path.size()<3||path[1]!=L':'||(path[2]!=L'\\'&&path[2]!=L'/'))return false;DWORD a=GetFileAttributesW(path.c_str());return a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY)&&!(a&FILE_ATTRIBUTE_REPARSE_POINT);}
void Fail(HWND window){failed=true;if(IsWindow(window))DestroyWindow(window);}
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_SIZE&&controller){RECT rect{};GetClientRect(window,&rect);controller->put_Bounds(rect);return 0;}
    if(message==WM_DESTROY){if(controller)controller->Close();view.Reset();controller.Reset();environment.Reset();PostQuitMessage(failed?1:0);return 0;}
    return DefWindowProcW(window,message,wp,lp);
}
HRESULT ReplyResource(ICoreWebView2WebResourceRequestedEventArgs* args){
    const auto started=GetTickCount64();COREWEBVIEW2_WEB_RESOURCE_CONTEXT context=COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL;
    const bool gotContext=SUCCEEDED(args->get_ResourceContext(&context));int source=-1;
#ifdef ZBOX_TEST_SOURCE_KINDS
    ComPtr<ICoreWebView2WebResourceRequestedEventArgs> base=args;ComPtr<ICoreWebView2WebResourceRequestedEventArgs2> details;
    if(SUCCEEDED(base.As(&details))&&details){COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS kind=COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_NONE;if(SUCCEEDED(details->get_RequestedSourceKind(&kind)))source=static_cast<int>(kind);}
#endif
    ComPtr<ICoreWebView2WebResourceRequest> request;LPWSTR uri=nullptr;
    HRESULT status=args->get_Request(&request);if(SUCCEEDED(status)&&request)status=request->get_Uri(&uri);else status=E_FAIL;
    const wchar_t* name=SUCCEEDED(status)&&uri?JsonFixtureFile(uri):nullptr;
    std::wstring fileName=name?name:L"";CoTaskMemFree(uri);
    ComPtr<IStream> stream;int code=403;const wchar_t* reason=L"Blocked";std::wstring headers=L"Cache-Control: no-store\r\n";
    if(const auto* data=resources.Find(fileName)){
        stream.Attach(SHCreateMemStream(data->data(),static_cast<UINT>(data->size())));
        if(stream){code=200;reason=L"OK";const wchar_t* mime=fileName==L"index.html"?L"text/html; charset=utf-8":fileName==L"icon.png"?L"image/png":std::filesystem::path(fileName).extension()==L".css"?L"text/css; charset=utf-8":L"application/javascript; charset=utf-8";
            headers+=L"Content-Type: ";headers+=mime;headers+=L"\r\nX-Content-Type-Options: nosniff\r\nContent-Security-Policy: default-src 'self'; connect-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; frame-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'\r\n";}
    }
    ComPtr<ICoreWebView2WebResourceResponse> response;
    status=environment->CreateWebResourceResponse(stream.Get(),code,reason,headers.c_str(),&response);
    if(SUCCEEDED(status))status=args->put_Response(response.Get());
    if(!logPath.empty()){
        std::ofstream log(std::filesystem::path(logPath),std::ios::app);
        if(log)log<<"start_tick="<<started<<" end_tick="<<GetTickCount64()<<" resource="<<(code==200?std::filesystem::path(fileName).string():"blocked")<<" context="<<(gotContext?static_cast<int>(context):-1)<<" source="<<source<<" status="<<code<<" csp="<<(code==200?"yes":"no")<<" applied="<<(SUCCEEDED(status)?"yes":"no")<<'\n';
    }
    return status;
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
        try {auto status=ReplyResource(args);if(FAILED(status))Fail(window);return status;}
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
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    auto fixtureRoot=Env(L"ZBOX_WEB_FIXTURE_ROOT");profileRoot=Env(L"ZBOX_WEB_PROTOTYPE_PROFILE");logPath=Env(L"ZBOX_WEB_RESPONSE_LOG");
    if(!PrepareFixture(fixtureRoot)){Trace("handles: prepare_failed");return 2;}
    if(Env(L"ZBOX_WEB_SELFTEST")==L"1"){
        bool blocked=false;try{zbox::PluginInstaller::SetEnabled(installedData,"example.synthetic-web",false);}catch(const zbox::InstallError& e){blocked=e.code=="running_state_requires_close";}
        bool ok=blocked&&SelfTest();installedLease.reset();
        try{ok=ok&&!zbox::PluginInstaller::SetEnabled(installedData,"example.synthetic-web",false).enabled;}catch(...){ok=false;}
        Trace(ok?"lease-handles: selftest_passed":"lease-handles: selftest_failed");return ok?0:3;
    }
    if(!Directory(profileRoot)){Trace("handles: profile_invalid");return 2;}
    HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(init))return 3;
    LPWSTR version=nullptr;HRESULT status=GetAvailableCoreWebView2BrowserVersionString(nullptr,&version);CoTaskMemFree(version);if(FAILED(status)){CoUninitialize();return 2;}
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=WindowProc;cls.lpszClassName=L"zBox.WebLeaseHandleFixture";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&cls)){CoUninitialize();return 3;}
    HWND window=CreateWindowW(cls.lpszClassName,L"JSON lease and pinned handle fixture",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,720,480,nullptr,nullptr,instance,nullptr);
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
