#include "plugin_channel.hpp"
#include <array>
#include <fstream>
#include <iostream>

using namespace zbox;
namespace {
void Raw(HANDLE pipe,std::string text,size_t chunk=8192) {
    size_t offset=0;
    while(offset<text.size())offset+=ControlTransfer(pipe,text.data()+offset,static_cast<DWORD>(std::min(chunk,text.size()-offset)),true,GetTickCount64()+5000,nullptr);
}
void Mark(const wchar_t* argument,DWORD value) {
    auto path=Argument(argument);if(!path.empty())std::ofstream(std::filesystem::path(path))<<value;
}
}
int wmain() {
    try {
        auto mode=Argument(L"--test-mode"),name=Argument(L"--zbox-control-pipe"),eventGate=Argument(L"--test-event-gate");
        if(mode==L"inherit"&&SetEvent(reinterpret_cast<HANDLE>(std::stoull(Argument(L"--test-inherited-handle")))))return 3;
        Mark(L"--test-pid-file",GetCurrentProcessId());
        if(mode==L"no-connect")Sleep(INFINITE);
        if(mode==L"rogue") {
            auto exe=ExeDirectory()/L"zbox-native-peer.exe";
            auto command=L"\""+exe.wstring()+L"\" --zbox-control-pipe \""+name+L"\" --zbox-parent-pid "+Argument(L"--zbox-parent-pid");
            STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION child{};
            Check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child),"rogue child");
            Handle process(child.hProcess),thread(child.hThread);Sleep(INFINITE);
        }
        auto parent=static_cast<DWORD>(std::stoul(Argument(L"--zbox-parent-pid")));
        auto pipe=ConnectControlPipe(name,mode==L"wrong-server"?GetCurrentProcessId():parent);
        if(mode==L"no-ready")Sleep(INFINITE);
        SendControl(pipe.get(),{1,"ready",mode==L"wrong-ready"?"opened":"ready",{}},GetTickCount64()+5000,nullptr);
        if(mode==L"no-read")Sleep(INFINITE);
        ControlMessageDecoder decoder;std::array<char,8192> bytes{};bool context=false;unsigned closeRequests=0;
        const std::string draft="draft:未保存内容"; // Synthetic in-memory edit, never a user document.
        try {
            for(;;) {
                auto count=ControlTransfer(pipe.get(),bytes.data(),static_cast<DWORD>(bytes.size()),false,UINT64_MAX,nullptr);
                for(const auto& request:decoder.Append(std::string_view(bytes.data(),count))) {
                    if(request.action=="context") {
                        context=request.values.at("language")=="zh-CN";
                        // Test binary only: installed-session fixtures cannot pass EXE arguments.
                        auto scenario=request.values.find("test.stopBehavior");
                        if(scenario!=request.values.end()&&(scenario->second=="ignore-stop"||scenario->second=="no-exit"))mode=Wide(scenario->second);
                        auto close=request.values.find("test.closeBehavior");
                        if(close!=request.values.end()&&close->second.starts_with("close-"))mode=Wide(close->second);
                        auto gate=request.values.find("test.eventGate");if(gate!=request.values.end())eventGate=Wide(gate->second);
                        continue;
                    }
                    if(!context)throw std::runtime_error("context must precede business");
                    if(request.action=="prepareClose"&&mode==L"close-silent") {Mark(L"--test-marker",1);Sleep(INFINITE);}
                    if(request.action=="prepareClose") {
                        ++closeRequests;Mark(L"--test-marker",closeRequests);
                        if(mode==L"close-slow")Sleep(300);
                        if(mode==L"close-eof") {pipe.reset();Sleep(INFINITE);}
                        if(mode==L"close-exit")return 0;
                        if(mode==L"close-json") {Raw(pipe.get(),"{bad}\n");continue;}
                        ControlMessage response{1,request.id,"close.prepared",{{"allowed",mode==L"close-deny"||(mode==L"close-deny-first"&&closeRequests==1)?"false":"true"}}};
                        if(mode==L"close-invalid")response.values["allowed"]="TRUE";
                        if(mode==L"close-missing")response.values.clear();
                        if(mode==L"close-wrong-id")response.id="foreign";
                        if(mode==L"close-wrong-action")response.action="ok";
                        auto encoded=EncodeControlMessage(response);
                        if(mode==L"close-duplicate")encoded+=encoded;
                        Raw(pipe.get(),encoded);
                        if(mode==L"close-late-duplicate") {Sleep(100);Raw(pipe.get(),encoded);}
                        continue;
                    }
                    if(request.action=="stop") {
                        if(mode==L"close-stop-slow") {Mark(L"--test-marker",99);Sleep(300);}
                        if(mode==L"ignore-stop")Sleep(INFINITE);
                        SendControl(pipe.get(),{1,request.id,"ok",{}},GetTickCount64()+5000,nullptr);
                        if(mode==L"no-exit")Sleep(INFINITE);
                        return 0;
                    }
                    if(mode==L"close-natural-gated"&&request.action=="open") {
                        SendControl(pipe.get(),{1,request.id,"opened",{}},GetTickCount64()+5000,nullptr);
                        const auto closeGate=std::filesystem::path(eventGate+L".close"),closed=std::filesystem::path(eventGate+L".closed"),exitGate=std::filesystem::path(eventGate+L".exit");
                        auto deadline=GetTickCount64()+5000;while(!std::filesystem::exists(closeGate)&&GetTickCount64()<deadline)Sleep(1);
                        if(!std::filesystem::exists(closeGate))return 4;
                        pipe.reset();std::ofstream(closed)<<"closed";
                        deadline=GetTickCount64()+5000;while(!std::filesystem::exists(exitGate)&&GetTickCount64()<deadline)Sleep(1);
                        return std::filesystem::exists(exitGate)?0:4;
                    }
                    if(mode==L"close-crash"&&request.action=="open")ExitProcess(37);
                    if(mode.starts_with(L"paste-")){
                        if(mode!=L"paste-hidden")SendControl(pipe.get(),{1,"main","usage.opened",{}},GetTickCount64()+5000,nullptr);
                        ControlMessage event{1,mode==L"paste-id"?"spoofed":"","paste.request",{}};
                        if(mode==L"paste-payload")event.values["target"]="123";
                        SendControl(pipe.get(),event,GetTickCount64()+5000,nullptr);
                        if(mode==L"paste-repeat")SendControl(pipe.get(),event,GetTickCount64()+5000,nullptr);
                    }
                    if(mode.starts_with(L"patch-")){
                        if(mode!=L"patch-hidden")SendControl(pipe.get(),{1,"main","usage.opened",{}},GetTickCount64()+5000,nullptr);
                        ControlMessage event{1,mode==L"patch-id"?"spoofed":"","settings.patch",{{"backgroundReminders","true"}}};
                        if(mode==L"patch-large")event.values["backgroundReminders"]=std::string(257,'x');
                        if(mode==L"patch-empty")event.values.clear();
                        SendControl(pipe.get(),event,GetTickCount64()+5000,nullptr);
                    }
                    if(mode.starts_with(L"settings-")){
                        if(mode!=L"settings-hidden")SendControl(pipe.get(),{1,mode==L"settings-pin"?"pin-1":"main","usage.opened",{}},GetTickCount64()+5000,nullptr);
                        ControlMessage event{1,mode==L"settings-id"?"spoofed":"","settings.open",{}};
                        if(mode==L"settings-payload")event.values["id"]="other.app";
                        SendControl(pipe.get(),event,GetTickCount64()+5000,nullptr);
                    }
                    if(mode==L"usage-flood"){for(int i=0;i<65;++i)SendControl(pipe.get(),{1,"window-"+std::to_string(i),"usage.opened",{}},GetTickCount64()+5000,nullptr);Sleep(INFINITE);}
                    if(mode==L"usage-unknown-close"){SendControl(pipe.get(),{1,"unknown","usage.closed",{}},GetTickCount64()+5000,nullptr);Sleep(INFINITE);}
                    if(mode==L"crash")ExitProcess(37);
                    if(mode==L"close-action-silent")Sleep(INFINITE);
                    if(mode==L"close-action-json") {Raw(pipe.get(),"{bad}\n");continue;}
                    if(mode==L"close-action-json-exit-gated") {Raw(pipe.get(),"{bad}\n");auto deadline=GetTickCount64()+5000;while(!std::filesystem::exists(eventGate)&&GetTickCount64()<deadline)Sleep(1);return 0;}
                    if(mode==L"partial") {Raw(pipe.get(),"{\"version\":1");return 0;}
                    if(mode==L"oversized") {Raw(pipe.get(),std::string(65537,'x'));Sleep(INFINITE);}
                    if(mode==L"bad-json") {Raw(pipe.get(),"{bad}\n");Sleep(INFINITE);}
                    if(mode==L"bad-utf8") {Raw(pipe.get(),std::string("{\"version\":1,\"id\":\"")+"\xff"+"\",\"action\":\"ok\",\"values\":{}}\n");Sleep(INFINITE);}
                    if(mode==L"wrong-version") {Raw(pipe.get(),"{\"version\":2,\"id\":\"x\",\"action\":\"ok\",\"values\":{}}\n");Sleep(INFINITE);}
                    if(mode==L"silent")Sleep(INFINITE);
                    if(mode==L"slow") {Mark(L"--test-marker",1);Sleep(500);}
                    if(mode==L"callback-before-gate") {
                        Mark(L"--test-marker",1);
                        auto deadline=GetTickCount64()+5000;
                        while(!std::filesystem::exists(eventGate)&&GetTickCount64()<deadline)Sleep(1);
                        if(!std::filesystem::exists(eventGate))return 4;
                        SendControl(pipe.get(),{1,request.id,"overlay.ready",{{"state","ready"}}},GetTickCount64()+5000,nullptr);
                        Mark(L"--test-marker",2);Sleep(INFINITE);
                    }
                    ControlMessage reply{1,request.id,request.action=="open"?"opened":"action.completed",request.values};
                    if(mode.starts_with(L"close-")&&request.action=="echo")reply.values["text"]=draft;
                    if(mode==L"wrong-id")reply.id="foreign";
                    if(mode==L"bad-output")reply.values["undeclared"]="invalid";
                    if(mode==L"error"||mode==L"cancelled") {reply.action=Utf8(mode);reply.values={{"code","test_failure"},{"message","测试动作未完成"}};}
                    auto encoded=EncodeControlMessage(reply);
                    if(mode==L"event-ordered") {
                        SendControl(pipe.get(),{1,request.id,"overlay.ready",{{"state","first"}}},GetTickCount64()+5000,nullptr);
                        SendControl(pipe.get(),{1,request.id,"pin.request",{{"state","second"}}},GetTickCount64()+5000,nullptr);
                    }
                    if(mode==L"event-gated"||mode==L"close-event-gated") {
                        SendControl(pipe.get(),{1,request.id,"overlay.ready",{{"state","ready"}}},GetTickCount64()+5000,nullptr);
                        auto deadline=GetTickCount64()+5000;while(!std::filesystem::exists(eventGate)&&GetTickCount64()<deadline)Sleep(1);
                        if(!std::filesystem::exists(eventGate))return 4;
                    }
                    if(mode==L"events"||mode==L"events-only"||mode==L"flood"||mode==L"byte-flood") {
                        auto event=EncodeControlMessage({1,request.id,"overlay.ready",{{"state",mode==L"byte-flood"?std::string(60000,'x'):"ready"}}});
                        for(int i=0;i<(mode==L"flood"?33:mode==L"byte-flood"?5:2);++i)Raw(pipe.get(),event);
                        if(mode!=L"events")Sleep(INFINITE);
                    }
                    if(mode==L"duplicate")encoded+=encoded;
                    Raw(pipe.get(),encoded,mode==L"split"?1:8192);
                    if(mode==L"delayed-duplicate") {Sleep(100);Raw(pipe.get(),encoded);}
                }
            }
        } catch(const ControlChannelError& error) {
            if(error.code!="peer_eof")throw;decoder.Finish();return 0;
        }
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 2;}
}
