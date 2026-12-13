#include "recorder_audio.hpp"
#include "recording_devices.hpp"
#include "native_endpoint.hpp"
#include "recovery_ui.hpp"
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>
#include <mmdeviceapi.h>
#include <wrl.h>
#include <fstream>
#include <iomanip>
#include <sstream>
#include "light_app_titlebar.hpp"

namespace zbox::recorder {
namespace {
namespace fs = std::filesystem;
constexpr UINT Request = WM_APP + 1, ParentClosed = WM_APP + 2, DevicesChanged = WM_APP + 3;
constexpr int Header = ui::LightAppTitleBar::Height, Body = 500, MinimumWidth = 440;
enum ButtonID { Folder = 101, Mic = 106, System, Both, Start, Pause, Stop, Retry };
enum class Stage { Idle, Authorizing, Recording, Paused, Saving, Saved, Error };
enum class Closing { None, Window, Host, Parent };
struct DeviceNotifications final : Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient> {
    explicit DeviceNotifications(HWND window) : window(window) {}
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR,DWORD) override {return Changed();}
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {return Changed();}
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {return Changed();}
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow,ERole,LPCWSTR) override {return flow==eCapture?Changed():S_OK;}
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR,const PROPERTYKEY) override {return S_OK;}
    HRESULT Changed() {PostMessageW(window,DevicesChanged,0,0);return S_OK;}
    const HWND window;
};

COLORREF Blend(COLORREF background, COLORREF foreground, int percent) {
    auto channel = [percent](BYTE a, BYTE b) { return (a * (100 - percent) + b * percent) / 100; };
    return RGB(channel(GetRValue(background), GetRValue(foreground)),
               channel(GetGValue(background), GetGValue(foreground)),
               channel(GetBValue(background), GetBValue(foreground)));
}
void Shape(HDC dc, RECT rect, COLORREF color, int radius, bool circle = false) {
    auto brush = CreateSolidBrush(color);
    auto oldBrush = SelectObject(dc, brush);
    auto oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    if (circle) Ellipse(dc, rect.left, rect.top, rect.right, rect.bottom);
    else RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius * 2, radius * 2);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(brush);
}

struct App {
    HWND window = nullptr;
    HWND tooltips = nullptr;
    std::array<HWND, Retry - Mic + 2> buttons{};
    ui::LightAppTitleBar titleBar;
    std::unique_ptr<NativeEndpoint> endpoint;
    PluginManifest manifest;
    ui::ReminderContext theme;
    fs::path root, pending;
    std::string source = "both", defaultSource = "both", microphone = "default";
    std::wstring microphoneName;
    std::array<float, 64> levels{};
    double seconds = 0;
    Stage stage = Stage::Idle;
    Closing closing = Closing::None;
    std::optional<ControlMessage> closeRequest;
    std::unique_ptr<Session> session;
    std::future<Result> recovery;
    bool opened = false, visible = false, modal = false, displayTimer=false;

    const wchar_t* Tr(const wchar_t* zh, const wchar_t* en) const { return theme.english ? en : zh; }
    int S(int n) const { return Scale(window, n); }
    RECT R(int x, int y, int w, int h) const { return {S(x), S(y), S(x + w), S(y + h)}; }
    int Width() const {
        RECT rect{}; GetClientRect(window, &rect);
        return MulDiv(rect.right, 96, GetDpiForWindow(window));
    }
    static size_t ControlIndex(int id) { return id == Folder ? 0 : size_t(id - Mic + 1); }
    HWND Control(int id) const { return buttons[ControlIndex(id)]; }
    bool Active() const {
        return stage == Stage::Authorizing || stage == Stage::Recording || stage == Stage::Paused || stage == Stage::Saving;
    }
    bool TransportActive() const { return stage == Stage::Recording || stage == Stage::Paused; }
    fs::path Business() const { return root / L"business" / Wide(ID); }
    Preferences Prefs() const { return Preferences(ReadLightAppSettings(root, ID)); }

    void SetControlText(int id, const wchar_t* text) {
        SetWindowTextW(Control(id), text);
        if (id != Folder) return;
        TOOLINFOW tip{sizeof(tip)};
        tip.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        tip.hwnd = window;
        tip.uId = reinterpret_cast<UINT_PTR>(Control(id));
        tip.lpszText = const_cast<wchar_t*>(text);
        SendMessageW(tooltips, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tip));
    }
    void CreateControls() {
        tooltips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP,
                                   CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                   window, nullptr, GetModuleHandleW(nullptr), nullptr);
        for (int id : {Folder, Mic, System, Both, Start, Pause, Stop, Retry}) {
            buttons[ControlIndex(id)] = Button(window, id, L"", 0, 0, 0, 0, BS_OWNERDRAW);
            Check(Control(id) != nullptr, "Recorder control");
            if (id != Folder) continue;
            TOOLINFOW tip{sizeof(tip)};
            tip.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
            tip.hwnd = window;
            tip.uId = reinterpret_cast<UINT_PTR>(Control(id));
            tip.lpszText = const_cast<wchar_t*>(L"");
            SendMessageW(tooltips, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tip));
        }
        Refresh();
    }
    void Layout() {
        if (!Control(Retry)) return;
        const int w = Width();
        auto move = [&](int id, int x, int y, int width, int height) {
            MoveWindow(Control(id), S(x), S(y), S(width), S(height), TRUE);
        };
        RECT client{};
        GetClientRect(window, &client);
        const int folderRight = client.right - S(titleBar.ControlsWidth());
        MoveWindow(Control(Folder), folderRight - S(44), S(5), S(44), S(34), TRUE);
        const int inner = w - 56;
        for (int i = 0; i < 3; ++i) {
            const int left = inner * i / 3, right = inner * (i + 1) / 3;
            move(Mic + i, 28 + left, Header + 282, right - left, 23);
            move(Start + i, w / 2 + (i - 1) * 110 - 30, Header + 350, 60, 60);
        }
        move(Retry, 28, Header + 450, 216, 32);
        InvalidateRect(window, nullptr, FALSE);
    }
    void Refresh() {
        UpdateDisplayTimer();
        SetWindowTextW(window, Tr(L"录音机", L"Voice Recorder"));
        SetControlText(Folder, Tr(L"打开录音目录", L"Open recordings folder"));
        SetControlText(Mic, Tr(L"麦克风", L"Microphone"));
        SetControlText(System, Tr(L"电脑内部声音", L"System audio"));
        SetControlText(Both, Tr(L"两者混录", L"Both"));
        SetControlText(Start, Tr(L"开始录音", L"Start recording"));
        SetControlText(Pause, stage == Stage::Paused ? Tr(L"继续录音", L"Resume") : Tr(L"暂停 / 继续", L"Pause / resume"));
        SetControlText(Stop, Tr(L"停止并保存", L"Stop & save"));
        SetControlText(Retry, Tr(L"选择文件夹并恢复录音…", L"Choose folder & recover…"));
        EnableWindow(Control(Start), !Active() && pending.empty() && closing == Closing::None);
        EnableWindow(Control(Pause), TransportActive());
        EnableWindow(Control(Stop), TransportActive());
        for (int id = Mic; id <= Both; ++id) EnableWindow(Control(id), !Active());
        ShowWindow(Control(Retry), !pending.empty() && !Active() ? SW_SHOW : SW_HIDE);
        InvalidateRect(window, nullptr, FALSE);
        for (auto button : buttons) InvalidateRect(button, nullptr, FALSE);
    }
    void Theme() {
        ui::ThemeWindow(window, theme);
        titleBar.SetAppearance(theme);
        ui::UseLightAppIcon(ExeDirectory() / ui::ManifestIcon(manifest, theme));
        ui::ApplyLightAppIcon(window, theme);
        EnumThreadWindows(GetCurrentThreadId(), [](HWND dialog, LPARAM value) -> BOOL {
            wchar_t name[64]{};
            GetClassNameW(dialog, name, ARRAYSIZE(name));
            if (wcscmp(name, ui::RecoveryWindowClass) == 0) SendMessageW(dialog, ui::ReminderContextChanged, 0, value);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&theme));
        Refresh();
    }
    void UpdateDevice(const Preferences& prefs) {
        microphone = prefs.microphone;
        microphoneName.clear();
        if (microphone == "default") return;
        try {
            for (const auto& device : recording::Microphones())
                if (device.id == microphone) { microphoneName = device.name; break; }
        } catch (...) {}
    }
    void Remember() {
        if (!opened || IsIconic(window) || IsZoomed(window)) return;
        RECT bounds{}; GetWindowRect(window, &bounds);
        fs::create_directories(Business());
        std::ofstream file(Business() / L"recorder-window.txt", std::ios::trunc);
        RECT client{}; GetClientRect(window, &client);
        auto dpi = GetDpiForWindow(window);
        file << bounds.left << ' ' << bounds.top << ' ' << MulDiv(client.right, 96, dpi) << ' ' << MulDiv(client.bottom, 96, dpi);
    }
    void Restore() {
        int x = 0, y = 0, width = 560, height = Header + Body;
        std::ifstream saved(Business() / L"recorder-window.txt");
        int savedX, savedY, savedW, savedH;
        const bool positioned = bool(saved >> savedX >> savedY >> savedW >> savedH);
        if (positioned) {
            x = savedX; y = savedY;
            width = std::clamp(savedW, MinimumWidth, 3840);
            height = std::clamp(savedH, Header + Body, 2160);
        }
        POINT point{x, y};
        if (!positioned) GetCursorPos(&point);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &monitor);
        if (positioned) SetWindowPos(window, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        auto frame = R(0, 0, width, height);
        AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, FALSE, 0, GetDpiForWindow(window));
        int w = frame.right - frame.left, h = frame.bottom - frame.top - GetSystemMetricsForDpi(SM_CYCAPTION, GetDpiForWindow(window));
        auto r = monitor.rcWork;
        if (!positioned) { x = r.left + (r.right - r.left - w) / 2; y = r.top + (r.bottom - r.top - h) / 2; }
        x = std::clamp(x, int(r.left), std::max(int(r.left), int(r.right) - w));
        y = std::clamp(y, int(r.top), std::max(int(r.top), int(r.bottom) - h));
        SetWindowPos(window, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    void Usage(bool shown) {
        if (!endpoint || shown == visible) return;
        visible = shown;
        endpoint->Usage("main", shown);
    }
    void Open() {
        if (!opened) {
            pending = FindPending(Business() / L"pending");
            if (!pending.empty()) stage = Stage::Error;
            Restore();
            opened = true;
            Refresh();
        }
        ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(window);
        Usage(true);
        UpdateDisplayTimer();
    }
    bool Confirm(const ui::ReminderContent& content) {
        modal = true;
        struct Reset { bool& flag; ~Reset() { flag = false; } } reset{modal};
        return ui::ConfirmReminder(window, content, theme);
    }
    std::wstring WrapDetail(const std::wstring& detail) const {
        if (detail.empty()) return {};
        auto dc = GetDC(window);
        auto font = Font(11, false, GetDpiForWindow(window));
        auto old = SelectObject(dc, font);
        std::wstring wrapped;
        for (size_t start = 0; start < detail.size();) {
            const auto next = detail.find(L'\n', start);
            const auto end = next == std::wstring::npos ? detail.size() : next;
            int fit = 0;
            SIZE size{};
            GetTextExtentExPointW(dc, detail.data() + start, int(end - start), S(352), &fit, nullptr, &size);
            const auto count = std::min(end - start, size_t(std::max(1, fit)));
            wrapped.append(detail, start, count);
            start += count;
            if (start == next) ++start;
            if (start < detail.size()) wrapped.push_back(L'\n');
        }
        SelectObject(dc, old);
        DeleteObject(font);
        ReleaseDC(window, dc);
        return wrapped;
    }
    void Failure(const std::wstring& zh, const std::wstring& en, const std::wstring& detail = {}, bool permission = false) {
        const auto wrapped = WrapDetail(detail);
        const bool open = Confirm({{L"录音机提醒", zh, wrapped, permission ? L"打开系统设置" : L"", L"返回"},
                                  {L"Voice Recorder", en, wrapped, permission ? L"System Settings" : L"", L"Back"}});
        if (open) OpenPrivacy();
    }
    void OpenPrivacy() {
        ShellExecuteW(window, L"open", L"ms-settings:privacy-microphone", nullptr, nullptr, SW_SHOWNORMAL);
    }
    void OpenDirectory() {
        auto directory = Prefs().directory;
        fs::create_directories(directory);
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open", directory.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
            Failure(L"无法打开录音保存目录。", L"Unable to open the recording folder.", directory.wstring());
    }
    void ShowFile(const fs::path& file) {
        PIDLIST_ABSOLUTE raw{};
        const auto status = SHParseDisplayName(file.c_str(), nullptr, &raw, 0, nullptr);
        const auto selected = SUCCEEDED(status) ? SHOpenFolderAndSelectItems(raw, 0, nullptr, 0) : status;
        ILFree(raw);
        if (FAILED(selected))
            Failure(L"无法在文件资源管理器中显示录音。", L"Unable to show the recording in File Explorer.", file.wstring());
    }
    void AfterSave(const fs::path& file) {
        const auto next = Prefs().afterSave;
        if (next == "finder") ShowFile(file);
        else if (next == "reminder") {
            const auto name = file.filename().wstring();
            if (Confirm({{L"录音已保存", L"录音已成功保存：\n" + name, L"", L"在文件资源管理器中显示", L"完成录音"},
                         {L"Recording saved", L"Your recording was saved:\n" + name, L"", L"Show in File Explorer", L"Done"}}))
                ShowFile(file);
        }
    }
    void BeginRecording() {
        if (Active() || !pending.empty() || closing != Closing::None || modal) return;
        auto prefs = Prefs();
        prefs.source = source;
        UpdateDevice(prefs);
        session = std::make_unique<Session>(std::move(prefs), Business() / L"pending");
        levels.fill(0);
        seconds = 0;
        stage = Stage::Authorizing;
        SetTimer(window, 1, 30, nullptr);
        Refresh();
    }
    void TogglePause() {
        if (!TransportActive() || modal || closing != Closing::None) return;
        if (stage == Stage::Recording) {
            session->Pause();
            seconds=session->Snapshot().seconds;
            stage = Stage::Paused;
        } else {
            session->Resume();
            stage = Stage::Recording;
        }
        Refresh();
    }
    void BeginSave() {
        if (!session || stage == Stage::Saving) return;
        seconds=session->Snapshot().seconds;
        session->Stop();
        stage = Stage::Saving;
        SetTimer(window,1,30,nullptr);
        Refresh();
    }
    void RetrySave() {
        if (pending.empty() || Active() || modal) return;
        modal = true;
        std::optional<fs::path> directory;
        try { directory = ChooseFolder(window, Prefs().directory); }
        catch (...) { modal = false; throw; }
        modal = false;
        if (!directory || closing != Closing::None) return;
        recovery = Recover(pending, *directory);
        stage = Stage::Saving;
        SetTimer(window, 1, 30, nullptr);
        Refresh();
    }
    void FinishClose(bool allowed) {
        const auto intent = std::exchange(closing, Closing::None);
        auto request = std::exchange(closeRequest, {});
        if (request) endpoint->PreparedClose(*request, allowed);
        if (intent == Closing::Parent || (intent == Closing::Window && allowed)) DestroyWindow(window);
        else Refresh();
    }
    void AskToClose(Closing intent, const ControlMessage* request = nullptr) {
        if (intent == Closing::Parent) {
            closing = intent;
            closeRequest.reset();
            if (Active()) BeginSave();
            else if (!modal) FinishClose(true);
            return;
        }
        if (closing != Closing::None || modal) {
            if (request) endpoint->PreparedClose(*request, false);
            return;
        }
        if (Active() && Prefs().confirm &&
            !Confirm({{L"结束当前录音？", L"停止后将保存到指定文件夹。返回录音可保留当前会话。", L"", L"停止并保存", L"返回录音"},
                      {L"End this recording?", L"Stopping saves to your folder. Return to keep this session.", L"", L"Stop & save", L"Return to recording"}})) {
            if (request && closing != Closing::Parent) endpoint->PreparedClose(*request, false);
            return;
        }
        if (closing == Closing::Parent) return;
        closing = intent;
        if (request) closeRequest = *request;
        if (Active()) BeginSave();
        else FinishClose(true);
    }
    void UpdateDisplayTimer() {
        const bool animate=stage==Stage::Recording&&IsWindowVisible(window)&&!IsIconic(window);
        if(animate==displayTimer)return;
        if(animate)displayTimer=SetTimer(window,2,100,nullptr)!=0;
        else{KillTimer(window,2);displayTimer=false;}
    }
    void UpdateMeters() {
        UpdateDisplayTimer();
        if(!displayTimer||!session)return;
        auto metrics=session->Snapshot();
        seconds=metrics.seconds;
        std::move(levels.begin()+1,levels.end(),levels.begin());
        levels.back()=metrics.level;
        auto region=R(0,Header+48,Width(),176);
        InvalidateRect(window,&region,FALSE);
    }
    void Tick() {
        if(session&&stage==Stage::Authorizing&&session->Snapshot().ready){
            stage=Stage::Recording;
            SetTimer(window,1,200,nullptr);
            Refresh();
        }
        if (modal) return;
        std::optional<Result> result;
        if (session) {
            result = session->Poll();
            if (result) {seconds=session->Snapshot().seconds;session.reset();}
        } else if (recovery.valid() && recovery.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            result = recovery.get();
        } else if (closing == Closing::Parent && !Active()) {
            FinishClose(true);
            return;
        }
        if (!result) return;
        KillTimer(window, 1);
        pending = result->pending;
        stage = result->output.empty() ? Stage::Error : Stage::Saved;
        const bool mayClose = !result->output.empty() || (pending.empty() && seconds == 0 && closing != Closing::None);
        if (closing == Closing::Parent || (closing != Closing::None && mayClose)) {
            FinishClose(true);
            return;
        }
        if (closing != Closing::None) FinishClose(false);
        if (pending.empty()) pending = FindPending(Business() / L"pending");
        auto prefs = Prefs();
        if (prefs.source != defaultSource) source = defaultSource = prefs.source;
        UpdateDevice(prefs);
        Refresh();
        if (result->permissionDenied) {
            Failure(L"请在 Windows 设置中允许麦克风访问，并允许桌面应用访问麦克风。",
                    L"Allow microphone access and desktop app access in Windows Settings.", {}, true);
        } else if (!result->error.empty() && result->output.empty() && !result->pending.empty()) {
            Failure(L"保存未完成，录音暂存仍保留。可选择其他文件夹重试。",
                    L"Saving failed. Temporary audio is retained. Choose another folder to retry.",
                    result->error + L"\n" + result->pending.wstring());
        } else if (!result->error.empty()) {
            Failure(result->output.empty() ? L"录音未完成。" : L"录音提前结束，已保存可用录音。",
                    result->output.empty() ? L"Recording could not be completed." : L"Recording ended early. Available audio was saved.",
                    result->error);
        }
        if (!result->output.empty() && closing == Closing::None) AfterSave(result->output);
        if (closing == Closing::Parent && !Active()) FinishClose(true);
    }

    void HandleRequest(LPARAM value) {
        auto request = endpoint->Take(value);
        if (!request) return;
        const auto& action = request->action;
        try {
            if (action == "context") {
                const auto next = request->values.at("dataRoot");
                root = Wide(next);
                theme = ui::ContextFromValues(request->values);
                if (!Active()) {
                    auto prefs = Prefs();
                    if (prefs.source != defaultSource) source = defaultSource = prefs.source;
                    UpdateDevice(prefs);
                }
                Theme();
                endpoint->Reply(*request);
            } else if (action == "prepareClose") {
                AskToClose(Closing::Host, request.get());
            } else if (action == "stop") {
                if (endpoint->Reply(*request)) AskToClose(Closing::Parent);
            } else if (action == "open" || action == StartAction || action == PauseAction || action == StopAction) {
                if (!request->values.empty()) {
                    endpoint->Reject(*request, "invalid_parameters", "Recorder actions take no parameters");
                    return;
                }
                if (action == "open") {
                    Open();
                    endpoint->Reply(*request, {{"state", "opened"}});
                } else if (modal || closing != Closing::None) {
                    endpoint->Reject(*request, "busy", "Recorder is busy");
                } else if (action == StartAction) {
                    if (TransportActive()) endpoint->Reply(*request, {{"state", stage == Stage::Paused ? "paused" : "recording"}});
                    else if (Active() || !pending.empty()) endpoint->Reject(*request, "busy", "Recorder is busy");
                    else {
                        Open();
                        if (!pending.empty()) endpoint->Reject(*request, "busy", "Recover the pending recording first");
                        else { BeginRecording(); endpoint->Reply(*request, {{"state", "authorizing"}}); }
                    }
                } else if (!TransportActive()) {
                    endpoint->Reject(*request, "invalid_state", "No active recording");
                } else if (action == PauseAction) {
                    TogglePause();
                    endpoint->Reply(*request, {{"state", stage == Stage::Paused ? "paused" : "recording"}});
                } else {
                    BeginSave();
                    endpoint->Reply(*request, {{"state", "saving"}});
                }
            } else endpoint->Reject(*request, "unknown_action", "Unknown recorder action");
        } catch (...) {
            endpoint->Reject(*request, "recorder_failed", recording::CurrentFailure());
        }
    }
    void Command(int id) {
        switch (id) {
        case Folder: OpenDirectory(); break;
        case Mic: case System: case Both:
            if (!Active()) { source = std::array{"mic", "system", "both"}[size_t(id - Mic)]; Refresh(); }
            break;
        case Start: BeginRecording(); break;
        case Pause: TogglePause(); break;
        case Stop: BeginSave(); break;
        case Retry: RetrySave(); break;
        }
    }

    void TimerText(HDC dc, int width, const ui::ThemePalette& colors) {
        auto centis = uint64_t(seconds * 100);
        std::wostringstream main, tail;
        main << std::setfill(L'0') << std::setw(2) << centis / 6000 << L':' << std::setw(2) << centis / 100 % 60;
        tail << L'.' << std::setfill(L'0') << std::setw(2) << centis % 100;
        auto left = main.str(), right = tail.str();
        auto makeFont = [&](int size) {
            return CreateFontW(-S(size), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        };
        auto large = makeFont(62), fraction = makeFont(30);
        auto old = SelectObject(dc, large);
        SIZE a{}, b{};
        GetTextExtentPoint32W(dc, left.c_str(), int(left.size()), &a);
        SelectObject(dc, fraction);
        GetTextExtentPoint32W(dc, right.c_str(), int(right.size()), &b);
        const int x = (S(width) - a.cx - b.cx) / 2, y = S(Header + 108);
        auto align = SetTextAlign(dc, TA_LEFT | TA_BASELINE);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, Blend(colors.secondary, colors.surface, 15));
        TextOutW(dc, x + a.cx, y, right.c_str(), int(right.size()));
        SelectObject(dc, large);
        SetTextColor(dc, colors.ink);
        TextOutW(dc, x, y, left.c_str(), int(left.size()));
        SetTextAlign(dc, align);
        SelectObject(dc, old);
        DeleteObject(large); DeleteObject(fraction);
    }
    void Paint() {
        PAINTSTRUCT paint{};
        auto screen = BeginPaint(window, &paint);
        // A 30 ms timer updates the wave and timer. Paint the invalid region off-screen.
        HDC dc = CreateCompatibleDC(screen);
        auto bitmap = CreateCompatibleBitmap(screen, std::max<LONG>(1, paint.rcPaint.right), std::max<LONG>(1, paint.rcPaint.bottom));
        auto old = SelectObject(dc, bitmap);
        const auto colors = ui::Colors(theme);
        const int width = Width(), inner = width - 56;
        Fill(dc, paint.rcPaint, colors.surface);
        if (paint.rcPaint.top < S(Header)) titleBar.Paint(dc);
        auto center = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
        auto draw = [&](const std::wstring& text, int x, int y, int w, int h, int size, COLORREF color, UINT flags, bool bold = false) {
            const auto face = Font(size, bold, GetDpiForWindow(window));
            const auto prior = SelectObject(dc, face);
            auto bounds = R(x, y, w, h);
            SetBkMode(dc, TRANSPARENT); SetTextColor(dc, color);
            DrawTextW(dc, text.c_str(), -1, &bounds, flags);
            SelectObject(dc, prior); DeleteObject(face);
        };
        TimerText(dc, width, colors);
        auto subtitle = stage == Stage::Paused ? Tr(L"已暂停 · 继续后录入同一文件", L"Paused · Resume into the same file") :
            Active() ? Tr(L"音频仅保存在本机", L"Audio stays on this PC") :
                       Tr(L"选择声音来源，开始一段录音", L"Choose a source and start recording");
        draw(subtitle, 28, Header + 130, inner, 38, 12, colors.secondary, center);
        Fill(dc, R(28, Header + 194, inner, 1), colors.line);
        for (int i = 0; i < 64; ++i) {
            auto height = std::max(3, int(levels[size_t(i)] * 48));
            Shape(dc, R(28 + i * inner / 64, Header + 194 - height / 2, 3, height), colors.accent, S(2));
        }
        draw(L"−60 dB", 28, Header + 228, 50, 16, 9, colors.secondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        draw(L"0 dB", width - 66, Header + 228, 30, 16, 9, colors.secondary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        draw(Tr(L"声音来源", L"AUDIO SOURCE"), 28, Header + 254, inner, 20, 11, colors.secondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        std::wstring device;
        if (source == "system") device = Tr(L"电脑内部声音", L"System audio");
        else {
            device = microphone == "default" ? Tr(L"系统默认麦克风", L"Default microphone") :
                microphoneName.empty() ? Tr(L"麦克风未连接", L"Microphone disconnected") : microphoneName;
            if (source == "both") device += Tr(L" + 电脑内部声音", L" + system audio");
        }
        draw(device, 28, Header + 314, inner, 30, 11, colors.secondary, center);
        for (int i = 0; i < 3; ++i) {
            wchar_t label[96]{};
            GetWindowTextW(Control(Start + i), label, ARRAYSIZE(label));
            draw(label, width / 2 + (i - 1) * 110 - 53, Header + 412, 106, 25, 11, colors.secondary, center);
        }
        auto r = paint.rcPaint;
        BitBlt(screen, r.left, r.top, r.right - r.left, r.bottom - r.top, dc, r.left, r.top, SRCCOPY);
        SelectObject(dc, old); DeleteObject(bitmap); DeleteDC(dc);
        EndPaint(window, &paint);
    }
    void DrawButton(const DRAWITEMSTRUCT& item) {
        const auto id = item.CtlID;
        const auto colors = ui::Colors(theme);
        const bool pressed = (item.itemState & ODS_SELECTED) != 0, disabled = (item.itemState & ODS_DISABLED) != 0;
        auto dc = item.hDC;
        const auto bounds = item.rcItem;
        Fill(dc, bounds, ui::ButtonFill(item,pressed && id == Folder ? colors.soft : colors.surface,colors.ink));
        auto ink = disabled ? Blend(colors.secondary, colors.surface, 15) : colors.ink;
        const int x = (bounds.left + bounds.right) / 2, y = (bounds.top + bounds.bottom) / 2;
        if (id >= Start && id <= Stop) {
            RECT circle = bounds; InflateRect(&circle, -S(2), -S(2));
            auto fill = id == Start ? disabled ? Blend(colors.surface, colors.accent, 35) : colors.accent : colors.canvas;
            Shape(dc, circle, ui::ButtonFill(item,pressed ? Blend(fill, colors.ink, 12) : fill,ink), 0, true);
            if (id == Start) {
                ink = disabled ? Blend(colors.surface, ui::PrimaryInk(theme), 35) : ui::PrimaryInk(theme);
                Shape(dc, {x-S(9), y-S(9), x+S(9), y+S(9)}, ink, 0, true);
            } else if (id == Stop) Shape(dc, {x-S(8), y-S(8), x+S(8), y+S(8)}, ink, S(2));
            else if (stage == Stage::Paused) {
                POINT triangle[] = {{x-S(5), y-S(9)}, {x+S(9), y}, {x-S(5), y+S(9)}};
                auto brush = CreateSolidBrush(ink);
                auto oldBrush = SelectObject(dc, brush), oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
                Polygon(dc, triangle, ARRAYSIZE(triangle));
                SelectObject(dc, oldBrush); SelectObject(dc, oldPen); DeleteObject(brush);
            } else {
                Fill(dc, {x-S(4), y-S(8), x-S(2), y+S(8)}, ink);
                Fill(dc, {x+S(2), y-S(8), x+S(4), y+S(8)}, ink);
            }
        } else if (id == Folder) {
            ui::Icon(dc, L"folder", {x-S(8), y-S(8), x+S(8), y+S(8)}, false, false, ink);
        } else {
            const bool selected = (id == Mic && source == "mic") || (id == System && source == "system") || (id == Both && source == "both");
            auto fill = id == Retry || selected ? colors.surface : Blend(colors.surface, colors.ink, ui::IsDark(theme) ? 12 : 5);
            fill = ui::ButtonFill(item,pressed ? colors.soft : fill,ink);
            RoundBox(dc, bounds, fill, fill, S(6));
            wchar_t label[128]{};
            GetWindowTextW(item.hwndItem, label, ARRAYSIZE(label));
            auto font = Font(13, id != Retry, GetDpiForWindow(window));
            auto old = SelectObject(dc, font);
            auto r = bounds;
            SetBkMode(dc, TRANSPARENT); SetTextColor(dc, ink);
            DrawTextW(dc, label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, old); DeleteObject(font);
        }
    }
    LRESULT Message(UINT message, WPARAM wp, LPARAM lp) {
        if (auto result = titleBar.Message(message, wp, lp)) return *result;
        switch (message) {
        case Request: HandleRequest(lp); return 0;
        case ParentClosed:
            AskToClose(Closing::Parent);
            if (modal) {
                // Close an app-owned reminder so the worker can finish after parent EOF.
                EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM) -> BOOL {
                    wchar_t name[64]{}; GetClassNameW(w, name, ARRAYSIZE(name));
                    if (wcscmp(name, ui::RecoveryWindowClass) == 0) PostMessageW(w, WM_CLOSE, 0, 0);
                    return TRUE;
                }, 0);
                SetTimer(window, 1, 30, nullptr);
            }
            return 0;
        case DevicesChanged: if(!Active())SetTimer(window,3,100,nullptr); return 0;
        case WM_TIMER:
            if(wp==1)Tick();
            if(wp==2)UpdateMeters();
            if(wp==3){KillTimer(window,3);if(!Active()&&opened){UpdateDevice(Prefs());Refresh();}}
            return 0;
        case WM_CLOSE: AskToClose(Closing::Window); return 0;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION: if (wp) AskToClose(Closing::Parent); return 0;
        case WM_POWERBROADCAST:
            if (wp == PBT_APMSUSPEND && session) BeginSave();
            return TRUE;
        case WM_DESTROY:
            try { Remember(); } catch (...) {}
            Usage(false); PostQuitMessage(0); return 0;
        case WM_GETMINMAXINFO: {
            const auto dpi = GetDpiForWindow(window);
            auto rect = R(0, 0, MinimumWidth, Header + Body);
            AdjustWindowRectExForDpi(&rect, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, FALSE, 0, dpi);
            auto* info = reinterpret_cast<MINMAXINFO*>(lp);
            info->ptMinTrackSize = {rect.right - rect.left, rect.bottom - rect.top - GetSystemMetricsForDpi(SM_CYCAPTION, dpi)};
            return 0;
        }
        case WM_DPICHANGED: {
            auto rect = reinterpret_cast<RECT*>(lp);
            SetWindowPos(window, nullptr, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
            Layout(); return 0;
        }
        case WM_SIZE:
            if (opened) Usage(wp != SIZE_MINIMIZED && IsWindowVisible(window));
            if (wp != SIZE_MINIMIZED) Layout();
            UpdateDisplayTimer();
            return 0;
        case WM_SHOWWINDOW: if(!wp&&displayTimer){KillTimer(window,2);displayTimer=false;} return 0;
        case WM_EXITSIZEMOVE: Remember(); return 0;
        case WM_SETTINGCHANGE: case WM_THEMECHANGED: if (endpoint) Theme(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: Paint(); return 0;
        case WM_DRAWITEM: DrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        case WM_COMMAND: if (HIWORD(wp) == BN_CLICKED && !modal) Command(LOWORD(wp)); return 0;
        }
        return DefWindowProcW(window, message, wp, lp);
    }
};

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE) {
        auto* app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        app->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        return TRUE;
    }
    auto app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!app) return DefWindowProcW(window, message, wp, lp);
    try { return app->Message(message, wp, lp); }
    catch (...) {
        auto detail = Wide(recording::CurrentFailure());
        if (message != WM_PAINT && message != WM_DRAWITEM && !app->modal && IsWindowVisible(window)) {
            try { app->Failure(L"录音机操作未完成。", L"The recorder operation could not be completed.", detail); } catch (...) {}
        }
        return 0;
    }
}
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    using namespace zbox;
    using namespace zbox::recorder;
    try {
        if (!NativeEndpoint::Requested()) return 1;
        ComApartment apartment;
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
        InitCommonControlsEx(&controls);
        App app;
        app.manifest = ReadOwnNativeManifest();
        WNDCLASSW cls{};
        cls.hInstance = instance;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.hIcon = ui::AppIcon();
        cls.lpfnWndProc = WindowProc;
        cls.lpszClassName = L"zBox.VoiceRecorder";
        Check(RegisterClassW(&cls) != 0, "Recorder window class");
        auto window = CreateWindowExW(WS_EX_TOOLWINDOW, cls.lpszClassName, L"录音机", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                      CW_USEDEFAULT, CW_USEDEFAULT, 580, 560, nullptr, nullptr, instance, &app);
        Check(window != nullptr, "Recorder window");
        app.titleBar.Attach(window, [&app] { app.endpoint->OpenSettings(); }, 44);
        app.CreateControls();
        app.endpoint = std::make_unique<NativeEndpoint>(window, Request, ParentClosed, app.manifest);
        Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices;
        auto notifications=Microsoft::WRL::Make<DeviceNotifications>(window);
        const bool observing=notifications&&SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,
            CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&devices)))&&SUCCEEDED(devices->RegisterEndpointNotificationCallback(notifications.Get()));
        auto result = MessageLoop(window);
        if(observing)devices->UnregisterEndpointNotificationCallback(notifications.Get());
        app.endpoint.reset();
        ui::ClearImages();
        return result;
    } catch (...) {
        OutputDebugStringA(recording::CurrentFailure().c_str());
        return 1;
    }
}
