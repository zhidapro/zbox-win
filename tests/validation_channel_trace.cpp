#include "plugin_channel.hpp"
#include "validation_channel_trace.hpp"
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace zbox;
void Require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
void PrintRecord(const char* scenario,const validation::Record& r){std::cout<<scenario<<" tick="<<r.tick<<" event="<<static_cast<int>(r.event)<<" error="<<r.error<<" processWait="<<r.processWait<<" exitCode="<<r.exitCode<<" flags="<<r.flags<<" pid="<<r.pid<<" action="<<static_cast<int>(r.action)<<" request="<<r.request<<'\n';}
PluginManifest Manifest(){PluginManifest m;m.id="example.channel";m.runtime="native";m.version="1.0.0";m.actions={{"open","Open",{},{},true,false}};return m;}
int wmain(int argc,wchar_t** argv){
    if(argc!=2)return 2;
    try {
        validation::Reset();
        auto session=NativeSession::Start(Manifest(),argv[1],{{"language","zh-CN"}},3000,{L"--test-mode",L"close-eof"});
        session->BeginPrepareClose();
        try {session->WaitPrepareClose();throw std::runtime_error("expected EOF");}catch(const ControlChannelError& e){Require(e.code=="peer_eof","wrong error");}
        Require(WaitForSingleObject(session->Process(),0)==WAIT_TIMEOUT,"unconsenting peer must remain alive");
        size_t count{},dropped{};auto records=validation::Snapshot(count,dropped);
        bool transfer=false,reader=false,fault=false,terminate=false;ULONGLONG first=0,last=0;
        for(size_t i=0;i<count;++i){const auto& r=records[i];PrintRecord("live_peer",r);if(!first)first=r.tick;Require(r.tick>=last,"timestamps out of order");last=r.tick;
            transfer|=r.event==validation::Event::TransferRead;
            reader|=r.event==validation::Event::ReaderEof&&r.processWait==WAIT_TIMEOUT&&r.exitCode==STILL_ACTIVE;
            fault|=r.event==validation::Event::FaultBefore&&r.processWait==WAIT_TIMEOUT&&(r.flags&4u)!=0&&r.action==validation::Action::PrepareClose&&r.request>0;
            terminate|=r.event==validation::Event::TerminateRequested;
        }
        Require(!dropped&&transfer&&reader&&fault&&!terminate,"missing live-peer EOF ordering evidence");
        session.reset();
        validation::Reset();
        auto crashing=NativeSession::Start(Manifest(),argv[1],{{"language","zh-CN"}},3000,{L"--test-mode",L"crash"});
        auto watched=crashing->Process();
        std::jthread observer([watched]{if(WaitForSingleObject(watched,5000)==WAIT_OBJECT_0)validation::RecordEvent(validation::Event::ExitObserved,0,watched);});
        try {crashing->Call("open");throw std::runtime_error("expected crash failure");}catch(const ControlChannelError& e){Require(e.code=="peer_eof","wrong crash error");}
        observer.join();
        records=validation::Snapshot(count,dropped);reader=false;fault=false;terminate=false;
        bool exited=false,request=false;
        for(size_t i=0;i<count;++i){PrintRecord("crashed_peer",records[i]);reader|=records[i].event==validation::Event::ReaderEof;fault|=records[i].event==validation::Event::FaultBefore&&records[i].action==validation::Action::Open&&records[i].request>0;terminate|=records[i].event==validation::Event::TerminateRequested;exited|=records[i].event==validation::Event::ExitObserved&&records[i].processWait==WAIT_OBJECT_0;request|=records[i].event==validation::Event::RequestAttempt&&records[i].action==validation::Action::Open&&records[i].request>0;}
        Require(!dropped&&reader&&fault&&terminate&&exited&&request,"missing crash, request, observed exit or termination decision evidence");
        std::cout<<"PASS live peer EOF retains process; crashed peer EOF records fault/termination decision\n";
        return 0;
    } catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
