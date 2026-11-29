// Isolated synthetic identity handshake over the existing native session only.
#include "../src/native_endpoint.hpp"
#include "../src/ipc.hpp"
#include <iostream>

using namespace zbox;
namespace {
constexpr UINT Request=WM_APP+81,ParentClosed=WM_APP+82;
std::unique_ptr<NativeEndpoint> endpoint;
PluginManifest Manifest(){
    PluginManifest m;m.id="example.web-identity-fixture";m.runtime="native";m.version="1.0.0";
    m.actions={{"identify","Synthetic identity",{{"id",{"",true}},{"entry",{"",true}}},{{"status",""}},false,false}};
    return m;
}
LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM,LPARAM parameter){
    if(message==Request){
        auto request=endpoint->Take(parameter);
        if(request->action=="context")return 0;
        if(request->action=="stop"){endpoint->Reply(*request);DestroyWindow(window);return 0;}
        if(request->action=="identify"){
            auto id=request->values.find("id"),entry=request->values.find("entry");
            if(id==request->values.end()||entry==request->values.end()||id->second!="example.synthetic-web"||entry->second!="index.html")endpoint->Reject(*request,"identity_mismatch","Synthetic identity rejected.");
            else endpoint->Reply(*request,{{"status","matched"}});
            return 0;
        }
    }
    if(message==ParentClosed){DestroyWindow(window);return 0;}
    if(message==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,0,parameter);
}
int Child(){
    WNDCLASSW cls{};cls.lpfnWndProc=WindowProc;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"zBox.SyntheticIdentityFixture";
    if(!RegisterClassW(&cls))return 2;
    HWND owner=CreateWindowExW(0,cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,cls.hInstance,nullptr);
    if(!owner)return 3;
    endpoint=std::make_unique<NativeEndpoint>(owner,Request,ParentClosed,Manifest());
    MSG message{};int result=0;
    while((result=GetMessageW(&message,nullptr,0,0))>0){TranslateMessage(&message);DispatchMessageW(&message);}
    endpoint.reset();return result<0?4:static_cast<int>(message.wParam);
}
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
Handle Retain(HANDLE process){HANDLE copy=nullptr;Check(DuplicateHandle(GetCurrentProcess(),process,GetCurrentProcess(),&copy,SYNCHRONIZE,FALSE,0),"retain process");return Handle(copy);}
void Exited(HANDLE process){Require(WaitForSingleObject(process,5000)==WAIT_OBJECT_0,"process not reaped");}
}
int wmain(){
    try{
        if(NativeEndpoint::Requested())return Child();
        const auto executable=ExeDirectory()/L"web-managed-identity.exe";
        auto manifest=Manifest();
        auto session=NativeSession::Start(manifest,executable,{{"language","zh-CN"}},5000);
        auto process=Retain(session->Process());
        auto good=session->Call("identify",{{"id","example.synthetic-web"},{"entry","index.html"}});
        Require(good.result.ok&&good.result.values.at("status")=="matched","identity reply");
        auto wrong=session->Call("identify",{{"id","example.wrong"},{"entry","index.html"}});
        Require(!wrong.result.ok&&wrong.result.code=="identity_mismatch","wrong id accepted");
        auto entry=session->Call("identify",{{"id","example.synthetic-web"},{"entry","../other.html"}});
        Require(!entry.result.ok&&entry.result.code=="identity_mismatch","wrong entry accepted");
        bool oversized=false;try{session->Call("identify",{{"id",std::string(70000,'x')},{"entry","index.html"}});}catch(const WireError&){oversized=true;}catch(const ManifestError&){oversized=true;}
        Require(oversized,"oversized accepted");
        Require(session->Call("identify",{{"id","example.synthetic-web"},{"entry","index.html"}}).result.ok,"oversized affected session");
        auto exit=session->Stop();Require(!exit.forced&&exit.exitCode==0,"normal stop");Exited(process.get());
        auto eof=NativeSession::Start(manifest,executable,{{"language","zh-CN"}},5000);auto eofProcess=Retain(eof->Process());
        auto closed=eof->CloseControl();Require(!closed.forced&&closed.exitCode==0,"EOF exit");Exited(eofProcess.get());
        auto name=RandomPipeName();auto pipe=CreateServerPipe(name);bool rejected=false;
        try{ConnectControlPipe(name,GetCurrentProcessId()+1);}catch(const ControlChannelError& error){rejected=error.code=="server_identity";}
        Require(rejected,"forged parent accepted");
        std::cout<<"PASS synthetic identity match, rejects, EOF and process exit\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
