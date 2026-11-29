#pragma once
#include "../src/plugin_channel.hpp"
#include "../src/ipc.hpp"
#include "web_handle_fixture_resources.hpp"
#include <array>
#include <mutex>

// Test-only bounded broker. Only one receiver per pipe; never used by product.
namespace web_broker_fixture {
inline zbox::ControlMessage ReadOne(HANDLE pipe,HANDLE cancel=nullptr,DWORD timeout=10000){
    zbox::ControlMessageDecoder decoder;std::array<char,8192> bytes{};auto deadline=timeout==INFINITE?UINT64_MAX:GetTickCount64()+timeout;
    for(;;){auto n=zbox::ControlTransfer(pipe,bytes.data(),static_cast<DWORD>(bytes.size()),false,deadline,cancel);auto list=decoder.Append({bytes.data(),n});if(!list.empty()){if(list.size()!=1)throw std::runtime_error("unexpected_messages");return list.front();}}
}
inline void Send(HANDLE pipe,const zbox::ControlMessage& m,HANDLE cancel=nullptr){zbox::SendControl(pipe,m,GetTickCount64()+10000,cancel);}
inline std::map<std::string,std::string> Identity(HANDLE file){BY_HANDLE_FILE_INFORMATION i{};zbox::Check(GetFileInformationByHandle(file,&i),"file id");return {{"volume",std::to_string(i.dwVolumeSerialNumber)},{"high",std::to_string(i.nFileIndexHigh)},{"low",std::to_string(i.nFileIndexLow)}};}
class Client {
    zbox::Handle pipe_,cancel_;
    std::mutex serial_;
    uint64_t next_=0;
public:
    explicit Client(zbox::Handle pipe):pipe_(std::move(pipe)),cancel_(CreateEventW(nullptr,TRUE,FALSE,nullptr)){if(!cancel_)throw std::runtime_error("cancel_event");}
    void Cancel(){SetEvent(cancel_.get());}
    void Close(){pipe_.reset();}
    std::vector<BYTE> Fetch(const std::wstring& name){
        std::lock_guard lock(serial_);auto id=std::to_string(++next_);
        Send(pipe_.get(),{1,id,"resource.open",{{"name",zbox::Utf8(name)}}},cancel_.get());
        auto response=ReadOne(pipe_.get(),cancel_.get(),45000);
        if(response.id!=id||response.action!="resource.handle"||response.values.size()!=4)throw std::runtime_error("bad_response");
        auto values=response.values;auto raw=static_cast<uintptr_t>(std::stoull(values.at("handle")));values.erase("handle");
        zbox::Handle file(reinterpret_cast<HANDLE>(raw));BY_HANDLE_FILE_INFORMATION info{};
        if(!file||GetFileType(file.get())!=FILE_TYPE_DISK||!GetFileInformationByHandle(file.get(),&info)||Identity(file.get())!=values||info.nFileSizeHigh||info.nFileSizeLow>1024*1024)throw std::runtime_error("invalid_resource_handle");
        LARGE_INTEGER zero{};zbox::Check(SetFilePointerEx(file.get(),zero,nullptr,FILE_BEGIN),"resource seek");std::vector<BYTE> data(info.nFileSizeLow);DWORD n=0;
        zbox::Check(ReadFile(file.get(),data.data(),static_cast<DWORD>(data.size()),&n,nullptr),"resource read");if(n!=data.size())throw std::runtime_error("short_resource");return data;
    }
};
}
