// Isolated local-resource experiment only. Not a product container or sandbox.
#include <windows.h>
#include <WebView2.h>
#include <wrl.h>
#include <string>
#include <vector>
#include "web_container_policy.hpp"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
namespace {
ComPtr<ICoreWebView2Environment> environment;
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> view;
std::wstring packageRoot,profileRoot;
bool failed=false;
std::wstring Env(const wchar_t* key) {
    DWORD size=GetEnvironmentVariableW(key,nullptr,0);if(!size)return {};
    std::vector<wchar_t> buffer(size);if(!GetEnvironmentVariableW(key,buffer.data(),size))return {};
    return buffer.data();
}
bool Directory(const std::wstring& path) {
    if(path.size()<3||path[1]!=L':'||(path[2]!=L'\\'&&path[2]!=L'/'))return false;
    DWORD attrs=GetFileAttributesW(path.c_str());
    return attrs!=INVALID_FILE_ATTRIBUTES&&(attrs&FILE_ATTRIBUTE_DIRECTORY)&&!(attrs&FILE_ATTRIBUTE_REPARSE_POINT);
}
void Fail(HWND window){failed=true;if(IsWindow(window))DestroyWindow(window);}
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_SIZE&&controller){RECT rect{};GetClientRect(window,&rect);controller->put_Bounds(rect);return 0;}
    if(message==WM_DESTROY){if(controller)controller->Close();view.Reset();controller.Reset();environment.Reset();PostQuitMessage(failed?1:0);return 0;}
    return DefWindowProcW(window,message,wp,lp);
}
HRESULT Configure(HWND window,ICoreWebView2Controller* created){
    controller=created;HRESULT result=controller->get_CoreWebView2(&view);if(FAILED(result))return result;
    ComPtr<ICoreWebView2Settings> settings;result=view->get_Settings(&settings);if(FAILED(result))return result;
    result=settings->put_IsWebMessageEnabled(FALSE);if(FAILED(result))return result;
    ComPtr<ICoreWebView2_3> v3;result=view.As(&v3);if(FAILED(result))return result;
    result=v3->SetVirtualHostNameToFolderMapping(L"zbox-package.invalid",packageRoot.c_str(),COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY);if(FAILED(result))return result;
    auto navigate=Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args)->HRESULT{
        LPWSTR uri=nullptr;HRESULT status=args->get_Uri(&uri);bool allow=SUCCEEDED(status)&&uri&&webfixture::MayNavigate(uri);CoTaskMemFree(uri);return allow?S_OK:args->put_Cancel(TRUE);
    });
    EventRegistrationToken token{};
    result=view->add_NavigationStarting(navigate.Get(),&token);if(FAILED(result))return result;
    result=view->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args)->HRESULT{return args->put_Cancel(TRUE);}).Get(),&token);if(FAILED(result))return result;
    result=view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* args)->HRESULT{return args->put_Handled(TRUE);}).Get(),&token);if(FAILED(result))return result;
    result=view->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>([](ICoreWebView2*,ICoreWebView2PermissionRequestedEventArgs* args)->HRESULT{return args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);}).Get(),&token);if(FAILED(result))return result;
    ComPtr<ICoreWebView2_4> v4;result=view.As(&v4);if(FAILED(result))return result;
    result=v4->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>([](ICoreWebView2*,ICoreWebView2DownloadStartingEventArgs* args)->HRESULT{return args->put_Cancel(TRUE);}).Get(),&token);if(FAILED(result))return result;
    result=view->AddWebResourceRequestedFilter(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);if(FAILED(result))return result;
    result=view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>([](ICoreWebView2*,ICoreWebView2WebResourceRequestedEventArgs* args)->HRESULT{
        ComPtr<ICoreWebView2WebResourceRequest> request;LPWSTR uri=nullptr;
        HRESULT status=args->get_Request(&request);if(SUCCEEDED(status)&&request)status=request->get_Uri(&uri);else status=E_FAIL;
        bool allow=SUCCEEDED(status)&&uri&&webfixture::MayLoad(uri);CoTaskMemFree(uri);if(allow)return S_OK;
        ComPtr<ICoreWebView2WebResourceResponse> response;
        status=environment->CreateWebResourceResponse(nullptr,403,L"Blocked",L"Cache-Control: no-store\r\n",&response);
        return FAILED(status)?status:args->put_Response(response.Get());
    }).Get(),&token);if(FAILED(result))return result;
    RECT bounds{};GetClientRect(window,&bounds);result=controller->put_Bounds(bounds);if(FAILED(result))return result;
    return view->Navigate(L"https://zbox-package.invalid/index.html");
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    packageRoot=Env(L"ZBOX_WEB_PROTOTYPE_PACKAGE");profileRoot=Env(L"ZBOX_WEB_PROTOTYPE_PROFILE");
    if(!Directory(packageRoot)||!Directory(profileRoot)||packageRoot==profileRoot)return 2;
    HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(init))return 3;
    LPWSTR version=nullptr;HRESULT status=GetAvailableCoreWebView2BrowserVersionString(nullptr,&version);CoTaskMemFree(version);
    if(FAILED(status)){CoUninitialize();return 2;}
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=WindowProc;cls.lpszClassName=L"zBox.WebContainerFixture";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassW(&cls)){CoUninitialize();return 3;}
    HWND window=CreateWindowW(cls.lpszClassName,L"Web container fixture",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,720,480,nullptr,nullptr,instance,nullptr);
    if(!window){CoUninitialize();return 3;}ShowWindow(window,show);UpdateWindow(window);
    status=CreateCoreWebView2EnvironmentWithOptions(nullptr,profileRoot.c_str(),nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([window](HRESULT code,ICoreWebView2Environment* created)->HRESULT{
            if(!IsWindow(window))return S_OK;if(FAILED(code)||!created){Fail(window);return S_OK;}environment=created;
            HRESULT start=created->CreateCoreWebView2Controller(window,Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([window](HRESULT result,ICoreWebView2Controller* createdController)->HRESULT{
                if(!IsWindow(window)){if(createdController)createdController->Close();return S_OK;}
                if(FAILED(result)||!createdController||FAILED(Configure(window,createdController)))Fail(window);return S_OK;
            }).Get());if(FAILED(start))Fail(window);return S_OK;
        }).Get());
    if(FAILED(status))Fail(window);
    MSG message{};int received;while((received=GetMessageW(&message,nullptr,0,0))>0){TranslateMessage(&message);DispatchMessageW(&message);}
    int result=received<0?3:static_cast<int>(message.wParam);CoUninitialize();return result;
}
