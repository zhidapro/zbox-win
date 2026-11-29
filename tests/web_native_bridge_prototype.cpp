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
#include "web_roundtrip_fixture_policy.hpp"
#include "web_roundtrip_fixture.hpp"
#include "web_native_bridge_fixture.hpp"
#include "../src/plugin_channel.hpp"
#include <thread>
#include <memory>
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
web_message_fixture::Roundtrip roundtrip;
uint64_t pageGeneration=0;
std::unique_ptr<web_message_fixture::Ticket> pending;
std::unique_ptr<zbox::NativeSession> session;
std::thread worker;
constexpr UINT PeerReply=WM_APP+91;
struct PeerResult {web_message_fixture::Ticket ticket;bool ok;};
void Trace(const char* value){if(logPath.empty())return;std::ofstream log(std::filesystem::path(logPath),std::ios::app);if(log)log<<value<<'\n';}
std::wstring Env(const wchar_t* key){DWORD size=GetEnvironmentVariableW(key,nullptr,0);if(!size)return {};std::vector<wchar_t> buffer(size);return GetEnvironmentVariableW(key,buffer.data(),size)?buffer.data():L"";}
bool Directory(const std::wstring& path){if(path.size()<3||path[1]!=L':'||(path[2]!=L'\\'&&path[2]!=L'/'))return false;DWORD a=GetFileAttributesW(path.c_str());return a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY)&&!(a&FILE_ATTRIBUTE_REPARSE_POINT);}
void Fail(HWND window){failed=true;if(IsWindow(window))DestroyWindow(window);}
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_SIZE&&controller){RECT rect{};GetClientRect(window,&rect);controller->put_Bounds(rect);return 0;}
    if(message==PeerReply){
        std::unique_ptr<PeerResult> reply(reinterpret_cast<PeerResult*>(lp));
        if(worker.joinable())worker.join();
        if(reply&&roundtrip.Complete(reply->ticket)&&view){std::wstring body=L"{\"id\":\""+std::wstring(reply->ticket.id.begin(),reply->ticket.id.end())+L"\",\"ok\":"+(reply->ok?L"true":L"false")+L"}";view->PostWebMessageAsJson(body.c_str());Trace("native-bridge: replied");}else Trace("native-bridge: late_reply_discarded");
        pending.reset();return 0;
    }
    if(message==WM_DESTROY){
        roundtrip.Exit();if(worker.joinable())worker.join();
        MSG stale{};while(PeekMessageW(&stale,window,PeerReply,PeerReply,PM_REMOVE))delete reinterpret_cast<PeerResult*>(stale.lParam);
        pending.reset();
        if(session){try{auto result=session->Stop();Trace(result.forced?"native-bridge: peer_forced":"native-bridge: peer_stopped");}catch(...){Trace("native-bridge: peer_stop_failed");}session.reset();}
        if(controller)controller->Close();view.Reset();controller.Reset();environment.Reset();PostQuitMessage(failed?1:0);return 0;
    }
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
    const wchar_t* name=SUCCEEDED(status)&&uri?RoundtripFixtureFile(uri):nullptr;
    std::wstring fileName=name?name:L"";CoTaskMemFree(uri);
    ComPtr<IStream> stream;int code=403;const wchar_t* reason=L"Blocked";std::wstring headers=L"Cache-Control: no-store\r\n";
    if(!fileName.empty()){
        auto path=std::filesystem::path(packageRoot)/fileName;DWORD attrs=GetFileAttributesW(path.c_str());
        if(attrs!=INVALID_FILE_ATTRIBUTES&&!(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){
            std::error_code ec;auto size=std::filesystem::file_size(path,ec);
            if(!ec&&size<=1024*1024){
                std::ifstream file(path,std::ios::binary);std::vector<BYTE> data(static_cast<std::size_t>(size));
                if(file&&(!size||file.read(reinterpret_cast<char*>(data.data()),static_cast<std::streamsize>(size)))){
                    stream.Attach(SHCreateMemStream(data.data(),static_cast<UINT>(data.size())));
                    if(stream){
                        code=200;reason=L"OK";
                        const wchar_t* mime=fileName==L"index.html"?L"text/html; charset=utf-8":fileName==L"local.css"?L"text/css; charset=utf-8":fileName==L"local.svg"?L"image/svg+xml":L"application/javascript; charset=utf-8";
                        headers+=L"Content-Type: ";headers+=mime;headers+=L"\r\nX-Content-Type-Options: nosniff\r\n";
                        headers+=L"Content-Security-Policy: default-src 'self'; connect-src 'none'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; img-src 'self'; worker-src 'self' blob:; frame-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'\r\n";
                    }
                }
            }
        }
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
    result=settings->put_IsWebMessageEnabled(TRUE);if(FAILED(result))return result;
    EventRegistrationToken token{};
    result=view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args)->HRESULT{LPWSTR uri=nullptr;HRESULT s=args->get_Uri(&uri);bool allowed=SUCCEEDED(s)&&uri&&std::wstring_view(uri)==L"zbox-test://package/index.html";CoTaskMemFree(uri);if(allowed){if(pageGeneration==UINT64_MAX||!roundtrip.Navigate(++pageGeneration))return E_FAIL;Trace("roundtrip: navigation");return S_OK;}return args->put_Cancel(TRUE);}).Get(),&token);if(FAILED(result))return result;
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
    result=view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>([window](ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs* args)->HRESULT{
        LPWSTR source=nullptr;LPWSTR text=nullptr;
        HRESULT a=args->get_Source(&source),b=args->TryGetWebMessageAsString(&text);
        bool valid=SUCCEEDED(a)&&SUCCEEDED(b)&&source&&text&&std::wstring_view(source)==L"zbox-test://package/index.html"&&wcslen(text)<=8192;
        std::string message;
        if(valid){int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,-1,nullptr,0,nullptr,nullptr);if(n<=0||n>8193)valid=false;else {message.resize(static_cast<size_t>(n));if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,-1,message.data(),n,nullptr,nullptr))valid=false;else message.pop_back();}}
        CoTaskMemFree(source);CoTaskMemFree(text);
        web_message_fixture::Ticket ticket;
        if(valid&&!pending&&roundtrip.Submit({true,"zbox-test://package",pageGeneration},message,ticket)){
            if(!web_message_fixture::StartOrCancel(roundtrip,ticket,[&]{
                pending=std::make_unique<web_message_fixture::Ticket>(ticket);
                auto copy=*pending;
                worker=std::thread([window,copy]{
                    bool ok=false;try{auto result=copy.ok?session->Call("dirty",{{"value","true"}},false,8000):session->Call("clipboard",{},false,8000);ok=result.result.ok;}catch(...){ok=false;}
                    try{auto result=std::make_unique<PeerResult>(PeerResult{copy,ok});auto raw=result.release();if(!PostMessageW(window,PeerReply,0,reinterpret_cast<LPARAM>(raw)))delete raw;}catch(...){/* Test fixture keeps ownership until close if reply allocation fails. */}
                });
            })){pending.reset();Trace("native-bridge: worker_start_failed");return E_FAIL;}
            Trace("native-bridge: accepted");
        }else Trace("roundtrip: rejected");
        return S_OK;
    }).Get(),&token);if(FAILED(result))return result;
    RECT rect{};GetClientRect(window,&rect);result=controller->put_Bounds(rect);if(FAILED(result))return result;
    return view->Navigate(L"zbox-test://package/index.html");
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    packageRoot=Env(L"ZBOX_WEB_PROTOTYPE_PACKAGE");profileRoot=Env(L"ZBOX_WEB_PROTOTYPE_PROFILE");logPath=Env(L"ZBOX_WEB_RESPONSE_LOG");
    if(!Directory(packageRoot)){Trace("native-bridge init: invalid_package_directory");return 2;}
    if(!Directory(profileRoot)){Trace("native-bridge init: invalid_profile_directory");return 2;}
    if(packageRoot==profileRoot){Trace("native-bridge init: same_directory");return 2;}
    HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(init)){Trace("native-bridge init: com_failed");return 3;}
    LPWSTR version=nullptr;HRESULT status=GetAvailableCoreWebView2BrowserVersionString(nullptr,&version);CoTaskMemFree(version);if(FAILED(status)){Trace("native-bridge init: runtime_unavailable");CoUninitialize();return 2;}
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=WindowProc;cls.lpszClassName=L"zBox.WebNativeBridgeFixture";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&cls)){CoUninitialize();return 3;}
    HWND window=CreateWindowW(cls.lpszClassName,L"Isolated WebView native endpoint fixture",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,720,480,nullptr,nullptr,instance,nullptr);
    if(!window){CoUninitialize();return 3;}
    try{session=zbox::NativeSession::Start(WebBridgeFixtureManifest(),zbox::ExeDirectory()/L"web-native-bridge-peer.exe",{{"language","zh-CN"}},5000);Trace(("native-bridge: peer_pid="+std::to_string(session->Pid())).c_str());}
    catch(...){Trace("native-bridge init: peer_start_failed");DestroyWindow(window);CoUninitialize();return 3;}
    ShowWindow(window,show);UpdateWindow(window);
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
