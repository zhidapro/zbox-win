#include "runtime.hpp"
#include "market.hpp"
#include "market_public.hpp"
#include <deque>
#include "host_update.hpp"
#include "velopack_update.hpp"
#include "web_request.hpp"
#include <future>
#include <fstream>
#include <sstream>
#include "image.hpp"
#include "screenshot_edit.hpp"
#include <shellapi.h>
#include <shlobj.h>
#include <propkey.h>
#include "host_feedback.hpp"
#include <commctrl.h>
#include <commdlg.h>
#include <uxtheme.h>
#include <thread>
#include <atomic>
#include <functional>
#include <imm.h>
#include <map>
#include <set>
#include "ui.hpp"
#include "host_tray.hpp"
#include "host_tray_resource.h"
#include "host_bootstrap.hpp"
#include "host_web_settings.hpp"
#include "host_local_app.hpp"
#include "host_prompt_settings.hpp"
#include "io_path.hpp"
#include "recovery_ui.hpp"
#include "host_hotkeys.hpp"
#include "switch_targets.hpp"
#include "window_layout.hpp"
#include "clipboard_history.hpp"
#include "habit_core.hpp"
#include "input_source_editor.hpp"
#include "recording_core.hpp"
#include "recorder_audio.hpp"
#include "screen_color.hpp"
#include <mmsystem.h>
#include "paste_target.hpp"
#include "reply_ui.hpp"
#include "search_edit.hpp"
#include <wrl/client.h>
#include <wincodec.h>
#include "host_hotkey_preferences.hpp"
#include "product_catalog.hpp"
#include "host_backdrop.hpp"
#include "host_autostart.hpp"
#include "usage_session_ledger.hpp"
#include "usage_history.hpp"
#include "capture_result.hpp"
#include <charconv>
#include <cmath>
#include <windowsx.h>
#include <ctime>
#ifdef ZBOX_HOST_VALIDATION
#include "validation_busy_trace.hpp"
#include "../tests/host_update_fixture.hpp"
namespace updateBackend=zbox::validation_updates;
#else
namespace updateBackend=zbox::vupdates;
#endif
#ifdef ZBOX_CHANNEL_VALIDATION
#include "validation_channel_trace.hpp"
#endif

using namespace zbox;
namespace {
constexpr UINT TrayMessage=WM_APP+10,WorkDone=WM_APP+11,WakeMessage=WM_APP+12,ChildExited=WM_APP+13,UsageChanged=WM_APP+14,AppSettingsRequested=WM_APP+15,PasteRequested=WM_APP+17,SettingsPatchRequested=WM_APP+18,RecordingSettingsRefresh=WM_APP+19;
const UINT TaskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
constexpr int FollowWechatButton=209,MinimizeWindowButton=216,MaximizeWindowButton=220,CloseWindowButton=217;
constexpr int GiteeRepositoryButton=218,GitHubRepositoryButton=219;
constexpr int ColorPickerTile=28,ColorPickerStart=28000,ColorPickerFormat=28001,ColorPickerUppercase=28002,ColorPickerPrefix=28003;
int homeResults=0;
struct SettingsPatchRequest {std::string app;uint64_t session;std::map<std::string,std::string> values;};
std::vector<std::unique_ptr<SettingsPatchRequest>> pendingSettingsPatches;
#ifdef ZBOX_HOST_VALIDATION
constexpr UINT ValidationUsageFixture=WM_APP+30;
bool validationUsageFixture=false;
#endif
constexpr int Home=0,Discover=1,My=2,General=3,CaptureSettings=4,PinSettings=5,About=6,Feedback=7,CapturePinSettings=8,ImportedSettings=9,Statistics=10,Details=11,Welcome=12,LocalPreview=13,LocalDetails=14;
HWND mainWindow{},search{};
HFONT font{},searchFont{};
std::unique_ptr<InstalledNativeSupervisor> supervisor;
std::filesystem::path dataRoot,staging;
#ifdef ZBOX_CHANNEL_VALIDATION
std::filesystem::path channelTraceRoot;
void DumpChannelTrace() noexcept {
    try {
        if(channelTraceRoot.empty())return;
        auto path=channelTraceRoot/L"channel-trace.csv";
        HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return;
        size_t count{},dropped{};auto records=validation::Snapshot(count,dropped);
        for(size_t i=0;i<count;++i){const auto& r=records[i];char line[256]{};int length=sprintf_s(line,"%llu,%u,%lu,%lu,%lu,%u,%lu,%u,%llu\r\n",r.tick,static_cast<unsigned>(r.event),r.error,r.processWait,r.exitCode,r.flags,r.pid,static_cast<unsigned>(r.action),r.request);DWORD written{};if(length<=0||!WriteFile(file,line,static_cast<DWORD>(length),&written,nullptr)||written!=static_cast<DWORD>(length))break;}
        if(dropped){char line[64]{};int length=sprintf_s(line,"dropped,%llu\r\n",static_cast<unsigned long long>(dropped));DWORD written{};if(length>0)WriteFile(file,line,static_cast<DWORD>(length),&written,nullptr);}
        CloseHandle(file);
    } catch(...) { /* Diagnostics must not affect the application. */ }
}
#endif
HostPreferences preferences;
#include "host_window.inc"
std::vector<recording::Device> recordingMicrophones,recordingCameras;std::map<int,std::vector<std::pair<std::string,std::wstring>>> recordingChoices;
std::vector<appswitch::Item> switchTargets;bool switchTargetsReady=true,switchRecoveryRequired=false;
layout::Target layoutLastExternal;
void CALLBACK RememberLayoutWindow(HWINEVENTHOOK,DWORD,HWND window,LONG,LONG,DWORD,DWORD){wchar_t name[128]{};GetClassNameW(window,name,128);if(std::wstring_view(name).starts_with(L"ZBox.Layout"))return;auto target=layout::Identify(window,GetCurrentProcessId());if(target.window)layoutLastExternal=target;}
std::string LayoutShortcutKey(size_t index){auto id=std::string(layout::Actions[index].id);for(auto&c:id)if(c>='A'&&c<='Z')c+=32;return "official.layout:"+id;}
bool LayoutHoverEnabled();void SyncBackgroundApp(const std::string&);void SyncBackgroundApps(struct Result&);void RunLayout(const std::string&);void ToggleLayoutHover();
clipboard::PasteTarget clipboardTarget,replyTarget;
void OpenReplyPanel();
std::optional<std::pair<std::string,uint64_t>> pendingClipboardPaste;
void OpenClipboardPanel();void ClipboardSettingsChanged();void AddClipboardExcluded();
void Navigate(int destination);
void ActivateSwitchTarget(const std::string&);
std::optional<HostPreferences> shortcutBefore;
ui::ReminderContext context;
std::unique_ptr<HostHotkeys> shortcuts;
std::map<int,std::pair<HWND,std::string>> shortcutEditors;
std::map<std::string,LightAppData> appData;
std::map<std::string,bool> closeReminders;
ui::ThemePalette palette=ui::Colors(context);
UsageSessionLedger usageLedger;
usage::History usageHistory;
bool historyReady=false;
std::wstring historyError;
std::map<std::string,uint64_t> usageSessions;
uint64_t sessionNumber=0;
std::vector<std::string> installedIDs;
std::map<std::string,InstalledPlugin> registeredApps;
std::set<std::string> unreadableAppRecords;
std::vector<PluginManifest> importedApps;
std::string importedID;
struct UpdateResult {std::optional<vupdates::Release> release;std::filesystem::path installer;std::wstring error;};
std::future<UpdateResult> updateJob;
std::optional<vupdates::Release> availableUpdate;
std::atomic<bool> cancelUpdate=false;
std::atomic<unsigned> updateProgress=0;
bool updateDownloading=false,updateInApp=false,updateCheckRequested=false;
bool updateApplyPending=false,updateRestartRequested=false;
std::filesystem::path updateInstaller;
std::thread worker;
std::atomic<bool> busy=false;
#ifdef ZBOX_HOST_VALIDATION
ValidationBusyTrace busyTrace;
std::uint64_t busyOperation=0;
#endif
Image captureSettingsPreview;
std::wstring status,query;
std::vector<HWND> controls;
#ifdef ZBOX_HOST_VALIDATION
void TraceControls() {
    for(auto control:controls) {
        int id=GetDlgCtrlID(control);
        if(id==10||id==200||id==320||id==324||id==342)
            busyTrace.Record("control",busyOperation,static_cast<unsigned>(id),busy,IsWindowEnabled(control));
    }
}
#endif
int page=Home,selected=0,settingsReturnPage=My;std::wstring marketQuery;
size_t detailIndex=0;
int scrollY=0;
bool hiddenToTray=false,captureEnabled=true,pinEnabled=true;
bool loginStartup=false,loginStartupAvailable=false;
#ifdef ZBOX_HOST_VALIDATION
constexpr auto StartupRegistryPath=L"Software\\zBox\\Validation\\Startup";
#else
constexpr auto StartupRegistryPath=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#endif
std::wstring StartupCommand(bool legacy=false){return AutostartCommand((ExeDirectory()/(legacy?L"zbox-host.exe":L"ZBox.exe")).wstring());}
bool ReadLoginStartup(bool repair=false,bool firstUse=false){
    return RestoreAutostart(HKEY_CURRENT_USER,StartupRegistryPath,StartupCommand(),StartupCommand(true),repair,firstUse);
}
bool previewMode=false;
#ifdef ZBOX_HOST_VALIDATION
constexpr bool PortableHost=false;
std::wstring sdkPreviewFile;
#else
constexpr bool PortableHost=ZBOX_PORTABLE_BUILD;
#endif
bool capturePinEnabled=false;
bool searchComposing=false;
void Relayout();
std::wstring inputRuleQuery;HWND inputRuleSearch{};
std::vector<inputsource::Rule> inputRules;std::vector<inputsource::Source> inputSources;
std::string inputSourceError;
std::map<int,std::pair<RECT,std::wstring>> inputRuleHints;
struct LocalReview {
    std::deque<std::filesystem::path> paths;
    std::string expectedID;
    std::shared_ptr<PreparedPlugin> package;
    Image icon;
    std::wstring error;
    size_t total=0,installed=0;
    bool rollback=false,sourceConfirmed=false,reinstall=false,repair=false;
    std::vector<std::string> repairGrants;
};
std::shared_ptr<LocalReview> localReview;
std::wstring localReceipt;
std::string localDetailID;
const PluginManifest* LocalManifest(const std::string& id){
    auto found=std::find_if(importedApps.begin(),importedApps.end(),[&](const auto& app){return app.id==id&&localApp::Offline(app);});
    return found==importedApps.end()?nullptr:&*found;
}
struct Result { std::function<void()> completed; bool marketCommit=false,marketCancelled=false;std::wstring marketError,notice;std::string inputError;std::wstring status,pickerError;bool restorePickerHost=false; bool quit=false,updateApplyAttempted=false,retryAfterExit=false,installationChanged=false; std::string app; };
void RenderPage();
bool pageRefreshPending=false,liveResize=false,historyTimer=false;
std::atomic_bool usageMessagePending=false;
#include "host_market_state.inc"
void UpdateHistoryTimer(){
    if(!mainWindow)return;
    const bool needed=usageHistory.HasActiveWindows()||!historyError.empty()||
        (page==Statistics&&IsWindowVisible(mainWindow)&&!IsIconic(mainWindow));
    if(needed&&!historyTimer)historyTimer=SetTimer(mainWindow,75,5000,nullptr)!=0;
    if(!needed&&historyTimer){KillTimer(mainWindow,75);historyTimer=false;}
}
#include "host_translator.hpp"
std::wstring HostLabel(const std::wstring& text,bool english){
    if(english){
        if(text==L"SQL助手")return L"SQL Assistant";
        for(const auto& app:Catalog)if(*app.englishName&&text==app.name)return app.englishName;
    }
    return ui::Localize(text,english);
}
void Notice(const wchar_t* message) {ui::ConfirmReminder(mainWindow,{{L"提醒",message,L"",L"",L"返回"},{L"Notice",ui::Localize(message,true),L"",L"",L"Back"}},context);}
std::map<std::string,std::string> RuntimeContext(const std::string& id=""){auto json=ReadLightAppSettings(dataRoot,"official.json");std::map<std::string,std::string> values{{"jsonIndent",json.contains("indent")?json.at("indent"):"2"},{"dataRoot",Utf8(dataRoot.wstring())},{"language",preferences.language=="auto"?(PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_CHINESE?"zh-CN":"en"):preferences.language},{"theme",preferences.theme},{"skin",preferences.skin},{"closeReminder",closeReminders.contains(id)&&closeReminders.at(id)?"true":"false"}};
    if(auto app=LocalManifest(id)){
        auto item=registeredApps.find(id);
        values["localWebGrants"]=item==registeredApps.end()?"":localApp::Grants(*app,item->second.grants);
    }
    if(id=="official.prompt-library")values["closeReminder"]="true";
    if(id==colorpicker::ID){
        auto saved=ReadLightAppSettings(dataRoot,id);
        for(const auto* key:{"format","uppercase","prefix"})if(auto found=saved.find(key);found!=saved.end())values.emplace(*found);
    }
    return values;
}
void RefreshInstalled(const std::string& changed={}){
    try{switchTargets=appswitch::ReadTargets(dataRoot);switchTargetsReady=!switchRecoveryRequired;}catch(...){switchTargetsReady=false;}
    std::map<std::string,std::string> failures;
    // During a batch only revalidate the affected generation. A full launch
    // still verifies every installed tree and obtains its manifest under lock.
    auto registerApp=[&](const InstalledPlugin& state,const std::string& bytes,const std::filesystem::path& current){
        const auto& id=state.id;
        if(state.source==PackageSource::Bundled&&std::none_of(Catalog.begin(),Catalog.end(),
            [&](const auto& item){return id==item.id;}))return;
        try{
            auto manifest=ReadPluginManifest(bytes,WindowsHost,state.source,current);
            if(!appData.contains(id)){
                auto data=ReadLightAppData(dataRoot,id);
                if(localApp::Offline(manifest)&&!std::filesystem::exists(IoPath(dataRoot/L"business"/Wide(id)/L"preferences.json")))data.closeReminder=true;
                appData.emplace(id,data);closeReminders.emplace(id,data.closeReminder);
            }
            if(id!="official.screenshot"&&id!="official.pin"&&id!="official.capture-pin")
                importedApps.push_back(std::move(manifest));
            registeredApps.emplace(id,state);
        }catch(const std::exception& error){failures[id]=error.what();}
    };
    if(changed.empty()){
        registeredApps.clear();importedApps.clear();unreadableAppRecords.clear();
        PluginInstaller::InstalledRecords(dataRoot,&failures,registerApp);
    }else{
        registeredApps.erase(changed);unreadableAppRecords.erase(changed);
        std::erase_if(importedApps,[&](const auto& item){return item.id==changed;});
        try{PluginInstaller::Inspect(dataRoot,changed,registerApp);}
        catch(const std::exception& error){failures[changed]=error.what();}
        std::sort(importedApps.begin(),importedApps.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    }
    installedIDs.clear();
    for(const auto& [id,state]:registeredApps)installedIDs.push_back(id);
    auto enabled=[&](const char* id){auto item=registeredApps.find(id);return item!=registeredApps.end()&&item->second.enabled;};
    captureEnabled=enabled("official.screenshot");pinEnabled=enabled("official.pin");capturePinEnabled=enabled("official.capture-pin");
    if(!failures.empty()){status=context.english?L"Some light apps are unavailable. Check the files for: ":L"部分轻应用暂不可用，请检查本地文件：";for(const auto& [id,error]:failures){(void)error;unreadableAppRecords.insert(id);status+=Wide(id)+L" ";}}
}

std::map<std::string,WORD> ShortcutKeys(const HostPreferences& prefs){
    std::map<std::string,WORD> result;
    auto add=[&](const std::string& id){if(auto key=prefs.windowsShortcuts.find(id);key!=prefs.windowsShortcuts.end())result.emplace(*key);};
    auto enabled=[](const std::string& id){auto state=registeredApps.find(id);return state!=registeredApps.end()&&state->second.enabled;};
    add("host");
    if(captureEnabled)add("official.screenshot");
    if(capturePinEnabled)add("official.capture-pin");
    if(pinEnabled)for(const auto* id:{"official.pin","official.pin:clipboard","official.pin:toggle"})add(id);
    if(switchTargetsReady&&enabled("official.switch"))for(const auto& item:switchTargets)result.emplace("official.switch:"+item.id,item.shortcut);
    if(enabled("official.layout"))for(size_t i=0;i<layout::Actions.size();++i)add(LayoutShortcutKey(i));
    if(enabled(recorder::ID))for(const auto* id:recorder::ShortcutIDs)add(id);
    for(const auto& app:importedApps)
        if(app.id!="official.switch"&&app.id!="official.layout"&&app.id!=recorder::ID&&enabled(app.id))add(app.id);
    return result;
}
std::wstring shortcutIssue;
bool RegisterShortcuts(){if(previewMode)return true;auto cleanup=shortcuts->RetryCleanup();auto result=shortcuts->Reconcile(ShortcutKeys(preferences));shortcutIssue=context.english?L"Shortcut registration or release could not be confirmed. Check settings.":L"快捷键注册或释放状态未确认，请检查设置。";
    if(result.failedKey){auto key=result.failedKey;std::wstring title;if(HIBYTE(key)&HOTKEYF_CONTROL)title+=L"Ctrl+";if(HIBYTE(key)&HOTKEYF_ALT)title+=L"Alt+";if(HIBYTE(key)&HOTKEYF_SHIFT)title+=L"Shift+";wchar_t name[80]{};GetKeyNameTextW(static_cast<LONG>((MapVirtualKeyW(LOBYTE(key),MAPVK_VK_TO_VSC)<<16)|((HIBYTE(key)&HOTKEYF_EXT)?1u<<24:0)),name,80);title+=name;shortcutIssue=(context.english?L"Shortcut unavailable: ":L"快捷键被占用或不可用：")+title+(context.english?L". Change or clear it in settings.":L"，请在设置中更改或清除。");}
    return !cleanup.pendingCount&&!result.registrationFailed&&!result.wrongThread&&!result.busy&&!result.pendingCount&&result.commit!=HostHotkeyCommit::Unknown;}
void AddDefaultShortcuts(){
    auto next=preferences;
    auto add=[&](const std::string& id,WORD key){
        if(next.windowsShortcuts.contains(id))return;
        // Newly bundled defaults must not claim a combination the user already saved.
        if(key&&std::any_of(next.windowsShortcuts.begin(),next.windowsShortcuts.end(),[key](const auto& binding){
            return (binding.second&0x07ff)==(key&0x07ff);
        }))key=0;
        next.windowsShortcuts.emplace(id,key);
    };
    for(const auto& [id,key]:HostPreferences{}.windowsShortcuts)
        if(id.starts_with("official.")&&id.find(':')==std::string::npos)add(id,key);
    constexpr WORD keys[]={0x0643,0x064d,0x0655,0x0644,0x064c,0x0652,0,0,0,0,0,0x0f26,0x0f28};
    for(size_t i=0;i<layout::Actions.size();++i)add(LayoutShortcutKey(i),keys[i]);
    if(next.windowsShortcuts!=preferences.windowsShortcuts){SaveHostPreferences(dataRoot,next);preferences=std::move(next);}
}
void PostUsage(UsageSessionLedger::Event notice){usageHistory.Post(notice);usageLedger.Post(std::move(notice));if(!usageMessagePending.exchange(true)&&!PostMessageW(mainWindow,UsageChanged,0,0))usageMessagePending=false;}
void RecordHostAction(const std::string& id){
    static std::atomic_uint64_t executions=0;
    PostUsage({id,std::to_string(++executions),UsageSessionLedger::HostActions,GetTickCount64(),false,false,true});
}
void DrainHistory(){try{if(!historyReady){std::map<std::string,usage::LegacyTotals> legacy;for(const auto& [id,data]:appData)legacy.emplace(id,usage::LegacyTotals{data.opens,data.visibleMilliseconds});usageHistory.Initialize(dataRoot/L"usage-history.dat",legacy);historyReady=true;}usageHistory.Drain(usage::Now(),GetTickCount64());historyError.clear();}catch(const std::exception&){historyError=context.english?L"Could not save statistics; retrying automatically.":L"统计保存失败，将自动重试。";}}
void DrainUsage(){DrainHistory();usageLedger.Drain([](const std::string& id,uint64_t opens,uint64_t milliseconds){auto next=appData.at(id);if(opens>UINT64_MAX-next.opens||milliseconds>UINT64_MAX-next.visibleMilliseconds)throw std::runtime_error("usage_overflow");next.opens+=opens;next.visibleMilliseconds+=milliseconds;SaveLightAppData(dataRoot,id,next);appData.at(id)=next;});}
void FinishUsage(const std::string& id){auto found=usageSessions.find(id);if(found==usageSessions.end())return;PostUsage({id,{},found->second,GetTickCount64(),false,true});usageSessions.erase(found);}
bool CollectSession(const std::string& id){if(supervisor->Contains(id)&&!supervisor->CollectExited(id))return false;FinishUsage(id);return true;}
void EnsureSession(const std::string& id){if(!CollectSession(id))return;if(sessionNumber==UsageSessionLedger::HostActions-1)throw std::runtime_error("usage_session_overflow");auto session=++sessionNumber;usageSessions.emplace(id,session);try{supervisor->Start(id,RuntimeContext(id),5000,[id,session](const ControlMessage& message){if(message.action=="settings.patch"){auto request=std::make_unique<SettingsPatchRequest>(SettingsPatchRequest{id,session,message.values});if(PostMessageW(mainWindow,SettingsPatchRequested,0,reinterpret_cast<LPARAM>(request.get())))request.release();}else if(message.action=="settings.open"||message.action=="paste.request"){auto request=std::make_unique<std::pair<std::string,uint64_t>>(id,session);if(PostMessageW(mainWindow,message.action=="paste.request"?PasteRequested:AppSettingsRequested,0,reinterpret_cast<LPARAM>(request.get())))request.release();}else PostUsage({id,message.id,session,GetTickCount64(),message.action=="usage.opened",false,message.action=="usage.performed"});});}catch(...){FinishUsage(id);throw;}supervisor->NotifyExit(id,mainWindow,ChildExited);}
bool PrepareSessionClose(const std::string& id){
    supervisor->BeginPrepareClose(id);
    return supervisor->WaitPrepareClose(id,INFINITE)==ClosePreparation::Allowed;
}
bool CloseSession(const std::string& id,bool disable=false){
    if(CollectSession(id))return true;
    if(!PrepareSessionClose(id))return false;
    if(disable)supervisor->Disable(id);else supervisor->Stop(id);
    FinishUsage(id);
    return true;
}
void RequireResult(const NativeCallResult& result){if(!result.result.ok)throw std::runtime_error(result.result.message.value_or(result.result.code.value_or("action_failed")));}
using UpdateSessions=std::map<std::string,bool>; // Previously running ID and whether its ordinary window was visible.
UpdateSessions hostUpdateSessions;
void StopBundledForUpdate(const std::string& id,UpdateSessions& stopped){
    const auto app=std::find_if(Catalog.begin(),Catalog.end(),[&](const auto& item){return id==item.id;});
    struct Visibility {DWORD pid;bool visible=false;} state{supervisor->Pid(id)};
    if(app!=Catalog.end()&&std::string_view(app->homeEntry)=="window"){
        EnumWindows([](HWND window,LPARAM param)->BOOL{
            auto& watch=*reinterpret_cast<Visibility*>(param);DWORD pid{};
            GetWindowThreadProcessId(window,&pid);
            if(pid!=watch.pid||!IsWindowVisible(window)||GetWindow(window,GW_OWNER))return TRUE;
            watch.visible=true;return FALSE;
        },reinterpret_cast<LPARAM>(&state));
    }
    supervisor->Stop(id);
    stopped.emplace(id,state.visible);FinishUsage(id);
}
void ResumeUpdateSessions(const UpdateSessions& stopped,Result& result){
    for(const auto& [id,show]:stopped){
        try{
            auto state=PluginInstaller::Read(dataRoot,id);
            if(!state||!state->installed||!state->enabled||state->source!=PackageSource::Bundled)continue;
            EnsureSession(id);
            if(show)RequireResult(supervisor->Call(id,"open",{},false,5000));
        }catch(const std::exception& e){result.status+=Wide(id)+L": "+Wide(e.what())+L" ";}
    }
}
void SaveUpdateSessions(const UpdateSessions& sessions){
    std::ostringstream out;for(const auto& [id,show]:sessions)out<<id<<' '<<show<<'\n';
    SaveHostState(dataRoot,HostStateFile::UpdateSessions,out.str());
}
void StartAfterHostLaunch(Result& result){
    const auto bytes=ReadHostState(dataRoot,HostStateFile::UpdateSessions);
    if(!bytes.empty()){
        UpdateSessions sessions;std::istringstream input(bytes);std::string id;bool show;
        while(input>>id>>show){
            auto app=std::find_if(Catalog.begin(),Catalog.end(),[&](const auto& item){return id==item.id;});
            if(app!=Catalog.end())sessions.emplace(id,show&&std::string_view(app->homeEntry)=="window");
        }
        SaveUpdateSessions({});ResumeUpdateSessions(sessions,result);
    }
    SyncBackgroundApps(result);
}
void Tray(bool add) {
    if(previewMode) return;
    NOTIFYICONDATAW icon{sizeof(icon)}; icon.hWnd=mainWindow; icon.uID=1;
    if(!add){Shell_NotifyIconW(NIM_DELETE,&icon);return;}
    HICON trayIcon{};
    LoadIconMetric(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ZBOX_TRAY_ICON_ID),LIM_SMALL,&trayIcon);
    icon.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;
    icon.uCallbackMessage=TrayMessage; icon.hIcon=trayIcon?trayIcon:ui::AppIcon(); wcscpy_s(icon.szTip,context.english?L"ZBox · Click to open":L"ZBox · 单击打开");
    if(!Shell_NotifyIconW(NIM_MODIFY,&icon))Shell_NotifyIconW(NIM_ADD,&icon);
    if(trayIcon)DestroyIcon(trayIcon);
}
#include "host_update_progress.inc"
bool IsWindowButton(int id){return id==MinimizeWindowButton||id==MaximizeWindowButton||id==CloseWindowButton;}
void Begin(std::function<void(Result&)> action) {
    if(busy.exchange(true)) { Notice(L"当前操作尚未结束，请先完成或取消。 "); return; }
#ifdef ZBOX_HOST_VALIDATION
    busyTrace.Record("begin",++busyOperation,0,true);
#endif
    if(worker.joinable()) worker.join();
    for(auto control:controls){
        int id=GetDlgCtrlID(control);
        if(!IsWindowButton(id)&&(id!=404||!HostUpdateActive()))EnableWindow(control,FALSE);
    }
#ifdef ZBOX_HOST_VALIDATION
    TraceControls();
#endif
    worker=std::thread([action=std::move(action)] {
        auto result=std::make_unique<Result>();
        try { action(*result); } catch(const ControlChannelError& error) {if(error.code=="peer_exited_retry")result->retryAfterExit=true;else result->status=L"操作失败："+Wide(error.what());} catch(const std::exception& error) { result->status=L"操作失败："+Wide(error.what()); }
        PostMessageW(mainWindow,WorkDone,0,reinterpret_cast<LPARAM>(result.release()));
    });
}
void ResumeAfterFailedHostUpdate(){
    if(hostUpdateSessions.empty())return;
    Begin([sessions=std::exchange(hostUpdateSessions,{})](Result& result){
        SaveUpdateSessions({});ResumeUpdateSessions(sessions,result);SyncBackgroundApps(result);
    });
}
void Capture(CaptureMode mode,const std::string& id="official.screenshot") {
    auto state=PluginInstaller::Read(dataRoot,id);if(!state||!state->installed||!state->enabled) { Notice(context.english?L"Enable this light app in its settings first.":L"请先在设置中启用此轻应用。"); return; }
    if(busy) return;
    Begin([mode,id](Result& result) {
        result.app=id;EnsureSession(result.app);auto reply=supervisor->Call(result.app,"capture",{{"mode",mode==CaptureMode::Window?"window":mode==CaptureMode::Monitor?"monitor":"region"}},false,INFINITE);RequireResult(reply);auto& values=reply.result.values;auto outcome=CaptureResultBase(values.at("status"));
        result.status=outcome=="copied"?L"截图已复制到剪贴板":outcome=="saved"?L"PNG 已保存到所选位置":outcome=="pinned"?L"已创建贴图":L"";
        if(!CaptureResultRetainsPins(values.at("status")))CloseSession(result.app);
    });
}
void PinSource(Op op) {
    if(!pinEnabled) { Notice(context.english?L"Enable Pinned images in its settings first.":L"请先在贴图展示设置中启用轻应用。"); return; }
    Begin([op](Result& result) {result.app="official.pin";if(op==Op::CloseAll){result.status=CloseSession(result.app)?L"贴图已关闭":L"已保留贴图";return;}EnsureSession(result.app);auto reply=supervisor->Call(result.app,op==Op::File?"pin.file":op==Op::Toggle?"pin.toggle":op==Op::Clipboard?"pin.clipboard":"open",{},false,INFINITE);RequireResult(reply);result.status=reply.result.values.at("status")=="cancelled"?L"已取消选择图片":L"贴图已显示 · 滚轮缩放 / Ctrl+滚轮透明度 / 右键菜单";});
}
void Quit() {
    if(busy&&updateRestartRequested)return;
    if(!LeaveTranslatorEditor()){updateRestartRequested=false;return;}
    if(busy) { updateRestartRequested=false;Notice(L"请先结束当前截图或等待操作完成，再退出 ZBox。 "); return; }
    SaveHostWindow();
    Begin([updating=updateRestartRequested](Result& result){
        if(updating)hostUpdateSessions.clear();
        // No session is stopped until every running app has approved closing.
        // A veto leaves all other documents and clipboard sessions usable.
        std::vector<std::string> ready;
        for(const auto& id:installedIDs){
            if(CollectSession(id))continue;
            result.app=id;
            if(!PrepareSessionClose(id)){
                result.status=context.english?L"Quit cancelled. Your apps are still open.":L"已取消退出，保留轻应用内容。";
                return;
            }
            ready.push_back(id);
        }
        for(const auto& id:ready){
            if(CollectSession(id))continue;
            result.app=id;
            if(updating&&registeredApps.at(id).source==PackageSource::Bundled)
                StopBundledForUpdate(id,hostUpdateSessions);
            else {supervisor->Stop(id);FinishUsage(id);}
        }
        if(updating&&!hostUpdateSessions.empty())SaveUpdateSessions(hostUpdateSessions);
        result.quit=true;
    });
}
void ShowUpdateNotice(const std::wstring& chinese,const std::wstring& english,const std::wstring& detail={}){
    ui::ConfirmReminder(mainWindow,{{L"软件更新",chinese,detail,L"",L"确定"},
                                    {L"Software update",english,detail,L"",L"OK"}},context);
}
std::wstring UpdateCheckLabel(){
    if(HostUpdateActive())return context.english?L"View progress":L"查看升级进度";
    if(updateCheckRequested)return context.english?L"Checking…":L"正在检查…";
    return context.english?L"Check for updates":L"检查更新";
}
void RefreshUpdateCheckLabel(){
    if(auto button=GetDlgItem(mainWindow,403)){
        SetWindowTextW(button,UpdateCheckLabel().c_str());
        InvalidateRect(button,nullptr,FALSE);
    }
}
void InstallHostUpdate();
void OfferHostUpdate(){
    const auto version=Wide(availableUpdate->version);
    if(updateInApp){
        if(ui::ConfirmReminder(mainWindow,{{L"发现新版本",L"ZBox "+version+L" 已可用。升级完成后将自动重启。",availableUpdate->msi?L"Windows 可能要求管理员授权。":L"",L"立即升级",L"稍后再说"},
                                          {L"Update available",L"ZBox "+version+L" is available. It will restart after updating.",availableUpdate->msi?L"Windows may ask for administrator approval.":L"",L"Update now",L"Later"}},context))InstallHostUpdate();
    }else{
        if(ui::ConfirmReminder(mainWindow,{{L"发现新版本",L"ZBox "+version+L" 已可用，可前往发行页下载。",L"",L"打开发行页",L"稍后再说"},
                                          {L"Update available",L"ZBox "+version+L" is available on the release page.",L"",L"Open release page",L"Later"}},context))InstallHostUpdate();
    }
}
void ScheduleHostUpdate(){
    updateApplyPending=true;
    RefreshUpdateDialog();
    SetTimer(mainWindow,80,200,nullptr);
    Relayout();
}
void CheckHostUpdate(bool manual){
    if(HostUpdateActive()){if(manual)ShowUpdateDialog();return;}
    if(!manual&&!updateInApp)return;
    if(!updateInstaller.empty()){
        if(manual)OfferHostUpdate();
        return;
    }
    if(manual){updateCheckRequested=true;RefreshUpdateCheckLabel();}
    if(updateJob.valid())return;
    cancelUpdate=false;updateJob=std::async(std::launch::async,[]{UpdateResult result;try{result.release=updateBackend::CheckLatest(WindowsHost.version,cancelUpdate);}catch(const std::exception& e){result.error=Wide(e.what());}return result;});
    SetTimer(mainWindow,80,200,nullptr);
}
void InstallHostUpdate(){
    if(HostUpdateActive()){ShowUpdateDialog();return;}
    if(!availableUpdate||updateJob.valid())return;
    if(!updateInApp){
        auto opened=ShellExecuteW(mainWindow,L"open",L"https://gitee.com/zhidapro/zbox-win/releases",nullptr,nullptr,SW_SHOWNORMAL);
        if(reinterpret_cast<INT_PTR>(opened)<=32)ShowUpdateNotice(L"无法打开发行页。",L"Could not open the release page.");
        return;
    }
    if(!updateInstaller.empty()){ScheduleHostUpdate();ShowUpdateDialog();return;}
    auto release=*availableUpdate;auto root=dataRoot;cancelUpdate=false;updateProgress=0;updateDownloading=true;RenderPage();
    updateJob=std::async(std::launch::async,[release,root]{UpdateResult result;try{result.installer=updateBackend::Download(release,root,cancelUpdate,updateProgress);}catch(const std::exception& e){result.error=Wide(e.what());}return result;});SetTimer(mainWindow,80,200,nullptr);
    ShowUpdateDialog();
}
void ApplyScheduledHostUpdate(){
    std::wstring incompatible;
    const auto& version=availableUpdate->version;
    for(const auto& [id,state]:registeredApps){
        const auto app=PluginInstaller::Describe(dataRoot,id,WindowsHost);
        if((app.minimumHostVersion&&ComparePluginVersions(version,*app.minimumHostVersion)<0)||
           (app.maximumHostVersion&&ComparePluginVersions(version,*app.maximumHostVersion)>0)){
            if(!incompatible.empty())incompatible+=L"\n";
            incompatible+=ui::Localize(Wide(app.name),context.english);
        }
    }
    if(!incompatible.empty()){
        if(updateDialog)DestroyWindow(updateDialog);
        Relayout();
        ShowUpdateNotice(L"以下轻应用在新版可能无法运行，升级已停止。",L"These light apps may not run on the new version. The update was stopped.",incompatible);
        return;
    }
    updateRestartRequested=true;
    Quit();
    if(!updateRestartRequested){if(updateDialog)DestroyWindow(updateDialog);Relayout();}
}
void ToggleLightApp(const std::string& id){
    if(!registeredApps.contains(id)||MarketPending(id))return;
    if(id==localDetailID)localReceipt.clear();
    Begin([id](Result& result){
        result.app=id;
        result.installationChanged=true;
        const auto state=PluginInstaller::Read(dataRoot,id);
        if(state&&state->enabled){
            if(!CloseSession(id,true)){result.status=L"已保留轻应用";return;}
            PluginInstaller::SetEnabled(dataRoot,id,false);
            result.status=L"轻应用已停用。";
            return;
        }
        if(!state||!state->installed)throw std::runtime_error("not_installed");
        if(id=="official.layout"){
            auto values=ReadLightAppSettings(dataRoot,id);
            values["hoverEnabled"]="true";
            SaveLightAppSettings(dataRoot,id,values);
        }
        PluginInstaller::SetEnabled(dataRoot,id,true);
        if(id==habit::ID){
            if(habit::Preferences(ReadLightAppSettings(dataRoot,id)).background){
                EnsureSession(id);
                RequireResult(supervisor->Call(id,"reminders.start",{},false,5000));
            }
        }else SyncBackgroundApp(id);
        result.status=L"轻应用已启用。";
    });
}
void OpenColorPicker(){
    if(busy)return;
    auto found=registeredApps.find(colorpicker::ID);
    if(found==registeredApps.end()||!found->second.enabled)return;
    const bool wasVisible=IsWindowVisible(mainWindow)&&!IsIconic(mainWindow);
    if(wasVisible){ShowWindow(mainWindow,SW_HIDE);DwmFlush();}
    Begin([wasVisible](Result& result){
        result.app=colorpicker::ID;
        try{
            EnsureSession(result.app);
            supervisor->UpdateContext(result.app,RuntimeContext(result.app));
            auto reply=supervisor->Call(result.app,"open",{},false,INFINITE);
            if(reply.result.ok||reply.result.code=="capture_cancelled")return;
            if(reply.result.message)result.pickerError=Wide(*reply.result.message);
        }catch(const std::exception&){}
        if(result.pickerError.empty())result.pickerError=context.english?L"Could not read the screen. Go back and try again.":L"无法读取屏幕。请返回后重试。";
        result.restorePickerHost=wasVisible;
    });
}
void OpenImported(const std::string& id){
    if(LocalManifest(id)&&(!registeredApps.contains(id)||!registeredApps.at(id).enabled)){
        Notice(context.english?L"Enable this light app in its settings first.":L"请先在设置中启用此轻应用。");
        return;
    }
    if(id==colorpicker::ID){OpenColorPicker();return;}
    if(id=="official.switch"||id=="official.layout"||id==clipboard::ID||id==inputsource::ID||id==reply::ID){
        importedID=id;ShowWindow(mainWindow,SW_RESTORE);Navigate(ImportedSettings);
        if(id==inputsource::ID&&!busy&&supervisor->Contains(id))Begin([id](Result& result){result.app=id;if(!CollectSession(id)){auto reply=supervisor->Call(id,"input-source.status",{},false,5000);RequireResult(reply);result.inputError=reply.result.values.at("lastError");}});
        return;
    }
    Begin([id](Result& result){
        result.app=id;
        EnsureSession(id);
        auto openContext=RuntimeContext(id);
        openContext["userOpenToken"]=std::to_string(GetTickCount64());
        supervisor->UpdateContext(id,openContext);
        // A background reminder session may already exist when the user first opens its window.
        if(id==habit::ID){
            if(auto pid=supervisor->Pid(id))AllowSetForegroundWindow(pid);
        }
        RequireResult(supervisor->Call(id,"open",{},false,INFINITE));
        result.status=L"轻应用窗口已打开";
    });
}
void RecorderShortcut(const std::string& shortcut) {
    const auto state = registeredApps.find(recorder::ID);
    if (state == registeredApps.end() || !state->second.enabled) return;
    const auto index = std::find(recorder::ShortcutIDs.begin(), recorder::ShortcutIDs.end(), shortcut);
    if (index == recorder::ShortcutIDs.end()) return;
    constexpr const char* actions[] = {recorder::StartAction, recorder::PauseAction, recorder::StopAction};
    const auto action = std::string(actions[index - recorder::ShortcutIDs.begin()]);
    if (action != recorder::StartAction && !supervisor->Contains(recorder::ID)) return;
    Begin([action](Result& result) {
        result.app = recorder::ID;
        if (action == recorder::StartAction) EnsureSession(recorder::ID);
        else if (CollectSession(recorder::ID)) return;
        auto response = supervisor->Call(recorder::ID, action, {}, false, 5000);
        if (response.result.code == "invalid_state") return;
        RequireResult(response);
    });
}
LRESULT CALLBACK IconButtonProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==WM_NCDESTROY)RemoveWindowSubclass(hwnd,IconButtonProc,2);
    if(msg==WM_GETDLGCODE&&wp==VK_RETURN) return DLGC_WANTALLKEYS|DLGC_BUTTON;
    if(msg==WM_KEYDOWN&&wp==VK_RETURN) { SendMessageW(GetParent(hwnd),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(hwnd),BN_CLICKED),reinterpret_cast<LPARAM>(hwnd)); return 0; }
    return DefSubclassProc(hwnd,msg,wp,lp);
}
void ApplyHomeQuery();
void ActivateHomeQuery();
void ActivateMarketQuery();
LRESULT CALLBACK SearchProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==WM_NCDESTROY){searchComposing=false;RemoveWindowSubclass(hwnd,SearchProc,2);}
    if(msg==WM_IME_STARTCOMPOSITION)searchComposing=true;
    if(msg==WM_IME_ENDCOMPOSITION){searchComposing=false;SetTimer(mainWindow,74,180,nullptr);}
    if(msg==WM_GETDLGCODE&&wp==VK_RETURN) return DLGC_WANTALLKEYS;
    if(msg==WM_KEYDOWN&&wp==VK_RETURN&&!searchComposing) {
        KillTimer(mainWindow,74);wchar_t value[128]{}; GetWindowTextW(hwnd,value,ARRAYSIZE(value)); query=value; scrollY=0;
        if(page==Home){ApplyHomeQuery();ActivateHomeQuery();}
        else{Relayout();if(search)SetFocus(search);if(page==Discover)ActivateMarketQuery();}
        return 0;
    }
    return DefSubclassProc(hwnd,msg,wp,lp);
}
std::wstring ControlText(HWND control){int length=GetWindowTextLengthW(control);std::wstring value(static_cast<size_t>(length)+1,L'\0');GetWindowTextW(control,value.data(),length+1);value.resize(length);return value;}
#include "host_ui.inc"
#include "host_translator.inc"
void Navigate(int destination){
    if(!LeaveTranslatorEditor()){importedID="official.translator";return;}
    if(page==LocalPreview&&destination!=LocalPreview)localReview.reset();
    if(page==Discover)marketQuery=query;
    if(destination!=page&&marketCatalog.IsCurrent()&&!MarketActive())marketNotice.clear();
    if(destination==Details||destination==LocalDetails){
        // Preserve the originating list while switching between local details and settings.
        if(page==My||page==Discover||page==Home){
            detailOrigin=page;detailQuery=query;detailScroll=scrollY;
        }else if(!(destination==LocalDetails&&page==ImportedSettings&&settingsReturnPage==LocalDetails)){
            detailOrigin=My;detailQuery.clear();detailScroll=0;
        }
    }
    if(destination!=page){
        if(destination==CaptureSettings||destination==PinSettings||destination==CapturePinSettings||destination==ImportedSettings)
            settingsReturnPage=page==Home?Home:page==LocalDetails&&importedID==localDetailID?LocalDetails:My;
        scrollY=0;
        section=0;
    }
    if(destination==ImportedSettings&&importedID=="official.switch"&&!switchTargetsReady){try{switchTargets=appswitch::ReadTargets(dataRoot);switchTargetsReady=true;if(!previewMode){auto recovered=shortcuts->RecoverFrom([&]()->std::optional<std::map<std::string,WORD>>{return ShortcutKeys(preferences);});if(recovered.commit==HostHotkeyCommit::Unknown)switchTargetsReady=false;else switchRecoveryRequired=false;}}catch(...){switchTargetsReady=false;}}
    if(destination==Details)LoadDetailManifest();
    if(destination==Discover||destination==My)RefreshMarket();
    const bool returning=(page==Details||page==LocalDetails)&&destination==detailOrigin;
    page=destination;
    query=returning?detailQuery:destination==Discover?marketQuery:L"";
    if(returning)scrollY=detailScroll;
    RenderPage();
}
#include "host_switch.inc"
#include "host_layout.inc"
#include "host_clipboard.inc"
#include "host_habit.inc"
#include "host_input_source.inc"
#include "host_market.inc"
void PromptFeedbackDraft(){
    auto description=ControlText(feedbackBody),contact=ControlText(feedbackContact);auto type=static_cast<int>(SendMessageW(feedbackType,CB_GETCURSEL,0,0));std::string text;
    try{text=FeedbackDraft(type,context.english,description,contact);}catch(const std::invalid_argument&){Notice(context.english?L"Describe the issue or suggestion before saving your draft.":L"写下遇到的问题或建议，再保存反馈草稿。");return;}
    std::filesystem::path directory;
#ifdef ZBOX_HOST_VALIDATION
    directory=dataRoot.parent_path()/L"Outputs"/L"zBox"/L"file";
#else
    if(PortableHost)directory=dataRoot/L"exports";
    else{
        PWSTR home{};Check(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile,0,nullptr,&home)),"User output folder");directory=std::filesystem::path(home)/L"zBox"/L"file";CoTaskMemFree(home);
    }
#endif
    std::filesystem::create_directories(directory);wchar_t path[32768]=L"zBox-反馈.txt";OPENFILENAMEW choice{sizeof(choice)};choice.hwndOwner=mainWindow;choice.lpstrFile=path;choice.nMaxFile=ARRAYSIZE(path);choice.lpstrInitialDir=directory.c_str();choice.lpstrFilter=L"Text (*.txt)\0*.txt\0\0";choice.lpstrDefExt=L"txt";choice.Flags=OFN_NOCHANGEDIR|OFN_OVERWRITEPROMPT;
    if(!GetSaveFileNameW(&choice)){if(CommDlgExtendedError())throw std::runtime_error("feedback_picker_failed");return;}SaveFeedbackDraft(std::filesystem::path(path),text);status=context.english?L"Feedback draft saved locally.":L"反馈草稿已保存到本机。";InvalidateRect(mainWindow,nullptr,FALSE);
}
LRESULT CALLBACK HostProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    try {
#ifdef ZBOX_HOST_VALIDATION
        if(msg==WM_APP+31){auto count=incompletePagePaints;if(wp)incompletePagePaints=0;return count;}
        if(msg==ValidationUsageFixture&&validationUsageFixture){
            if(wp==1){auto now=GetTickCount64();PostUsage({"official.pin","old",100,now,true});PostUsage({"official.pin","new",101,now,true});DrainUsage();return 1;}
            if(wp==2){PostUsage({"official.pin",{},100,GetTickCount64(),false,true});DrainUsage();return 1;}
            if(wp==3)return usageLedger.HasWindow("official.pin",101,"new")?1:0;
            if(wp==4&&!busy&&lp>=0&&static_cast<size_t>(lp)<switchTargets.size()){
                ActivateSwitchTarget(switchTargets[lp].id);
                return 1;
            }
            return 0;
        }
#endif
        if(msg==WM_CREATE) { mainWindow=hwnd; ImmAssociateContext(hwnd,nullptr); return 0; }
        if(TaskbarCreated&&msg==TaskbarCreated){
            if(preferences.menuBar||hiddenToTray)Tray(true);
            return 0;
        }
        if(msg==WM_WINDOWPOSCHANGED){
            const auto flags=reinterpret_cast<const WINDOWPOS*>(lp)->flags;
            const bool wasMaximized=hostMaximized;
            TrackHostBounds(hwnd);
            if(wasMaximized!=hostMaximized){
                if(auto button=GetDlgItem(hwnd,MaximizeWindowButton)){
                    auto& tip=tooltipText[button];
                    tip=MaximizeWindowLabel();
                    SetWindowTextW(button,tip.c_str());
                    SetButtonTooltip(button,tip,TTM_UPDATETIPTEXTW);
                    InvalidateRect(button,nullptr,FALSE);
                }
            }
            if(flags&SWP_SHOWWINDOW){
                if(hiddenToTray){hiddenToTray=false;if(!preferences.menuBar)Tray(false);}
                if(font&&pageRefreshPending)RenderPage();
                RefreshStatistics();
            }
            if(flags&(SWP_SHOWWINDOW|SWP_HIDEWINDOW))UpdateHistoryTimer();
        }
        if(msg==WM_NCCALCSIZE){
            auto& rect=wp?reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0]:*reinterpret_cast<RECT*>(lp);
            auto top=rect.top;
            DefWindowProcW(hwnd,msg,wp,lp);
            // Keep the native resize frame and reserve its top inset only when maximized.
            auto dpi=GetDpiForWindow(hwnd);
            rect.top=top+(IsZoomed(hwnd)?GetSystemMetricsForDpi(SM_CYSIZEFRAME,dpi)+GetSystemMetricsForDpi(SM_CXPADDEDBORDER,dpi):0);
            return 0;
        }
        if(msg==WM_NCHITTEST){
            POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd,&point);
            if(!IsZoomed(hwnd)&&point.y>=0&&point.y<Scale(hwnd,6)){
                RECT client{};GetClientRect(hwnd,&client);
                if(point.x<Scale(hwnd,6))return HTTOPLEFT;
                if(point.x>=client.right-Scale(hwnd,6))return HTTOPRIGHT;
                return HTTOP;
            }
            auto hit=DefWindowProcW(hwnd,msg,wp,lp);
            if(hit!=HTCLIENT)return hit;
            if(point.y>=0&&point.y<Scale(hwnd,page==Welcome?44:66)&&
               ChildWindowFromPointEx(hwnd,point,CWP_SKIPINVISIBLE)==hwnd)return HTCAPTION;
            return HTCLIENT;
        }
        if(msg==WM_PAINT) { Paint(hwnd); return 0; }
        if(msg==WM_ACTIVATE){
            if(LOWORD(wp)==WA_INACTIVE)ClearControlHover();
            for(int id:{200,201,206,202})
                if(auto tab=GetDlgItem(hwnd,id))InvalidateRect(tab,nullptr,FALSE);
        }
        if(wechatPopover){
            if((msg==WM_ACTIVATE&&LOWORD(wp)==WA_INACTIVE)||msg==WM_NCLBUTTONDOWN||
               (msg==WM_SHOWWINDOW&&!wp)||(msg==WM_SIZE&&wp==SIZE_MINIMIZED))CloseWechatPopover();
            if(msg==WM_LBUTTONDOWN||(msg==WM_PARENTNOTIFY&&LOWORD(wp)==WM_LBUTTONDOWN)){
                const POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                auto hit=ChildWindowFromPointEx(hwnd,point,CWP_SKIPINVISIBLE);
                if(hit!=wechatPopover&&hit!=GetDlgItem(hwnd,FollowWechatButton))CloseWechatPopover();
            }
        }
        if((msg==WM_SETTINGCHANGE||msg==WM_THEMECHANGED)&&font){palette=ui::Colors(context);ui::ThemeWindow(hwnd,context);StyleUpdateDialog();RenderPage();return 0;}
        if(msg==WM_MEASUREITEM){auto& item=*reinterpret_cast<MEASUREITEMSTRUCT*>(lp);if(ui::MeasureMenu(hwnd,item))return TRUE;if(item.CtlType==ODT_COMBOBOX){item.itemHeight=Scale(hwnd,28);return TRUE;}}
        if(msg==WM_DRAWITEM) {const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);if(ui::DrawMenu(hwnd,*reinterpret_cast<DRAWITEMSTRUCT*>(lp),context))return TRUE;if(item.CtlID==ReplyGroup&&item.CtlType==ODT_COMBOBOX){reply::DrawChoice(hwnd,item,palette);return TRUE;}DrawControl(item);return TRUE;}
        if(msg==WM_ERASEBKGND) return 1;
        if(msg==WM_CTLCOLOREDIT||msg==WM_CTLCOLORSTATIC||msg==WM_CTLCOLORLISTBOX) {auto dc=reinterpret_cast<HDC>(wp);auto id=GetDlgCtrlID(reinterpret_cast<HWND>(lp));const bool canvas=(msg==WM_CTLCOLOREDIT&&id>=24100&&id<=24105)||(page==Details&&IsDetailValue(id));auto background=canvas?palette.canvas:palette.surface;SetTextColor(dc,palette.ink);SetBkColor(dc,background);SetDCBrushColor(dc,background);return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));}
        if(msg==WM_ENTERSIZEMOVE)liveResize=true;
        if(msg==WM_EXITSIZEMOVE){liveResize=false;RelayoutIfResized();SaveHostWindow();}
        if(msg==WM_ENDSESSION&&wp)SaveHostWindow();
        if(msg==WM_SIZE&&font){
            if(wp!=SIZE_MINIMIZED&&(!liveResize||page==Home))RelayoutIfResized();
            UpdateHistoryTimer();return 0;
        }
        if((msg==WM_MOUSEWHEEL||msg==WM_VSCROLL)&&homeScrollBar&&IsWindowVisible(homeScrollBar)){
            if(msg==WM_MOUSEWHEEL){
                ScrollHome(firstHomeRow-MulDiv(GET_WHEEL_DELTA_WPARAM(wp),3,WHEEL_DELTA));
                return 0;
            }
            if(msg==WM_VSCROLL&&reinterpret_cast<HWND>(lp)==homeScrollBar){
                SCROLLINFO info{sizeof(info),SIF_ALL};
                GetScrollInfo(homeScrollBar,SB_CTL,&info);
                switch(LOWORD(wp)){
                case SB_TOP:ScrollHome(0);break;
                case SB_BOTTOM:ScrollHome(info.nMax);break;
                case SB_LINEUP:ScrollHome(firstHomeRow-1);break;
                case SB_LINEDOWN:ScrollHome(firstHomeRow+1);break;
                case SB_PAGEUP:ScrollHome(HomePageTarget(-1,info.nMax+1));break;
                case SB_PAGEDOWN:ScrollHome(HomePageTarget(1,info.nMax+1));break;
                case SB_THUMBTRACK:case SB_THUMBPOSITION:ScrollHome(info.nPos);break;
                }
                return 0;
            }
        }
        if(msg==WM_MOUSEWHEEL&&statisticsPane)return SendMessageW(statisticsPane,msg,wp,lp);
        if(msg==WM_MOUSEWHEEL&&settingsPane) return SendMessageW(settingsPane,msg,wp,lp);
        if(msg==WM_KEYDOWN&&IsMyScrollKey(wp))return SendMessageW(settingsPane,msg,wp,lp);
        if(msg==WM_GETMINMAXINFO){
            auto info=reinterpret_cast<MINMAXINFO*>(lp);
            RECT minimum{0,0,Scale(hwnd,890),Scale(hwnd,580)};
            AdjustWindowRectExForDpi(&minimum,static_cast<DWORD>(GetWindowLongPtrW(hwnd,GWL_STYLE)),FALSE,0,GetDpiForWindow(hwnd));
            info->ptMinTrackSize={minimum.right-minimum.left,minimum.bottom};
            MONITORINFO monitor{sizeof(monitor)};
            if(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor)){
                auto work=monitor.rcWork;
                info->ptMinTrackSize.x=std::min(info->ptMinTrackSize.x,work.right-work.left);
                info->ptMinTrackSize.y=std::min(info->ptMinTrackSize.y,work.bottom-work.top);
            }
            return 0;
        }
        if(msg==WM_DPICHANGED) {
            auto rect=reinterpret_cast<RECT*>(lp); SetWindowPos(hwnd,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER);
            DeleteObject(font); DeleteObject(searchFont);
            font=Font(type::body,GetDpiForWindow(hwnd)); searchFont=Font(type::subtitle,GetDpiForWindow(hwnd)); Relayout(); return 0;
        }
        if(msg==WorkDone) {
            std::unique_ptr<Result> result(reinterpret_cast<Result*>(lp)); if(worker.joinable()) worker.join(); busy=false;
#ifdef ZBOX_HOST_VALIDATION
            busyTrace.Record("work_done",busyOperation,0,false);
#endif
            const bool inputStatusChanged=result->app==inputsource::ID&&inputSourceError!=result->inputError;
            if(result->app==inputsource::ID)inputSourceError=result->inputError;
            if(result->quit&&updateRestartRequested&&!result->updateApplyAttempted){
                try{
                    for(const auto& id:installedIDs)FinishUsage(id);
                    DrainUsage();
                    if(!historyError.empty())throw std::runtime_error("update_state_flush_failed");
                    Begin([](Result& handoff){
                        handoff.updateApplyAttempted=true;
                        updateBackend::Apply(updateInstaller,*availableUpdate,dataRoot/L"update-error.txt",updateInBackground);
                        handoff.quit=true;
                    });
                    return 0;
                }catch(const std::exception& error){
                    result->quit=false;result->updateApplyAttempted=true;result->status=Wide(error.what());
                }
            }
            const bool stoppedUpdate=!result->quit&&updateRestartRequested;
            if(stoppedUpdate){updateRestartRequested=false;if(updateDialog)DestroyWindow(updateDialog);Relayout();}
            if(stoppedUpdate&&result->updateApplyAttempted){
                ShowUpdateNotice(L"升级已停止，下载包已保留。",L"Update stopped. The download was kept.",result->status);
                ResumeAfterFailedHostUpdate();return 0;
            }
            if(result->quit){for(const auto& id:installedIDs)FinishUsage(id);DrainUsage();DestroyWindow(hwnd);return 0;}
            if(result->installationChanged){RefreshInstalled(result->app);if(page==Details)LoadDetailManifest();}
            if(!result->notice.empty()){
                marketNotice=result->notice;
                pageRefreshPending=true;
            }
            if(result->marketCommit){
                CompleteTransfer(result->marketError,result->marketCancelled);
                pageRefreshPending=true;
            }
            for(const auto& id:installedIDs)CollectSession(id);
            const bool shortcutsReady=!result->installationChanged||RegisterShortcuts();
            { status=result->retryAfterExit?(context.english?L"The light app has exited. Please retry the action.":L"轻应用已退出，请重试刚才的操作。"):result->status; if(!shortcutsReady)status+=L" "+shortcutIssue;
                if(result->installationChanged||(inputStatusChanged&&page==ImportedSettings&&importedID==inputsource::ID))pageRefreshPending=true;
                if(pageRefreshPending&&IsWindowVisible(hwnd)&&!IsIconic(hwnd)&&!searchComposing){
                    if(search||result->marketCommit)Relayout();else RenderPage();
                }
                else{RefreshControlAvailability();InvalidateRect(hwnd,nullptr,FALSE);}
#ifdef ZBOX_HOST_VALIDATION
                TraceControls();
#endif
                if(!result->pickerError.empty()){
                    if(result->restorePickerHost)ShowWindow(hwnd,SW_SHOW);
                    auto message=result->pickerError;
                    ui::ConfirmReminder(result->restorePickerHost?hwnd:nullptr,
                        {{L"暂时无法开始取色",message,L"",L"",L"返回"},
                         {L"Unable to pick a color",message,L"",L"",L"Back"}},context);
                    DrainUsage();return 0;
                }
                if(result->retryAfterExit){Notice(status.c_str());if(stoppedUpdate)ResumeAfterFailedHostUpdate();return 0;}
                if(status.rfind(L"操作失败",0)==0){
#ifdef ZBOX_CHANNEL_VALIDATION
                DumpChannelTrace();
#endif
                if(!stoppedUpdate&&!result->app.empty()&&supervisor->Contains(result->app)){auto prompt=supervisor->PrepareRecovery(result->app);if(prompt&&ui::ConfirmRecovery(hwnd,Wide(result->app),context)){Begin([prompt=*prompt](Result& value){value.app=prompt.Id();value.installationChanged=true;supervisor->ConfirmEndAndDisable(prompt);FinishUsage(value.app);value.status=L"已结束并停用轻应用。";});return 0;}}
                Notice(status.c_str());} }
            if(result->completed)result->completed();
            // Preserve delivered images and action results before retryable statistics I/O.
            DrainUsage();
            if(stoppedUpdate){ShowUpdateNotice(L"升级已停止，下载包已保留。",L"Update stopped. The download was kept.");ResumeAfterFailedHostUpdate();}
            return 0;
        }
        if(msg==WakeMessage) { ShowWindow(hwnd,IsIconic(hwnd)?SW_RESTORE:SW_SHOW); SetForegroundWindow(hwnd); return 0; }
        if(msg==SettingsPatchRequested){std::unique_ptr<SettingsPatchRequest> request(reinterpret_cast<SettingsPatchRequest*>(lp));if(busy){if(pendingSettingsPatches.size()<16)pendingSettingsPatches.push_back(std::move(request));SetTimer(hwnd,78,100,nullptr);}else ReceiveSettingsPatch(std::move(request));return 0;}
        if(msg==WM_TIMER&&wp==78){if(!busy){KillTimer(hwnd,78);if(!pendingSettingsPatches.empty()){auto request=std::move(pendingSettingsPatches.front());pendingSettingsPatches.erase(pendingSettingsPatches.begin());ReceiveSettingsPatch(std::move(request));if(!pendingSettingsPatches.empty())SetTimer(hwnd,78,100,nullptr);}}return 0;}
        if(msg==AppSettingsRequested){
            std::unique_ptr<std::pair<std::string,uint64_t>> request(reinterpret_cast<std::pair<std::string,uint64_t>*>(lp));
            if(!busy&&usageSessions.contains(request->first)&&usageSessions.at(request->first)==request->second&&registeredApps.contains(request->first)){
                importedID=request->first;
                ShowWindow(hwnd,SW_RESTORE);SetForegroundWindow(hwnd);
                Navigate(importedID=="official.pin"?PinSettings:ImportedSettings);
                if(importedID==reply::ID&&sectionOffsets.size()>1)ScrollSettings(sectionOffsets[1],1);
            }
            return 0;
        }
        if(msg==PasteRequested){std::unique_ptr<std::pair<std::string,uint64_t>> request(reinterpret_cast<std::pair<std::string,uint64_t>*>(lp));if(busy){pendingClipboardPaste=*request;SetTimer(hwnd,77,80,nullptr);return 0;}if((request->first==clipboard::ID||request->first==reply::ID)&&usageSessions.contains(request->first)&&usageSessions.at(request->first)==request->second){auto target=std::exchange(request->first==reply::ID?replyTarget:clipboardTarget,{});Begin([target,id=request->first](Result& result){result.app=id;bool pasted=clipboard::PasteOnce(target);auto message=pasted?(context.english?L"Copied; paste requested once. Check the result and send manually.":L"内容已复制，已请求一次粘贴；请确认结果并手动发送。"):(context.english?L"No available paste target, or Windows restricted input. Content copied; paste manually.":L"没有可回填的原窗口，或系统限制了输入。内容已复制，请手动粘贴。");RequireResult(supervisor->Call(result.app,"paste.result",{{"failed",pasted?"false":"true"},{"message",Utf8(message)}},false,5000));result.status=L"";});}return 0;}
        if(msg==WM_TIMER&&wp==77){if(!busy){KillTimer(hwnd,77);if(pendingClipboardPaste){auto request=new std::pair<std::string,uint64_t>(*pendingClipboardPaste);pendingClipboardPaste.reset();PostMessageW(hwnd,PasteRequested,0,reinterpret_cast<LPARAM>(request));}}return 0;}
        if(msg==WM_TIMER&&wp==ReplyRefreshTimer){NotifyReplyPanel();return 0;}
        if(msg==UsageChanged){usageMessagePending=false;DrainUsage();RefreshStatistics();UpdateHistoryTimer();return 0;}
        if(msg==WM_APP+16){Begin(StartAfterHostLaunch);return 0;}
        if(msg==WM_TIMER&&wp==75){DrainHistory();RefreshStatistics();UpdateHistoryTimer();return 0;}
        if(msg==ChildExited){if(!busy){for(const auto& id:installedIDs)CollectSession(id);DrainUsage();}return 0;}
        if(msg==WM_HOTKEY) {
            auto action=shortcuts->Action(wp);
            if(recordingShortcut){
                if(!action.empty()){
                    const auto editor=recordingShortcut;
                    const auto binding=shortcutEditors.find(ShortcutSaveID(GetDlgCtrlID(editor)));
                    EndShortcutRecording(editor,true);
                    if(binding!=shortcutEditors.end()&&binding->second.second!=action)
                        Notice(context.english?L"This shortcut already belongs to another action. The previous setting was kept.":L"此组合键已用于其他动作，原快捷键已保留。");
                }
                return 0;
            }
            if(busy&&action!="host")return 0;
            if(action=="host")SendMessageW(hwnd,WakeMessage,0,0);else if(action==clipboard::ID)OpenClipboardPanel();else if(action==reply::ID)OpenReplyPanel();else if(action.starts_with("official.layout:")){for(size_t i=0;i<layout::Actions.size();++i)if(action==LayoutShortcutKey(i))RunLayout(layout::Actions[i].id);}else if(action.starts_with("official.recorder:"))RecorderShortcut(action);else if(action.starts_with("official.switch:"))ActivateSwitchTarget(action.substr(16));else if(action=="official.screenshot")Capture(CaptureMode::Region);else if(action=="official.capture-pin")Capture(CaptureMode::Region,"official.capture-pin");else if(action=="official.pin")PinSource(Op::Ready);else if(action=="official.pin:clipboard")PinSource(Op::Clipboard);else if(action=="official.pin:toggle"&&supervisor->Contains("official.pin"))PinSource(Op::Toggle);else if(!action.empty()&&std::any_of(importedApps.begin(),importedApps.end(),[&](const auto& app){return app.id==action;}))OpenImported(action);return 0;
        }
        if(msg==TrayMessage) {
            if(lp==WM_LBUTTONUP) SendMessageW(hwnd,WakeMessage,0,0);
            if(lp==WM_RBUTTONUP||lp==WM_CONTEXTMENU||lp==NIN_KEYSELECT) {
                std::vector<TrayApp> apps;std::vector<std::string> ids;
                for(const auto& id:AppOrder()){
                    auto state=registeredApps.find(id);
                    if(state==registeredApps.end())continue;
                    auto label=UsageName(id);
                    if(state->second.source==PackageSource::LocalImport){
                        if(label.size()>26){
                            label.resize(IS_HIGH_SURROGATE(label[24])?24:25);
                            label+=L"…";
                        }
                        label+=SettingsText(L" · 本地",L" · Local");
                    }
                    ids.push_back(id);
                    apps.push_back({static_cast<UINT>(9000+ids.size()-1),label,ShortcutTitle(id),state->second.enabled,id=="official.capture-pin"||id=="official.switch"||id=="official.layout"});
                }
                auto action=ui::PopupMenu(hwnd,HostTrayMenu(context.english,ShortcutTitle("host"),apps,busy),context);PostMessageW(hwnd,WM_NULL,0,0);
                if(action>=9000&&action-9000<ids.size()){const auto& id=ids[action-9000];if(id=="official.capture-pin"){SendMessageW(hwnd,WakeMessage,0,0);Navigate(CapturePinSettings);}else if(id=="official.screenshot")Capture(CaptureMode::Region);else if(id=="official.pin")PinSource(Op::Ready);else OpenImported(id);}
                else if(action)SendMessageW(hwnd,WM_COMMAND,action,0);
            } return 0;
        }
        if(msg==WM_TIMER&&wp==PreviewTimer){PollPreview();return 0;}
        if(msg==WM_TIMER&&wp==MarketTimer){PollMarket();return 0;}
        if(msg==WM_TIMER&&wp==74){if(searchComposing)return 0;KillTimer(hwnd,74);if(search){wchar_t value[128]{};GetWindowTextW(search,value,ARRAYSIZE(value));query=value;scrollY=0;if(page==Home)ApplyHomeQuery();else Relayout();}return 0;}
        if(msg==WM_HSCROLL){
            auto control=reinterpret_cast<HWND>(lp);
            const int id=GetDlgCtrlID(control);
            if(id<511||id>515||page!=CaptureSettings)return 0;
            const int value=static_cast<int>(SendMessageW(control,TBM_GETPOS,0,0));
            SetDlgItemTextW(settingsPane,id+100,(std::to_wstring(value)+L" px").c_str());
            UpdateCaptureSettingsPreview();
            if(LOWORD(wp)!=TB_THUMBTRACK){
                auto values=ReadLightAppSettings(dataRoot,"official.screenshot");
                const auto key=CaptureSettingKeys[id-511];
                const auto stored=std::to_string(value);
                if(values[key]!=stored||(id==511&&values.contains("radiusOverride"))){
                    values[key]=stored;
                    if(id==511)values.erase("radiusOverride");
                    SaveLightAppSettings(dataRoot,"official.screenshot",values);
                }
            }
            return 0;
        }
        if(msg==WM_COMMAND) {
            if(page==Home&&lp&&HIWORD(wp)==BN_CLICKED&&HomeTileAppID(LOWORD(wp))){
                auto tile=reinterpret_cast<HWND>(lp);
                if(hoveredControl==tile)SuppressHomeHover(tile);
                RedrawWindow(tile,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
            }
            if(LOWORD(wp)==404){InstallHostUpdate();return 0;}
            if(HIWORD(wp)==BN_CLICKED&&LOWORD(wp)==FollowWechatButton){ToggleWechatPopover();return 0;}
            if(HIWORD(wp)==BN_CLICKED&&(LOWORD(wp)==GiteeRepositoryButton||LOWORD(wp)==GitHubRepositoryButton)){
                const auto url=LOWORD(wp)==GiteeRepositoryButton?L"https://gitee.com/zhidapro/zbox-win":L"https://github.com/zhidapro/zbox-win";
                auto opened=ShellExecuteW(hwnd,L"open",url,nullptr,nullptr,SW_SHOWNORMAL);
                if(reinterpret_cast<INT_PTR>(opened)<=32)Notice(context.english?L"Could not open the source repository.":L"无法打开源码仓库。");
                return 0;
            }
            if(HIWORD(wp)==BN_CLICKED&&LOWORD(wp)==MinimizeWindowButton){SendMessageW(hwnd,WM_SYSCOMMAND,SC_MINIMIZE,0);return 0;}
            if(HIWORD(wp)==BN_CLICKED&&LOWORD(wp)==MaximizeWindowButton){SendMessageW(hwnd,WM_SYSCOMMAND,IsZoomed(hwnd)?SC_RESTORE:SC_MAXIMIZE,0);return 0;}
            if(HIWORD(wp)==BN_CLICKED&&LOWORD(wp)==CloseWindowButton){PostMessageW(hwnd,WM_CLOSE,0,0);return 0;}
            if(page==Statistics&&LOWORD(wp)>=800&&LOWORD(wp)<=805&&HIWORD(wp)==BN_CLICKED){usageRange=LOWORD(wp)-800;RenderPage();return 0;}
            if(page==Statistics&&LOWORD(wp)==806){
                if(HIWORD(wp)==CBN_SELCHANGE){auto index=SendMessageW(reinterpret_cast<HWND>(lp),CB_GETCURSEL,0,0);usageFilter=index>0&&index<=static_cast<LRESULT>(statisticsPickerIDs.size())?statisticsPickerIDs[index-1]:"";RefreshStatistics();}
                return 0;
            }
            if(reinterpret_cast<HWND>(lp)==search&&HIWORD(wp)==EN_CHANGE){if(!rendering&&!searchComposing)SetTimer(hwnd,74,180,nullptr);return 0;}
            int id=LOWORD(wp);
            if(LocalCommand(id,HIWORD(wp),reinterpret_cast<HWND>(lp)))return 0;
            if(HIWORD(wp)==BN_CLICKED&&MarketCommand(id,reinterpret_cast<HWND>(lp)))return 0;
            if(ReplySettingsCommand(id,HIWORD(wp)))return 0;if(TranslatorCommand(id,HIWORD(wp),reinterpret_cast<HWND>(lp)))return 0;
            if(WebToolSettingsCommand(id,HIWORD(wp),reinterpret_cast<HWND>(lp)))return 0;
            #include "host_recording_commands.inc"
            #include "host_recorder_commands.inc"
            if(page==ImportedSettings&&importedID==colorpicker::ID){
                if(id==ColorPickerStart){OpenColorPicker();return 0;}
                if((id==ColorPickerFormat&&HIWORD(wp)==CBN_SELCHANGE)||id==ColorPickerUppercase||id==ColorPickerPrefix){
                    auto values=ReadLightAppSettings(dataRoot,colorpicker::ID);
                    if(id==ColorPickerFormat){
                        auto index=SendMessageW(reinterpret_cast<HWND>(lp),CB_GETCURSEL,0,0);
                        const char* formats[]={"hex","rgb","hsl"};
                        if(index<0||index>=3)return 0;
                        values["format"]=formats[index];
                    }else{
                        auto& value=values[id==ColorPickerUppercase?"uppercase":"prefix"];
                        value=value=="false"?"true":"false";
                    }
                    SaveLightAppSettings(dataRoot,colorpicker::ID,values);
                    if(id!=ColorPickerFormat){
                        toggleValues[id]=values.at(id==ColorPickerUppercase?"uppercase":"prefix")!="false";
                        InvalidateRect(reinterpret_cast<HWND>(lp),nullptr,FALSE);
                    }
                    if(supervisor->Contains(colorpicker::ID))Begin([](Result& result){
                        result.app=colorpicker::ID;
                        if(!CollectSession(result.app))supervisor->UpdateContext(result.app,RuntimeContext(result.app));
                    });
                    return 0;
                }
            }
            if(page==ImportedSettings&&importedID==inputsource::ID){
                if(((id==590||id==592)||(id>=12000&&id<13256))&&HIWORD(wp)!=BN_CLICKED)return 0;
                if(busy&&id!=593)return 0;
                if(id==593&&HIWORD(wp)==EN_CHANGE){if(!rendering){inputRuleQuery=ControlText(reinterpret_cast<HWND>(lp));Relayout();}return 0;}
                if(id==590){SetInputSourceSetting("automaticSwitching",inputsource::Automatic(ReadLightAppSettings(dataRoot,inputsource::ID))?"false":"true");return 0;}
                if(id==591&&HIWORD(wp)==CBN_SELCHANGE){auto sourceIndex=SendMessageW(reinterpret_cast<HWND>(lp),CB_GETCURSEL,0,0);if(sourceIndex>=0&&sourceIndex<=static_cast<LRESULT>(inputSources.size()+1)){auto old=ReadLightAppSettings(dataRoot,inputsource::ID);if(sourceIndex<=static_cast<LRESULT>(inputSources.size()))SetInputSourceSetting("defaultInputSourceID",sourceIndex?inputSources[sourceIndex-1].id:"");}return 0;}
                if(id==592){AddInputSourceRule();return 0;}
                if(id>=12000&&id<12256){auto index=size_t(id-12000);if(index<inputRules.size())EditInputSourceRule(inputRules[index],false);return 0;}
                if(id>=13000&&id<13256){DeleteInputSourceRule(size_t(id-13000));return 0;}
            }
            if(id==401){ShellExecuteW(hwnd,L"open",L"https://zbox.zhida.pro",nullptr,nullptr,SW_SHOWNORMAL);return 0;}
            if(id==402||id==403){SendMessageW(hwnd,WakeMessage,0,0);Navigate(id==402?General:About);if(id==403)CheckHostUpdate(true);return 0;}
#ifdef ZBOX_HOST_VALIDATION
            busyTrace.Record("command",busyOperation,static_cast<unsigned>(id),busy,lp?IsWindowEnabled(reinterpret_cast<HWND>(lp)):-1,HIWORD(wp),lp?1:0);
#endif
            wchar_t commandClass[32]{};
            if(lp&&HIWORD(wp)!=BN_CLICKED&&GetClassNameW(reinterpret_cast<HWND>(lp),commandClass,32)&&_wcsicmp(commandClass,L"Button")==0) {
#ifdef ZBOX_HOST_VALIDATION
                busyTrace.Record("ignored",busyOperation,static_cast<unsigned>(id),busy,-1,HIWORD(wp),1);
#endif
                return 0;
            }
            if(id>=560&&id<=564&&HIWORD(wp)!=CBN_SELCHANGE)return 0;
            if(host_hotkey_preferences::BlockPreferenceCommand(shortcutBefore.has_value(),id,shortcutEditors.contains(id)||IsShortcutClear(id))){if(id>=500&&id<=502)RenderPage();Notice(context.english?L"Reload settings before changing preferences.":L"请先重新加载设置，再更改偏好设置。");return 0;}
            if(id>=560&&id<=564&&HIWORD(wp)==CBN_SELCHANGE){const char* keys[]={"panelWidth","panelHeight","days","count","imageMB"};const std::vector<std::vector<int>> options={{60,75,90,100},{300,356,440,520},{1,7,30,90,365},{100,500,1000,5000},{64,128,512,1024}};auto selection=SendMessageW(reinterpret_cast<HWND>(lp),CB_GETCURSEL,0,0);if(selection>=0&&selection<static_cast<LRESULT>(options[id-560].size())){auto values=ReadLightAppSettings(dataRoot,clipboard::ID);values[keys[id-560]]=std::to_string(options[id-560][selection]);SaveLightAppSettings(dataRoot,clipboard::ID,values);ClipboardSettingsChanged();}return 0;}
            if(id==565){AddClipboardExcluded();return 0;}
            if(id>=10000&&id<11000&&page==ImportedSettings&&importedID==clipboard::ID){auto values=ReadLightAppSettings(dataRoot,clipboard::ID);auto excluded=clipboard::Excluded(values);if(size_t(id-10000)<excluded.size()){excluded.erase(excluded.begin()+id-10000);std::string joined;for(auto& value:excluded){if(!joined.empty())joined+=char(10);joined+=value;}values["excluded"]=joined;SaveLightAppSettings(dataRoot,clipboard::ID,values);RenderPage();ClipboardSettingsChanged();}return 0;}
            if(id==517&&HIWORD(wp)==CBN_SELCHANGE){auto choice=SendMessageW(reinterpret_cast<HWND>(lp),CB_GETCURSEL,0,0);if(choice<0||choice>2)return 0;auto settings=ReadLightAppSettings(dataRoot,"official.json");settings["indent"]=choice==0?"2":choice==1?"4":"tab";SaveLightAppSettings(dataRoot,"official.json",settings);Begin([](Result& result){if(supervisor->Contains("official.json")&&!CollectSession("official.json"))supervisor->UpdateContext("official.json",RuntimeContext("official.json"));result.status=L"默认缩进已保存";});return 0;}
            if(id==343){auto next=preferences;next.showHomeShortcuts=!next.showHomeShortcuts;SaveHostPreferences(dataRoot,next);preferences=std::move(next);RenderPage();return 0;}
            if(busy&&(id==10||id==11||(id>=300&&id<=699)||IsShortcutClear(id)||shortcutEditors.contains(id))) {
                // Disabling controls can send focus and dropdown notifications during an operation.
                if(lp&&HIWORD(wp)!=BN_CLICKED&&HIWORD(wp)!=CBN_SELCHANGE)return 0;
#ifdef ZBOX_HOST_VALIDATION
                busyTrace.Record("rejected",busyOperation,static_cast<unsigned>(id),true,-1,HIWORD(wp),lp?1:0);
#endif
                Notice(L"请先完成或取消当前操作，再调整轻应用或执行其他动作。 "); RenderPage(); return 0;
            }
            if(id==17){OpenImported(clipboard::ID);return 0;}
            if(id==18){OpenImported(habit::ID);return 0;}
            if(id==19){OpenImported(inputsource::ID);return 0;}
            if(id==16){OpenImported("official.layout");return 0;}
            if(id==357){ToggleLayoutHover();return 0;}
            if(id>=580&&id<=587&&page==ImportedSettings&&importedID==habit::ID){auto values=ReadLightAppSettings(dataRoot,habit::ID);habit::Preferences p(values);std::map<std::string,std::string> patch;if(id<=583){const char* keys[]={"backgroundReminders","quietEnabled","sound","closeReminder"};bool flags[]={p.background,p.quiet,p.sound,p.closeReminder};patch[keys[id-580]]=flags[id-580]?"false":"true";}else if(id<=586&&HIWORD(wp)==CBN_SELCHANGE){wchar_t value[64]{};GetWindowTextW(reinterpret_cast<HWND>(lp),value,64);patch[id==584?"quietStart":id==585?"quietEnd":"soundName"]=Utf8(value);}else if(id==587){habit::PlayReminderSound(p.soundName);return 0;}if(!patch.empty()){SaveHabitSettings(patch);RenderPage();HabitSettingsChanged();}return 0;}
            if(IsShortcutClear(id)){
                auto editor=GetDlgItem(settingsPane,ShortcutEditorForClear(id));
                if(editor){if(recordingShortcut==editor)EndShortcutRecording(editor,true);else{
                    SendMessageW(editor,HKM_SETHOTKEY,0,0);
                    SendMessageW(hwnd,WM_COMMAND,ShortcutSaveID(GetDlgCtrlID(editor)),0);
                    if(IsWindow(editor))RefreshShortcutClear(editor);
                }}
                return 0;
            }
            if(id==15){OpenImported("official.switch");return 0;}
            if(id==360){PickSwitchApps();return 0;}
            if(id>=4000&&id<4256){auto index=static_cast<size_t>(id-4000);auto editor=GetDlgItem(settingsPane,id-2000);if(index<switchTargets.size()&&editor){auto next=switchTargets;next[index].shortcut=static_cast<WORD>(SendMessageW(editor,HKM_GETHOTKEY,0,0));SaveSwitchTargets(next);EndShortcutRecording(editor,false);SendMessageW(editor,HKM_SETHOTKEY,switchTargets[index].shortcut,0);RefreshShortcutClear(editor);InvalidateRect(editor,nullptr,FALSE);}return 0;}
            if(id>=5000&&id<5256){auto index=static_cast<size_t>(id-5000);if(index<switchTargets.size()){auto next=switchTargets;next.erase(next.begin()+index);if(SaveSwitchTargets(next))RenderPage();}return 0;}
            if(id==25){OpenImported("official.translator");return 0;}if(id==24){if(!busy)OpenImported("official.image-workbench");return 0;}
            if(id==ColorPickerTile){OpenColorPicker();return 0;}
            if(id==21&&HIWORD(wp)==BN_CLICKED){OpenImported(reply::ID);return 0;}
            if(id==26){if(!busy)OpenImported(recording::ID);return 0;}
            if(id==23){if(!busy)OpenImported("official.calendar");return 0;}
            if(id==22){if(!busy)OpenImported("official.wechat-editor");return 0;}
            if(id==13||id==14){if(!busy)OpenImported(id==13?"official.json":"official.diff");return 0;}
            if(id==10||id==11) {
                selected=id; InvalidateRect(hwnd,nullptr,FALSE);
                if(HIWORD(wp)==BN_CLICKED){if(id==10)Capture(CaptureMode::Region);else PinSource(Op::Ready);}return 0;
            }
            if(id>=1000&&id<1000+static_cast<int>(Catalog.size())){detailIndex=static_cast<size_t>(id-1000);Navigate(Details);return 0;}
            if((id==292||id==293)&&page==Details){
                if(HIWORD(wp)!=BN_CLICKED||busy||!GetDlgItem(settingsPane,id))return 0;
                const auto& app=Catalog[detailIndex];
                if(id==292)ToggleLightApp(app.id);
                else if(std::string_view(app.id)=="official.capture-pin")Navigate(CapturePinSettings);
                else{importedID=app.id;Navigate(ImportedSettings);}
                return 0;
            }
            if(id>=700&&id<800){auto index=static_cast<size_t>(id-700);if(!busy&&index<importedApps.size())OpenImported(importedApps[index].id);return 0;}
            if(id>=800&&id<900){auto index=static_cast<size_t>(id-800);if(index<importedApps.size()){auto& app=importedApps[index];if(page==Discover&&localApp::Offline(app))ShowLocalDetails(app.id);else OpenAppSettings(app.id);}return 0;}
            if(id==341){RefreshMarket(true);RefreshMarketView();return 0;}
            if(id==350){ToggleLightApp(importedID);return 0;}
            if(id==351){if(importedID=="official.layout")RunLayout("open");else if(importedID==clipboard::ID)OpenClipboardPanel();else OpenImported(importedID);return 0;}
            if(id>=501&&id<=502&&HIWORD(wp)==CBN_SELCHANGE){auto index=SendMessageW(reinterpret_cast<HWND>(lp),CB_GETCURSEL,0,0);auto next=preferences;const char* themes[]={"system","light","dark"};const char* languages[]={"auto","zh-CN","en"};if(index<0||index>=3)return 0;if(id==501)next.theme=themes[index];else next.language=languages[index];SaveHostPreferences(dataRoot,next);preferences=std::move(next);context=ui::ContextFromValues(RuntimeContext());palette=ui::Colors(context);SetWindowTextW(hwnd,L"ZBox");ui::ThemeWindow(hwnd,context);StyleUpdateDialog();RenderPage();Begin([](Result& result){for(const auto& id:installedIDs)if(supervisor->Contains(id)&&!CollectSession(id))supervisor->UpdateContext(id,RuntimeContext(id));result.status=L"外观与语言已保存";});return 0;}
            if((id>=510&&id<=516&&HIWORD(wp)==CBN_SELCHANGE)||id==344||id==345||id==346||id==349){auto values=ReadLightAppSettings(dataRoot,"official.screenshot");
                if(id>=510&&id<=515){int index=static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lp),CB_GETCURSEL,0,0));if(index<0)return 0;if(id==510)values["showToolbarHint"]=index==0?"true":"false";if(id==511){const char* options[]={"0","8","16","24","32","48","64","100","200"};if(index>=9)return 0;values["cornerRadius"]=options[index];values.erase("radiusOverride");}if(id>=512&&id<=515){const char* keys[]={"paddingTop","paddingRight","paddingBottom","paddingLeft"};const char* options[]={"0","16","32","64","96","128","200","500"};if(index>=8)return 0;values[keys[id-512]]=options[index];}}
                if(id==516){
                    const auto index=SendMessageW(reinterpret_cast<HWND>(lp),CB_GETCURSEL,0,0);
                    if(index!=0&&index!=1)return 0;
                    values["backgroundMode"]=index==1?"color":"image";
                    values["composeBackground"]="false";
                }
                if(id==349){
                    static COLORREF custom[16]{};
                    CHOOSECOLORW picker{sizeof(picker)};
                    picker.hwndOwner=hwnd;picker.lpCustColors=custom;picker.Flags=CC_FULLOPEN|CC_RGBINIT;
                    picker.rgbResult=shot::BackgroundColor(values["backgroundColor"]);
                    if(!ChooseColorW(&picker)||picker.rgbResult==shot::BackgroundColor(values["backgroundColor"]))return 0;
                    const auto rgb=picker.rgbResult;
                    values["backgroundColor"]=colorpicker::Hex({GetRValue(rgb),GetGValue(rgb),GetBValue(rgb)}).substr(1);
                    values["composeBackground"]="false";
                }
                if(id==344){auto path=PickImage(hwnd);if(path.empty())return 0;auto image=LoadImageFile(path);if(image.width<1920||image.height<1080){
                    ui::ConfirmReminder(hwnd,
                        {{L"无法设置背景图片",L"背景图片的宽度至少为 1920 像素，高度至少为 1080 像素。",L"",L"",L"返回设置"},
                         {L"Unable to set background",L"The background image must be at least 1920 pixels wide and 1080 pixels high.",L"",L"",L"Back to settings"}},context);
                    return 0;
                }SaveLightAppSettings(dataRoot,"official.screenshot",values);auto folder=dataRoot/L"business"/L"official.screenshot";GUID guid{};Check(SUCCEEDED(CoCreateGuid(&guid)),"Background name");wchar_t unique[40]{};StringFromGUID2(guid,unique,40);auto name=L"background-"+std::wstring(unique)+L".png";SavePng(image,folder/name);values["backgroundFile"]=Utf8(name);values["backgroundName"]=Utf8(path.filename().wstring());values["composeBackground"]="false";}
                if(id==345){values.erase("backgroundFile");values["composeBackground"]="false";}
                if(id==346){IFileDialog* dialog{};if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))throw std::runtime_error("Folder picker unavailable");struct Close{IFileDialog* d;~Close(){d->Release();}}close{dialog};DWORD options{};dialog->GetOptions(&options);dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);if(dialog->Show(hwnd)!=S_OK)return 0;IShellItem* item{};if(SUCCEEDED(dialog->GetResult(&item))){PWSTR path{};if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){values["saveDirectory"]=Utf8(path);values.erase("lastSaveDirectory");CoTaskMemFree(path);}item->Release();}}
                SaveLightAppSettings(dataRoot,"official.screenshot",values);RenderPage();Begin([](Result& result){result.app="official.screenshot";if(supervisor->Contains(result.app)&&!CollectSession(result.app))supervisor->UpdateContext(result.app,RuntimeContext(result.app));result.status=L"截图设置已保存";});return 0;
            }
            if(id==356){auto app=importedID;auto next=appData.at(app);next.closeReminder=!next.closeReminder;SaveLightAppData(dataRoot,app,next);appData[app]=next;closeReminders[app]=next.closeReminder;RenderPage();Begin([app](Result& result){result.app=app;if(supervisor->Contains(app)&&!CollectSession(app))supervisor->UpdateContext(app,RuntimeContext(app));result.status=L"关闭提醒设置已保存";});return 0;}
            if(id==342){auto next=appData.at("official.pin");next.closeReminder=!next.closeReminder;SaveLightAppData(dataRoot,"official.pin",next);appData["official.pin"]=next;closeReminders["official.pin"]=next.closeReminder;RenderPage();Begin([](Result& result){result.app="official.pin";if(supervisor->Contains(result.app)&&!CollectSession(result.app))supervisor->UpdateContext(result.app,RuntimeContext(result.app));result.status=L"关闭提醒设置已保存";});return 0;}
            if(id>=660&&id<=665){if(shortcutEditors.contains(id-10)){auto [editor,binding]=shortcutEditors.at(id-10);if(recordingShortcut==editor){EndShortcutRecording(editor,true);return 0;}auto saved=preferences.windowsShortcuts.find(binding);SendMessageW(editor,HKM_SETHOTKEY,saved==preferences.windowsShortcuts.end()?0:saved->second,0);RefreshShortcutClear(editor);}return 0;}
            if(id==690&&shortcutBefore){
                try{auto snapshot=host_hotkey_preferences::Snapshot::AcquireForReload(dataRoot);auto actual=snapshot->Preferences();
                    if(!previewMode){auto recovered=shortcuts->RecoverFrom([&]()->std::optional<std::map<std::string,WORD>>{return ShortcutKeys(actual);});if(recovered.commit!=HostHotkeyCommit::RuntimeOnly||recovered.registrationFailed||recovered.pendingCount)throw std::runtime_error("shortcut_recovery_incomplete");}
                    preferences=actual;context=ui::ContextFromValues(RuntimeContext());palette=ui::Colors(context);ui::ThemeWindow(hwnd,context);Tray(preferences.menuBar||hiddenToTray);
                    for(const auto& [saveID,item]:shortcutEditors){(void)saveID;auto saved=preferences.windowsShortcuts.find(item.second);SendMessageW(item.first,HKM_SETHOTKEY,saved==preferences.windowsShortcuts.end()?0:saved->second,0);}
                    shortcutBefore.reset();RenderPage();snapshot.reset();
                    Begin([](Result& result){for(const auto& app:installedIDs)if(supervisor->Contains(app)&&!CollectSession(app))supervisor->UpdateContext(app,RuntimeContext(app));result.status=L"设置已重新加载";});
                }catch(...){Notice(context.english?L"Could not reload settings; affected shortcuts remain inactive.":L"无法重新加载设置；受影响快捷键仍不可用。");}return 0;
            }
            if(shortcutEditors.contains(id)){
                auto [editor,binding]=shortcutEditors.at(id);auto key=static_cast<WORD>(SendMessageW(editor,HKM_GETHOTKEY,0,0));auto before=preferences;auto next=before;next.windowsShortcuts[binding]=key;
                auto save=[&]{auto saved=host_hotkey_preferences::Save(dataRoot,before,next);if(saved.error)std::rethrow_exception(saved.error);return saved.state==host_hotkey_preferences::SaveState::Committed?HostHotkeyCommit::Committed:HostHotkeyCommit::Unknown;};
                const auto previousKeys=ShortcutKeys(before),desiredKeys=ShortcutKeys(next);
                HostHotkeyResult result;if(previewMode){if(!HostHotkeys::ValidChanges(previousKeys,desiredKeys))result.registrationFailed=true;else try{result.commit=save();}catch(...){result.commit=HostHotkeyCommit::Unknown;result.commitError=std::current_exception();}}else result=shortcuts->ApplyChanges(previousKeys,desiredKeys,save);
                if(result.commit==HostHotkeyCommit::NotCommitted){auto old=before.windowsShortcuts.find(binding);SendMessageW(editor,HKM_SETHOTKEY,old==before.windowsShortcuts.end()?0:old->second,0);Notice(result.pendingCount?(context.english?L"Shortcut was not saved; temporary shortcut release could not be confirmed.":L"快捷键未保存，临时快捷键释放状态未确认。"):(context.english?L"Shortcut is unavailable or conflicts. The previous setting was kept.":L"快捷键不可用或冲突，原设置仍在。"));return 0;}
                if(result.commit==HostHotkeyCommit::Unknown){shortcutBefore=before;
                    try{auto snapshot=host_hotkey_preferences::Snapshot::Acquire(dataRoot,before,next);auto actual=snapshot->Preferences();
                        if(!previewMode){auto recovered=shortcuts->RecoverFrom([&]()->std::optional<std::map<std::string,WORD>>{return ShortcutKeys(actual);});if(recovered.commit!=HostHotkeyCommit::RuntimeOnly||recovered.registrationFailed||recovered.pendingCount)throw std::runtime_error("shortcut_recovery_incomplete");}
                        bool applied=actual.windowsShortcuts[binding]==key;preferences=actual;shortcutBefore.reset();SendMessageW(editor,HKM_SETHOTKEY,preferences.windowsShortcuts[binding],0);
                        Notice(applied?(context.english?L"The shortcut was confirmed saved.":L"已核实快捷键已保存。"):(context.english?L"The shortcut was confirmed not saved; the previous setting was kept.":L"已核实快捷键未保存，原设置仍在。"));
                    }catch(...){RenderPage();Notice(context.english?L"Could not confirm whether the shortcut was saved. Reload settings before changing preferences.":L"无法确认快捷键是否保存，请先重新加载设置再更改偏好设置。");}return 0;
                }
                preferences=std::move(next);RefreshShortcutClear(editor);InvalidateRect(editor,nullptr,FALSE);
                if(previewMode)status=context.english?L"Saved. Global shortcuts are inactive in preview mode.":L"已保存。预览模式未启用全局快捷键。";
                else if(!RegisterShortcuts())status=shortcutIssue;
                else if(key&&!desiredKeys.contains(binding))status=context.english?L"Saved. Enable the light app to use the shortcut.":L"已保存，启用轻应用后生效。";
                else status=context.english?L"Shortcut saved":L"快捷键已保存";
                InvalidateRect(hwnd,nullptr,FALSE);return 0;
            }
            if(id==12||id==214){Navigate(CapturePinSettings);return 0;}
            if(id==330){ToggleLightApp("official.capture-pin");return 0;}
            if(id==331){Capture(CaptureMode::Region,"official.capture-pin");return 0;}
            if(id==206){Navigate(Statistics);return 0;}
            if(id==207){Navigate(About);return 0;}
            if(id==208){Navigate(General);return 0;}
            if(id==204){Navigate(page==Details?detailOrigin:(page==CaptureSettings||page==PinSettings||page==CapturePinSettings||page==ImportedSettings)?settingsReturnPage:My);return 0;}
            if(id>=200&&id<=205){Navigate(id<=203?id-200:Discover);return 0;}
            if(id==210||id==211){Navigate(id==210?CaptureSettings:PinSettings);return 0;}
            if(id==212||id==213){Navigate(id==212?About:Feedback);return 0;}
            if(id==281){PromptFeedbackDraft();return 0;}
            if(id==290){auto result=ShellExecuteW(hwnd,L"open",L"https://zbox.zhida.pro",nullptr,nullptr,SW_SHOWNORMAL);if(reinterpret_cast<INT_PTR>(result)<=32)throw std::runtime_error("website_open_failed");return 0;}
            if(id==240) { query.clear();if(page==Home&&search){SetWindowTextW(search,L"");KillTimer(hwnd,74);ApplyHomeQuery();SetFocus(search);}else RenderPage();return 0; }
            if(id>=250&&id<=255) { int index=id-250; if(index<static_cast<int>(sectionOffsets.size())) ScrollSettings(sectionOffsets[index],index); return 0; }
            if(id>=260&&id<=264) { marketFilter=id-260;scrollY=0; RenderPage(); return 0; }
            if(id>=230&&id<=235) { Notice(L"该轻应用尚未实现，当前版本仅提供截图与贴图。 "); return 0; }
            if(id==299) { Quit(); return 0; }
            if(id==301) {
                auto next=preferences;next.menuBar=!next.menuBar;
                SaveHostPreferences(dataRoot,next);preferences=std::move(next);
                toggleValues[id]=preferences.menuBar;Tray(preferences.menuBar||hiddenToTray);InvalidateRect(reinterpret_cast<HWND>(lp),nullptr,FALSE);return 0;
            }
            if(id==302) {if(PortableHost)return 0;try{if(!loginStartupAvailable) throw std::runtime_error("autostart_unavailable");SetAutostart(HKEY_CURRENT_USER,StartupRegistryPath,StartupCommand(),!loginStartup,StartupCommand(true));loginStartup=ReadLoginStartup();toggleValues[id]=loginStartup;SetWindowTextW(reinterpret_cast<HWND>(lp),AutostartLabel(context.english,true,loginStartup));InvalidateRect(reinterpret_cast<HWND>(lp),nullptr,FALSE);}catch(const std::exception&){try{loginStartup=ReadLoginStartup();loginStartupAvailable=true;}catch(const std::exception&){loginStartupAvailable=false;}toggleValues[id]=loginStartup;SetWindowTextW(reinterpret_cast<HWND>(lp),AutostartLabel(context.english,loginStartupAvailable,loginStartup));InvalidateRect(reinterpret_cast<HWND>(lp),nullptr,FALSE);Notice(context.english?L"Could not change startup. Check permissions and any existing ZBox startup entry.":L"无法更改登录启动，请检查权限或已有的 ZBox 启动项。");}return 0;}
            if(id==310) {ToggleLightApp("official.screenshot");return 0;}
            if(id>=311&&id<=313) { Capture(id==311?CaptureMode::Region:id==312?CaptureMode::Window:CaptureMode::Monitor); return 0; }
            if(id==320) {ToggleLightApp("official.pin");return 0;}
            if(id==321||id==322) { PinSource(id==321?Op::Clipboard:Op::File); return 0; }
            if(id==323||id==324) { if(supervisor->Contains("official.pin")) PinSource(id==323?Op::Toggle:Op::CloseAll); return 0; }
            if(id==400) { SendMessageW(hwnd,WakeMessage,0,0); return 0; }
        }
        if(msg==WM_TIMER&&wp==81){CheckHostUpdate(false);return 0;}
        if(msg==WM_TIMER&&wp==80){
            if(updateApplyPending){
                if(!busy&&IsWindowEnabled(hwnd)){
                    KillTimer(hwnd,80);
                    updateApplyPending=false;
                    try{ApplyScheduledHostUpdate();}
                    catch(const std::exception& error){
                        updateRestartRequested=false;
                        if(updateDialog)DestroyWindow(updateDialog);
                        Relayout();ShowUpdateNotice(L"升级已停止，下载包已保留。",L"Update stopped. The download was kept.",Wide(error.what()));
                    }
                }
                return 0;
            }
            if(updateDownloading)RefreshUpdateDialog();
            if(updateJob.valid()&&updateJob.wait_for(std::chrono::seconds(0))==std::future_status::ready){
                KillTimer(hwnd,80);
                auto result=updateJob.get();
                const bool downloading=std::exchange(updateDownloading,false);
                const bool manual=std::exchange(updateCheckRequested,false);
                if(downloading){
                    if(!cancelUpdate&&result.error.empty()){
                        updateInstaller=std::move(result.installer);
                        ScheduleHostUpdate();
                        return 0;
                    }
                    Relayout();
                    if(updateDialog)DestroyWindow(updateDialog);
                    if(cancelUpdate||result.error==L"update_cancelled")ShowUpdateNotice(L"已取消更新。",L"Update cancelled.");
                    else ShowUpdateNotice(L"暂时无法下载更新，请重试。",L"Could not download the update. Please try again.",result.error);
                    return 0;
                }
                if(!result.error.empty()){
                    if(manual){
                        RefreshUpdateCheckLabel();
                        ShowUpdateNotice(L"暂时无法检查更新，请重试。",L"Could not check for updates. Please try again.",result.error);
                    }
                    return 0;
                }
                const bool newVersion=result.release&&(!availableUpdate||availableUpdate->version!=result.release->version);
                availableUpdate=std::move(result.release);
                Relayout();
                if(availableUpdate){
                    if(manual||(newVersion&&!busy&&IsWindowVisible(hwnd)&&!IsIconic(hwnd)&&IsWindowEnabled(hwnd)))OfferHostUpdate();
                }else if(manual)ShowUpdateNotice(L"当前已是最新版本。",L"ZBox is up to date.");
            }return 0;
        }
        if(msg==RecordingSettingsRefresh){if(page==ImportedSettings&&importedID==recording::ID)RenderPage();return 0;}
        if(msg==WM_TIMER&&wp==79){TranslatorPoll();return 0;}
        if(msg==WM_CLOSE) {
#ifdef ZBOX_HOST_VALIDATION
            // A developer preview has no tray icon. Exit through normal close
            // preparation so unsaved work can veto closing and the CLI can wait.
            if(!sdkPreviewFile.empty()){Quit();return 0;}
#endif
            SaveHostWindow();
            hiddenToTray=true;
            Tray(true);
            ShowWindow(hwnd,SW_HIDE);
            return 0;
        }
        if(msg==WM_DESTROY) {localReview.reset();ShutdownMarket();cancelUpdate=true;if(updateJob.valid())updateJob.wait();if(worker.joinable())worker.join();supervisor.reset();
#ifdef ZBOX_CHANNEL_VALIDATION
            DumpChannelTrace();
#endif
            MSG queued{};while(PeekMessageW(&queued,hwnd,UsageChanged,UsageChanged,PM_REMOVE)){}while(PeekMessageW(&queued,hwnd,AppSettingsRequested,AppSettingsRequested,PM_REMOVE))delete reinterpret_cast<std::pair<std::string,uint64_t>*>(queued.lParam);while(PeekMessageW(&queued,hwnd,PasteRequested,PasteRequested,PM_REMOVE))delete reinterpret_cast<std::pair<std::string,uint64_t>*>(queued.lParam);pendingClipboardPaste.reset();while(PeekMessageW(&queued,hwnd,SettingsPatchRequested,SettingsPatchRequested,PM_REMOVE))delete reinterpret_cast<SettingsPatchRequest*>(queued.lParam);pendingSettingsPatches.clear();shortcuts.reset();Tray(false);PostQuitMessage(0);return 0;}
    } catch(const std::exception& error) {Notice(Wide(error.what()).c_str());}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    try {
        if(!updates::WindowsMeetsMinimum(ZBOX_MINIMUM_WINDOWS_VERSION)){
            ui::ConfirmReminder(nullptr,{{L"系统版本过低",L"ZBox 需要 Windows 10 22H2（内部版本 19045）或更高版本。",L"",L"",L"退出"},
                {L"Unsupported Windows version",L"ZBox requires Windows 10 22H2 (build 19045) or later.",L"",L"",L"Exit"}},{});
            return 1;
        }
        if(!PortableHost)vupdates::Startup();
        ComApartment com;
        previewMode=Argument(L"--preview")==L"1";
#ifdef ZBOX_HOST_VALIDATION
        if(previewMode)sdkPreviewFile=Argument(L"--validation-web-package");
#endif
        const wchar_t* className=PortableHost?L"ZhidaHostCommunityPortable":
            (previewMode?L"ZboxHostPreview":L"ZhidaHost");
#ifdef ZBOX_VALIDATION_WINDOW_CLASS
        className=ZBOX_VALIDATION_WINDOW_CLASS;
#endif
        std::optional<HostInstanceGuard> guard;
        try{guard.emplace(PortableHost?L"Local\\zbox-community-portable":nullptr);}catch(const HostAlreadyRunning&){
#ifdef ZBOX_HOST_VALIDATION
            // A different validation host cannot consume this SDK session's
            // temporary archive. Never signal successful preview in that case.
            if(!sdkPreviewFile.empty())return ERROR_ALREADY_EXISTS;
#endif
            auto existing=FindWindowW(className,nullptr);
#ifndef ZBOX_HOST_VALIDATION
            if(!existing&&!PortableHost)existing=FindWindowW(previewMode?L"ZhidaHost":L"ZboxHostPreview",nullptr);
#endif
            if(existing){
                DWORD pid{};
                GetWindowThreadProcessId(existing,&pid);
                if(pid)AllowSetForegroundWindow(pid);
                PostMessageW(existing,WakeMessage,0,0);
            }
            return 0;
        }
#ifdef ZBOX_HOST_VALIDATION
        auto isolated=Argument(L"--validation-local");if(isolated.empty())throw std::runtime_error("validation_root_required");
        auto local=std::filesystem::absolute(isolated);
        validationUsageFixture=Argument(L"--validation-usage-fixture")==L"1";
        if(Argument(L"--validation-busy-trace")==L"1")busyTrace.Open(local);
#ifdef ZBOX_CHANNEL_VALIDATION
        if(Argument(L"--validation-channel-trace")==L"1")channelTraceRoot=local;
#endif
#else
        if(!PortableHost){
            updateInApp=vupdates::Installed();
            vupdates::RepairOwnedShortcuts();
        }
        auto local=PortableHost?PreparePortableLocalDirectory(ExeDirectory()):LocalAppDataDirectory();
#endif
        staging=local.parent_path()/L"zBox-Staging";std::filesystem::create_directory(IoPath(staging));
        auto initialized=BootstrapHost(*guard,local,staging);if(!initialized)return 0;dataRoot=initialized->root;
        preferences=ReadHostPreferences(dataRoot);preferences.skin="classic";AddDefaultShortcuts();
        bool allowStartupDefault=!previewMode;
#ifdef ZBOX_HOST_VALIDATION
        allowStartupDefault=Argument(L"--validation-default-autostart")==L"1";
#endif
        if(!PortableHost){
            const bool defaultStartup=initialized->firstUse&&allowStartupDefault;
            const bool repairStartup=updateInApp&&!previewMode;
            try{
                loginStartup=ReadLoginStartup();
                loginStartupAvailable=true;
                if(!loginStartup&&(repairStartup||defaultStartup))loginStartup=ReadLoginStartup(repairStartup,defaultStartup);
            }catch(const std::exception&){status=L"无法读取或恢复登录启动状态，请在设置中检查。";}
        }
        context=ui::ContextFromValues(RuntimeContext());palette=ui::Colors(context);
        std::wstring updateFailure;
        const auto updateErrorFile=dataRoot/L"update-error.txt";
        {std::ifstream error(updateErrorFile);if(error){std::array<char,4096> message{};error.read(message.data(),message.size());updateFailure=Wide(std::string(message.data(),static_cast<size_t>(error.gcount())));}}
        if(!updateFailure.empty()){std::error_code ec;std::filesystem::remove(updateErrorFile,ec);}
#ifdef ZBOX_HOST_VALIDATION
        auto updateFixture=Argument(L"--validation-update-manifest");if(!updateFixture.empty()){std::ifstream input{std::filesystem::path(updateFixture)};std::string text((std::istreambuf_iterator<char>(input)),{});vupdates::Release fixture;static_cast<updates::Release&>(fixture)=updates::ParseManifest(text,"99.0.0");availableUpdate=fixture;}
        if(validation_updates::Requested()){availableUpdate.emplace();availableUpdate->version="99.0.0";updateInApp=true;}
#endif
        supervisor=std::make_unique<InstalledNativeSupervisor>(dataRoot,WindowsHost);RefreshInstalled();DrainHistory();LoadMarket();

        INITCOMMONCONTROLSEX init{sizeof(init),ICC_WIN95_CLASSES}; InitCommonControlsEx(&init);
        WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=HostProc; cls.lpszClassName=className; cls.hCursor=LoadCursorW(nullptr,IDC_ARROW); cls.hIcon=ui::AppIcon(); RegisterClassW(&cls);
        WNDCLASSW pane{}; pane.hInstance=instance; pane.lpfnWndProc=SettingsProc; pane.lpszClassName=L"ZboxSettingsPane"; pane.hCursor=LoadCursorW(nullptr,IDC_ARROW); RegisterClassW(&pane);
        pane.lpfnWndProc=StatisticsProc;pane.lpszClassName=L"ZboxStatisticsPane";RegisterClassW(&pane);
        // Present the host and its native child controls as one buffered frame.
        hostNormalBounds=InitialHostBounds();
        const auto bounds=hostNormalBounds;
        auto hwnd=CreateWindowExW(WS_EX_COMPOSITED,cls.lpszClassName,L"ZBox",
            WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|(hostMaximized?WS_MAXIMIZE:0),
            bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,nullptr,nullptr,instance,nullptr);
        Check(hwnd!=nullptr,"Host window");trackHostWindow=true;
        hiddenToTray=Argument(L"--background")==L"1";
#ifdef ZBOX_HOST_VALIDATION
        if(!sdkPreviewFile.empty()){
            hiddenToTray=false;
            page=LocalPreview;
            localReview=std::make_shared<LocalReview>();
            localReview->paths.emplace_back(sdkPreviewFile);
            localReview->total=1;
        }
#endif
        font=Font(type::body,GetDpiForWindow(hwnd));searchFont=Font(type::subtitle,GetDpiForWindow(hwnd));ui::ThemeWindow(hwnd,context);
        shortcuts=std::make_unique<HostHotkeys>(hwnd);bool keys=RegisterShortcuts();
        if(!keys) status=shortcutIssue;
        if(hiddenToTray)pageRefreshPending=true;else RenderPage();
        UpdateHistoryTimer();
        if(preferences.menuBar||hiddenToTray)Tray(true);
        if(!hiddenToTray)ShowWindow(hwnd,SW_SHOW);
        if(!updateFailure.empty())ShowUpdateNotice(L"上次升级未完成，可重新检查更新后再试。",L"The previous update did not finish. Check for updates to try again.",updateFailure);
        auto layoutHook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,RememberLayoutWindow,0,0,WINEVENT_OUTOFCONTEXT);RememberLayoutWindow(nullptr,0,GetForegroundWindow(),0,0,0,0);
#ifdef ZBOX_HOST_VALIDATION
        if(!sdkPreviewFile.empty())ReviewNext(localReview);
        else
#endif
        {
            if(!installedIDs.empty())PostMessageW(hwnd,WM_APP+16,0,0);
            if(!previewMode||marketStore->Local())RefreshMarket();
        }
        if(!previewMode){CheckHostUpdate(false);SetTimer(hwnd,81,6*60*60*1000,nullptr);}auto result=HostMessageLoop();if(layoutHook)UnhookWinEvent(layoutHook); ui::ClearImages(); DeleteObject(font); DeleteObject(searchFont); return result;
    }catch(const FormalRootError& error){ui::ConfirmReminder(nullptr,{{L"启动未完成",L"当前数据目录无法打开，已有数据已保留。",Wide(error.what()),L"",L"退出"},{L"Startup incomplete",L"The current data folder could not be opened. Existing data is kept.",Wide(error.what()),L"",L"Exit"}},{});return 1;}
    catch(const std::exception& error) {ui::ConfirmReminder(nullptr,{{L"启动未完成",L"暂时无法打开 ZBox。",Wide(error.what()),L"",L"退出"},{L"Startup incomplete",L"ZBox could not be opened.",Wide(error.what()),L"",L"Exit"}},{});return 1;}
}
