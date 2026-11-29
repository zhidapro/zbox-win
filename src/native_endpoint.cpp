#include "native_endpoint.hpp"
#include "host_version.h"
#include <array>
#include <fstream>
#include <mutex>
#include <thread>
#include <set>

namespace zbox {
struct NativeEndpoint::State {
    HWND owner;UINT message,closed;PluginManifest manifest;DWORD parent=0;
    Handle pipe,cancel;std::thread reader;std::mutex write,queue;
    std::set<ControlMessage*> pending;bool closeAllowed=false;
    State(HWND window,UINT event,UINT eof,const PluginManifest& m):owner(window),message(event),closed(eof),manifest(m){
        auto text=Utf8(Argument(L"--zbox-parent-pid"));size_t used=0;auto pid=std::stoul(text,&used);if(used!=text.size()||pid==0||pid>MAXDWORD)throw std::runtime_error("invalid_parent_pid");parent=static_cast<DWORD>(pid);
        pipe=ConnectControlPipe(Argument(L"--zbox-control-pipe"),parent);cancel=Handle(CreateEventW(nullptr,TRUE,FALSE,nullptr));Check(bool(cancel),"Endpoint cancellation");
    }
    void Send(const ControlMessage& m){std::lock_guard lock(write);SendControl(pipe.get(),m,GetTickCount64()+5000,cancel.get());}
    void Run(){
        try{ControlMessageDecoder decoder;std::array<char,8192> bytes{};bool context=false;
            for(;;){auto count=ControlTransfer(pipe.get(),bytes.data(),static_cast<DWORD>(bytes.size()),false,UINT64_MAX,cancel.get());
                for(auto& request:decoder.Append(std::string_view(bytes.data(),count))){
                    if(request.action=="context")context=true;
                    else if(!context){Send({1,request.id,"error",{{"code","context_required"},{"message","Host context is required."}}});continue;}
                    else if(request.action!="prepareClose"&&request.action!="stop"){
                        try{ValidatePluginInvocation(manifest,{request.version,request.id,manifest.id,request.action,request.values},false);}
                        catch(const ManifestError& e){Send({1,request.id,"error",{{"code",e.code},{"message","Action declaration or parameters rejected."}}});continue;}
                    }
                    auto owned=std::make_unique<ControlMessage>(std::move(request));
                    {std::lock_guard lock(queue);if(pending.size()>=8)throw ControlChannelError("endpoint_queue_limit");pending.insert(owned.get());}
                    auto raw=owned.release();if(!PostMessageW(owner,message,0,reinterpret_cast<LPARAM>(raw))){std::lock_guard lock(queue);pending.erase(raw);delete raw;return;}
                }
            }
        }catch(const ControlChannelError& e){if(e.code=="peer_eof")PostMessageW(owner,closed,0,0);}
        catch(...){/* Retain the UI on protocol faults; host recovery owns the decision. */}
    }
    ~State(){SetEvent(cancel.get());if(reader.joinable())reader.join();MSG item{};while(PeekMessageW(&item,owner,message,message,PM_REMOVE)){}std::lock_guard lock(queue);for(auto request:pending)delete request;}
};
NativeEndpoint::NativeEndpoint(HWND owner,UINT message,UINT closed,const PluginManifest& manifest):state_(std::make_unique<State>(owner,message,closed,manifest)){
    state_->Send({1,"ready","ready",{}});state_->reader=std::thread([state=state_.get()]{state->Run();});
}
NativeEndpoint::~NativeEndpoint()=default;
bool NativeEndpoint::Requested(){return !Argument(L"--zbox-control-pipe").empty();}
DWORD NativeEndpoint::ParentPid()const{return state_->parent;}
std::unique_ptr<ControlMessage> NativeEndpoint::Take(LPARAM pointer){auto request=reinterpret_cast<ControlMessage*>(pointer);std::lock_guard lock(state_->queue);if(!state_->pending.erase(request))throw std::runtime_error("unknown_endpoint_request");if(request->action!="context"&&request->action!="prepareClose"&&request->action!="stop")state_->closeAllowed=false;return std::unique_ptr<ControlMessage>(request);}
bool NativeEndpoint::Reply(const ControlMessage& request,std::map<std::string,std::string> values){
    if(request.action=="context")return true;
    if(request.action=="stop"){
        if(state_->manifest.preparesClose.value_or(false)&&!state_->closeAllowed){Reject(request,"close_not_prepared","Close has not been approved.");return false;}
        state_->Send({1,request.id,"ok",std::move(values)});return true;
    }
    ControlMessage response{1,request.id,request.action=="open"?"opened":"action.completed",std::move(values)};
    NativeActionReply(response,state_->manifest,{1,request.id,state_->manifest.id,request.action,request.values});state_->closeAllowed=false;state_->Send(response);return true;
}
void NativeEndpoint::Reject(const ControlMessage& request,const std::string& code,const std::string& message){state_->Send({1,request.id,"error",{{"code",code},{"message",message}}});}
void NativeEndpoint::PreparedClose(const ControlMessage& request,bool allowed){if(request.action!="prepareClose")throw std::runtime_error("invalid_close_request");state_->closeAllowed=allowed;state_->Send({1,request.id,"close.prepared",{{"allowed",allowed?"true":"false"}}});}
void NativeEndpoint::Event(const ControlMessage& request,const std::string& action){if(action!="overlay.ready"&&action!="pin.request")throw std::runtime_error("invalid_native_event");state_->Send({1,request.id,action,{}});}
void NativeEndpoint::Usage(const std::string& id,bool opened){if(id.empty()||id.size()>128)throw std::runtime_error("invalid_usage_id");try{state_->Send({1,id,opened?"usage.opened":"usage.closed",{}});}catch(const ControlChannelError&){/* Statistics transport failure must not destroy visible work. */}}
void NativeEndpoint::OpenSettings(){AllowSetForegroundWindow(state_->parent);state_->Send({1,"","settings.open",{}});}
void NativeEndpoint::Performed(uint64_t sequence){if(!sequence)throw std::runtime_error("invalid_execution_id");try{state_->Send({1,std::to_string(sequence),"usage.performed",{}});}catch(const ControlChannelError&){/* Statistics failure never repeats the completed action. */}}
void NativeEndpoint::PatchSettings(const std::map<std::string,std::string>& values){if(std::find(state_->manifest.capabilities.begin(),state_->manifest.capabilities.end(),"settings.write")==state_->manifest.capabilities.end())throw std::runtime_error("settings_not_declared");state_->Send({1,"","settings.patch",values});}
void NativeEndpoint::RequestPaste(){if(std::find(state_->manifest.capabilities.begin(),state_->manifest.capabilities.end(),"target.paste")==state_->manifest.capabilities.end())throw std::runtime_error("paste_not_declared");AllowSetForegroundWindow(state_->parent);state_->Send({1,"","paste.request",{}});}
PluginManifest ReadOwnNativeManifest(){
    auto path=ExeDirectory()/L"manifest.json";auto size=std::filesystem::file_size(path);if(size>65536)throw std::runtime_error("manifest_too_large");std::ifstream file(path,std::ios::binary);if(!file)throw std::runtime_error("manifest_unavailable");std::string bytes(static_cast<size_t>(size),'\0');if(!file.read(bytes.data(),bytes.size()))throw std::runtime_error("manifest_read_failed");return ReadPluginManifest(bytes,{ZBOX_HOST_VERSION,"windows-x86_64",1},PackageSource::Bundled,ExeDirectory());
}
}
