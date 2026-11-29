#include "plugin_channel.hpp"
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iostream>
#include <mutex>

using namespace zbox;
int wmain(int argc,wchar_t** argv) {
    if(argc<3||argc>5){std::cerr<<"Usage: colorpicker-endpoint-test <absolute fixture directory> <cancel|stop> [en|zh-CN] [light|dark]\n";return 2;}
    try {
        std::filesystem::path root=argv[1];std::wstring mode=argv[2];
        std::wstring language=argc>3?argv[3]:L"en",appearance=argc>4?argv[4]:L"light";
        if(!root.is_absolute()||(mode!=L"cancel"&&mode!=L"stop")||(language!=L"en"&&language!=L"zh-CN")||(appearance!=L"light"&&appearance!=L"dark"))return 2;
        std::ifstream file(root/L"manifest.json",std::ios::binary);if(!file)throw std::runtime_error("fixture manifest missing");
        std::string json{std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
        auto manifest=ReadPluginManifest(json,{"0.1.0","windows-x86_64",1},PackageSource::Bundled,root);
        if(manifest.id!="official.colorpicker"||manifest.entry!="colorpicker-test.exe"||!manifest.capabilities.empty())throw std::runtime_error("unexpected test fixture");
        std::mutex mutex;std::condition_variable changed;unsigned opened=0,closed=0;
        auto session=NativeSession::Start(manifest,root/L"colorpicker-test.exe",{{"language",Utf8(language)},{"skin","clear-sky"},{"theme",Utf8(appearance)}},5000,{},[&](const ControlMessage& event){
            std::lock_guard lock(mutex);if(event.action=="usage.opened")++opened;else if(event.action=="usage.closed")++closed;changed.notify_all();
        });
        HANDLE process{};Check(DuplicateHandle(GetCurrentProcess(),session->Process(),GetCurrentProcess(),&process,SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,0),"Retain fixture process");Handle owned(process);
        std::cout<<"fixture PID "<<session->Pid()<<"; clipboard is disabled in the test binary\n"<<std::flush;
        auto result=session->Call("open",{},false,30000);
        if(!result.result.ok||result.result.values.at("state")!="picking")throw std::runtime_error("picker did not open");
        std::cout<<"picker opened; "<<(mode==L"cancel"?"press Esc or right-click":"waiting for protocol stop")<<"\n"<<std::flush;
        if(mode==L"cancel"){
            std::unique_lock lock(mutex);
            if(!changed.wait_for(lock,std::chrono::seconds(60),[&]{return closed>0;}))throw std::runtime_error("cancel event timeout");
            lock.unlock();
            if(WaitForSingleObject(owned.get(),5000)!=WAIT_OBJECT_0)throw std::runtime_error("picker did not exit after cancel");
            DWORD code{};Check(GetExitCodeProcess(owned.get(),&code),"Read fixture exit");
            if(code!=0||!session->CollectExited())throw std::runtime_error("picker did not exit cleanly");
            {std::lock_guard verify(mutex);if(opened!=1||closed!=1)throw std::runtime_error("unexpected usage events");}
            std::cout<<"PASS opened=1 closed=1; picker exited naturally after cancel\n";return 0;
        }
        session->BeginPrepareClose();
        if(session->WaitPrepareClose(5000)!=ClosePreparation::Allowed)throw std::runtime_error("close denied");
        auto exit=session->Stop(15000);
        if(exit.forced||exit.exitCode!=0||WaitForSingleObject(owned.get(),5000)!=WAIT_OBJECT_0)throw std::runtime_error("fixture process did not exit cleanly");
        {std::lock_guard lock(mutex);if(opened!=1||closed!=1)throw std::runtime_error("unexpected usage events");}
        std::cout<<"PASS opened=1 closed=1; protocol stop exited cleanly\n";return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
