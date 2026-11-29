#include "input_source_core.hpp"
#include "native_endpoint.hpp"
#include <wtsapi32.h>

using namespace zbox;
namespace {
constexpr UINT RequestMessage=WM_APP+1,ParentClosed=WM_APP+2,ForegroundChanged=WM_APP+3;
HWND controller{};std::unique_ptr<NativeEndpoint> endpoint;HWINEVENTHOOK hook{};
std::filesystem::path root;std::vector<inputsource::Rule> rules;
std::map<std::string,std::string> settings;inputsource::Target queued;
std::vector<inputsource::Source> sources;std::string initial,desired,lastApp,lastError;
DWORD lastPid{},inputAtEntry{};bool configurationError=false,loaded=false,running=false,suspended=false;uint64_t executions=0,due=0;
void Cancel(){KillTimer(controller,1);queued={};due=0;}
void Reload(){Cancel();try{auto next=ReadLightAppSettings(root,inputsource::ID);settings=std::move(next);auto updated=inputsource::LoadRules(root);rules=std::move(updated);loaded=true;configurationError=false;lastError.clear();}catch(...){configurationError=true;}}
void Schedule(bool force=false){auto app=inputsource::Foreground();if(!force&&app.id==lastApp&&app.pid==lastPid)return;lastApp=app.id;lastPid=app.pid;Cancel();if(!running||suspended||app.id.empty()||app.pid==GetCurrentProcessId()||app.pid==endpoint->ParentPid())return;
    if(settings["defaultInputSourceID"].empty()&&std::none_of(rules.begin(),rules.end(),[&](const auto& rule){return rule.appID==app.id;})){
        // Keep a failed switch visible when the user returns to settings.
        return;
    }
    queued=app;try{sources=inputsource::Catalog();initial=inputsource::Current(app.window,sources,endpoint->ParentPid());LASTINPUTINFO input{sizeof(input)};inputAtEntry=GetLastInputInfo(&input)?input.dwTime:0;due=GetTickCount64()+80;SetTimer(controller,1,80,nullptr);}catch(...){lastError="source_unavailable";}}
void CALLBACK Activated(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD){PostMessageW(controller,ForegroundChanged,0,0);}
std::map<std::string,std::string> Status(){auto app=inputsource::Foreground();std::string source;if(running&&app.pid!=endpoint->ParentPid()&&app.pid!=GetCurrentProcessId()&&(!settings["defaultInputSourceID"].empty()||std::any_of(rules.begin(),rules.end(),[&](const auto& rule){return rule.appID==app.id;})))source=inputsource::Current(app.window,inputsource::Catalog(),endpoint->ParentPid());return {{"state",running?(suspended?"suspended":"running"):"stopped"},{"sourceID",source},{"lastError",configurationError?"invalid_settings":lastError}};}
LRESULT CALLBACK Proc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==ParentClosed){PostQuitMessage(0);return 0;}
    if(m==ForegroundChanged){Schedule();return 0;}
    if(m==WM_POWERBROADCAST){if(wp==PBT_APMSUSPEND){suspended=true;Cancel();}else if(wp==PBT_APMRESUMEAUTOMATIC||wp==PBT_APMRESUMESUSPEND){suspended=false;Schedule(true);}return TRUE;}
    if(m==WM_WTSSESSION_CHANGE){if(wp==WTS_SESSION_LOCK||wp==WTS_SESSION_LOGOFF||wp==WTS_CONSOLE_DISCONNECT||wp==WTS_REMOTE_DISCONNECT){suspended=true;Cancel();}else if(wp==WTS_SESSION_UNLOCK||wp==WTS_SESSION_LOGON||wp==WTS_CONSOLE_CONNECT||wp==WTS_REMOTE_CONNECT){suspended=false;Schedule(true);}return 0;}
    if(m==WM_TIMER){try{
        auto current=inputsource::Foreground();if(!running||suspended||current.pid!=queued.pid||current.id!=queued.id||current.thread!=queued.thread){Cancel();return 0;}
        if(wp==1){auto now=GetTickCount64();if(now<due){SetTimer(w,1,static_cast<UINT>(due-now),nullptr);return 0;}KillTimer(w,1);auto actual=inputsource::Current(queued.window,sources,endpoint->ParentPid());LASTINPUTINFO input{sizeof(input)};if(GetLastInputInfo(&input)&&inputsource::IsManualChange(initial,actual,inputAtEntry,input.dwTime)){Cancel();return 0;}auto decision=inputsource::Resolve(queued.id,rules,settings["defaultInputSourceID"],sources);if(decision.kind==inputsource::DecisionKind::Keep){lastError.clear();Cancel();return 0;}if(decision.kind==inputsource::DecisionKind::Unavailable){lastError="source_unavailable";Cancel();return 0;}desired=decision.source;if(actual==desired){lastError.clear();Cancel();return 0;}auto source=std::find_if(sources.begin(),sources.end(),[](auto& s){return s.id==desired;});if(source==sources.end()){lastError="source_unavailable";Cancel();return 0;}auto outcome=inputsource::Request(queued.window,*source,endpoint->ParentPid());if(outcome==inputsource::SwitchOutcome::Failed)lastError="selection_failed";else{lastError.clear();if(outcome==inputsource::SwitchOutcome::Changed)endpoint->Performed(++executions);}Cancel();}
    }catch(...){lastError="selection_failed";Cancel();}return 0;}
    if(m==RequestMessage){auto request=endpoint->Take(lp);try{
        if(request->action=="context"){root=Wide(request->values.at("dataRoot"));if(!loaded)Reload();}
        else if(request->action=="prepareClose")endpoint->PreparedClose(*request,true);
        else if(request->action=="stop"){running=false;Cancel();if(endpoint->Reply(*request))PostQuitMessage(0);}
        else if(request->action=="open"){endpoint->OpenSettings();endpoint->Reply(*request,Status());if(!running)PostQuitMessage(0);}
        else if(request->action=="settings"){Reload();endpoint->Reply(*request,Status());if(running&&!inputsource::Automatic(settings)){running=false;PostQuitMessage(0);}}
        else if(request->action=="input-source.start"){Reload();if(!loaded){endpoint->Reject(*request,"invalid_settings","Input source rules could not be read.");PostQuitMessage(0);}else if(!inputsource::Automatic(settings)){endpoint->Reject(*request,"disabled","Automatic switching is disabled.");PostQuitMessage(0);}else{if(!running){hook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,Activated,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);Check(hook!=nullptr,"foreground_hook_failed");running=true;Schedule(true);}endpoint->Reply(*request,Status());}}
        else if(request->action=="input-source.status"){endpoint->Reply(*request,Status());if(!running)PostQuitMessage(0);}
        else endpoint->Reject(*request,"unknown_action","Unknown action");
    }catch(const std::exception& e){endpoint->Reject(*request,"input_source_failed",e.what());}return 0;}
    return DefWindowProcW(w,m,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){try{if(!NativeEndpoint::Requested())return 1;ComApartment com;WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=Proc;cls.lpszClassName=L"ZBox.InputSource.Controller";RegisterClassW(&cls);controller=CreateWindowExW(0,cls.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);Check(controller!=nullptr,"input_source_controller");WTSRegisterSessionNotification(controller,NOTIFY_FOR_THIS_SESSION);auto manifest=ReadOwnNativeManifest();endpoint=std::make_unique<NativeEndpoint>(controller,RequestMessage,ParentClosed,manifest);MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}running=false;Cancel();if(hook)UnhookWinEvent(hook);WTSUnRegisterSessionNotification(controller);endpoint.reset();DestroyWindow(controller);return 0;}catch(...){return 1;}}
