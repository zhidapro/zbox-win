// Isolated SDK/Runtime probe. Not a product container or trusted bridge.
#include <windows.h>
#include <WebView2.h>
#include <shlwapi.h>
#include <wrl.h>
#include <string_view>
#include <string>
#include <vector>
#include <fstream>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> view;
bool failed = false;
std::wstring allowedUrl;
std::wstring mappedRoot;
bool smokeMode=false;
std::wstring smokeProfile;

void FinishWithError(HWND window) {
    failed = true;
    if (IsWindow(window)) DestroyWindow(window);
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_SIZE && controller) {
        RECT bounds{}; GetClientRect(window, &bounds); controller->put_Bounds(bounds); return 0;
    }
    if (message == WM_DESTROY) {
        if (controller) controller->Close();
        view.Reset(); controller.Reset(); PostQuitMessage(failed ? 1 : 0); return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

HRESULT RuntimeVersion(bool simulateMissing) {
    if (simulateMissing) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    LPWSTR version = nullptr;
    HRESULT result = GetAvailableCoreWebView2BrowserVersionString(nullptr, &version);
    CoTaskMemFree(version); return result;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR command, int show) {
    smokeMode=std::wstring_view(command)==L"--smoke";
    const bool simulateMissing = std::wstring_view(command) == L"--simulate-missing-runtime";
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) return 3;
    if (FAILED(RuntimeVersion(simulateMissing))) { CoUninitialize(); return 2; }
    DWORD required = GetEnvironmentVariableW(L"ZBOX_WEBVIEW2_PROBE_DATA", nullptr, 0);
    if (!required) { CoUninitialize(); return 3; }
    std::vector<wchar_t> profile(required);
    if (!GetEnvironmentVariableW(L"ZBOX_WEBVIEW2_PROBE_DATA", profile.data(), required)) { CoUninitialize(); return 3; }
    smokeProfile=profile.data();
    DWORD attributes = GetFileAttributesW(profile.data());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) { CoUninitialize(); return 3; }
    required = GetEnvironmentVariableW(L"ZBOX_WEBVIEW2_PROBE_ROOT", nullptr, 0);
    if (required) {
        std::vector<wchar_t> root(required);
        if (!GetEnvironmentVariableW(L"ZBOX_WEBVIEW2_PROBE_ROOT", root.data(), required) || PathIsRelativeW(root.data())) { CoUninitialize(); return 3; }
        attributes = GetFileAttributesW(root.data());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) { CoUninitialize(); return 3; }
        mappedRoot.assign(root.data()); allowedUrl = L"https://zbox-probe.invalid/index.html";
    } else {
        required = GetEnvironmentVariableW(L"ZBOX_WEBVIEW2_PROBE_PAGE", nullptr, 0);
        if (!required) { CoUninitialize(); return 3; }
        std::vector<wchar_t> page(required);
        if (!GetEnvironmentVariableW(L"ZBOX_WEBVIEW2_PROBE_PAGE", page.data(), required) || PathIsRelativeW(page.data())) { CoUninitialize(); return 3; }
        attributes = GetFileAttributesW(page.data());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) { CoUninitialize(); return 3; }
        std::vector<wchar_t> url(32768); DWORD urlLength = static_cast<DWORD>(url.size());
        if (FAILED(UrlCreateFromPathW(page.data(), url.data(), &urlLength, 0))) { CoUninitialize(); return 3; }
        allowedUrl.assign(url.data());
    }

    WNDCLASSW wc{}; wc.hInstance = instance; wc.lpfnWndProc = WindowProc;
    wc.lpszClassName = L"zBox.WebView2.Probe"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&wc)) { CoUninitialize(); return 3; }
    HWND window = CreateWindowW(wc.lpszClassName, L"WebView2 isolated probe", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 720, 480, nullptr, nullptr, instance, nullptr);
    if (!window) { CoUninitialize(); return 3; }
    ShowWindow(window, show); UpdateWindow(window);
    HRESULT result = CreateCoreWebView2EnvironmentWithOptions(nullptr, profile.data(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [window](HRESULT status, ICoreWebView2Environment* environment) -> HRESULT {
                if (!IsWindow(window)) return S_OK;
                if (FAILED(status) || !environment) { FinishWithError(window); return S_OK; }
                if(smokeMode){LPWSTR version=nullptr;if(FAILED(environment->get_BrowserVersionString(&version))){FinishWithError(window);return S_OK;}std::wofstream out((smokeProfile+L"\\runtime-version.txt").c_str());out<<version;CoTaskMemFree(version);}
                HRESULT started = environment->CreateCoreWebView2Controller(window,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [window](HRESULT code, ICoreWebView2Controller* created) -> HRESULT {
                            if (!IsWindow(window)) { if (created) created->Close(); return S_OK; }
                            if (FAILED(code) || !created) { FinishWithError(window); return S_OK; }
                            controller = created;
                            if (FAILED(controller->get_CoreWebView2(&view))) { FinishWithError(window); return S_OK; }
                            if (!mappedRoot.empty()) {
                                ComPtr<ICoreWebView2_3> newer;
                                if (FAILED(view.As(&newer)) || FAILED(newer->SetVirtualHostNameToFolderMapping(
                                    L"zbox-probe.invalid", mappedRoot.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS))) {
                                    FinishWithError(window); return S_OK;
                                }
                            }
                            auto navigation = Callback<ICoreWebView2NavigationStartingEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                                    LPWSTR uri = nullptr;
                                    HRESULT status = args->get_Uri(&uri);
                                    const bool allowed = SUCCEEDED(status) && uri && allowedUrl == uri;
                                    CoTaskMemFree(uri);
                                    return allowed ? S_OK : args->put_Cancel(TRUE);
                                });
                            EventRegistrationToken mainToken{}, frameToken{}, popupToken{};
                            if (FAILED(view->add_NavigationStarting(navigation.Get(), &mainToken)) ||
                                FAILED(view->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                                    [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                                        return args->put_Cancel(TRUE);
                                    }).Get(), &frameToken)) ||
                                FAILED(view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                    [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                                        return args->put_Handled(TRUE);
                                    }).Get(), &popupToken))) { FinishWithError(window); return S_OK; }
                            RECT bounds{}; GetClientRect(window, &bounds); controller->put_Bounds(bounds);
                            if(smokeMode){EventRegistrationToken token{};view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>([window](ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs* args){BOOL ok=FALSE;args->get_IsSuccess(&ok);if(!ok){FinishWithError(window);return S_OK;}return view->ExecuteScript(L"document.title === 'zBox offline smoke' && (20 + 22 === 42)",Callback<ICoreWebView2ExecuteScriptCompletedHandler>([window](HRESULT code,LPCWSTR json){if(FAILED(code)||!json||std::wstring_view(json)!=L"true")FinishWithError(window);else DestroyWindow(window);return S_OK;}).Get());}).Get(),&token);}
                            if (FAILED(view->Navigate(allowedUrl.c_str()))) FinishWithError(window);
                            return S_OK;
                        }).Get());
                if (FAILED(started)) FinishWithError(window);
                return S_OK;
            }).Get());
    if (FAILED(result)) FinishWithError(window);
    MSG message{}; int received;
    while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0) { TranslateMessage(&message); DispatchMessageW(&message); }
    int exitCode = received < 0 ? 3 : static_cast<int>(message.wParam);
    CoUninitialize(); return exitCode;
}
