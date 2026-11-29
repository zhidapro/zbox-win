#include "plugin_channel.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

using namespace zbox;
namespace fs=std::filesystem;
void Require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
PluginManifest Manifest(){PluginManifest m;m.id="example.channel";m.runtime="native";m.version="1.0.0";m.preparesClose=true;m.actions={{"open","Open",{},{},true,false}};return m;}
bool Marker(const fs::path& path,int expected){std::ifstream input(path);int value=0;return bool(input>>value)&&value==expected;}
int wmain(int argc,wchar_t** argv){
    if(argc!=3)return 2;
    try {
        fs::path root=fs::absolute(argv[2]);Require(fs::create_directory(root),"fixture already exists or cannot create");
        auto gate=root/L"gate",marker=root/L"marker";
        auto delayed=NativeSession::Start(Manifest(),argv[1],{{"language","zh-CN"}},3000,{L"--test-mode",L"callback-before-gate",L"--test-marker",marker.wstring(),L"--test-event-gate",gate.wstring()});
        bool called=false;auto began=GetTickCount64();std::string outcome;
        try{delayed->Call("open",{},false,50,[&](const ControlMessage&){called=true;});outcome="success";}catch(const ControlChannelError& e){outcome=e.code;}
        auto ended=GetTickCount64();auto deadline=GetTickCount64()+5000;
        while(!Marker(marker,1)&&GetTickCount64()<deadline)Sleep(1);
        Require(outcome=="timeout"&&!called&&Marker(marker,1)&&!fs::exists(gate),"pre-event timeout fixture failed");
        std::ofstream(gate)<<"release";deadline=GetTickCount64()+5000;
        while(!Marker(marker,2)&&GetTickCount64()<deadline)Sleep(1);
        Require(Marker(marker,2),"peer did not send event after gate opened");
        std::cout<<"before_callback elapsed_ms="<<(ended-began)<<" callback_entered="<<called<<" result="<<outcome<<" peer_sent_after_gate=1\n";
        delayed.reset();

        auto held=NativeSession::Start(Manifest(),argv[1],{{"language","zh-CN"}},3000,{L"--test-mode",L"events"});
        Handle entered(CreateEventW(nullptr,TRUE,FALSE,nullptr)),release(CreateEventW(nullptr,TRUE,FALSE,nullptr)),returned(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        Require(entered&&release&&returned,"create synchronization events");
        std::string result;ULONGLONG callbackAt=0,returnAt=0;
        std::jthread worker([&]{try{held->Call("open",{},false,1000,[&](const ControlMessage&){callbackAt=GetTickCount64();SetEvent(entered.get());WaitForSingleObject(release.get(),5000);});result="success";}catch(const ControlChannelError& e){result=e.code;}catch(...){result="unexpected";}returnAt=GetTickCount64();SetEvent(returned.get());});
        auto observed=WaitForSingleObject(entered.get(),3000);DWORD early=WAIT_FAILED;
        if(observed==WAIT_OBJECT_0)early=WaitForSingleObject(returned.get(),1200);
        auto releasedAt=GetTickCount64();SetEvent(release.get());worker.join();
        Require(observed==WAIT_OBJECT_0&&early==WAIT_TIMEOUT&&result=="timeout"&&returnAt>=releasedAt,"callback was not held until release or wrong result");
        std::cout<<"held_callback entered_tick="<<callbackAt<<" release_tick="<<releasedAt<<" returned_tick="<<returnAt<<" returned_before_release=0 result="<<result<<"\n";
        std::cout<<"PASS timeout can precede callback; entered callback is synchronous and not preempted\n";return 0;
    } catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
