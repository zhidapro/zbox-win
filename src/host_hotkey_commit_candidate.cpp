#include "host_hotkey_commit_candidate.hpp"
#include "io_path.hpp"
#include <set>
#include <stdexcept>

namespace zbox::hotkeys::commit_candidate {
namespace {
Handle Pin(const std::filesystem::path& path,bool directory){
    Handle handle(CreateFileW(IoPath(path).c_str(),directory?FILE_READ_ATTRIBUTES:GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));
    if(!handle)throw std::runtime_error("snapshot_open_failed");BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(handle.get(),&info)||bool(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=directory||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||(!directory&&info.nNumberOfLinks!=1))throw std::runtime_error("snapshot_unsafe_path");return handle;
}
thread_local std::set<std::wstring> heldNames;
}
class Gate {
    std::vector<Handle> pins_;Handle mutex_;std::wstring name_;bool held_=false;
public:
    explicit Gate(const std::filesystem::path& root){
        if(!root.is_absolute()||root!=root.lexically_normal()||root.root_name().native().size()!=2)throw std::runtime_error("invalid_snapshot_root");
        auto current=root.root_path();pins_.push_back(Pin(current,true));
        for(const auto& part:root.relative_path()){auto name=part.native();if(name.empty()||name.back()==L'.'||name.back()==L' '||name.find(L':')!=name.npos)throw std::runtime_error("invalid_snapshot_root");current/=part;pins_.push_back(Pin(current,true));}
        FILE_ID_INFO identity{};if(!GetFileInformationByHandleEx(pins_.back().get(),FileIdInfo,&identity,sizeof(identity)))throw std::runtime_error("snapshot_identity_unavailable");
        constexpr wchar_t hex[]=L"0123456789abcdef";name_=L"Local\\zBox-test-pref-gate-"+std::to_wstring(identity.VolumeSerialNumber)+L"-";
        for(auto byte:identity.FileId.Identifier){name_+=hex[byte>>4];name_+=hex[byte&15];}
        if(heldNames.contains(name_))throw std::runtime_error("snapshot_gate_reentrant");
        mutex_=Handle(CreateMutexW(nullptr,FALSE,name_.c_str()));if(!mutex_)throw std::runtime_error("snapshot_gate_unavailable");
        auto wait=WaitForSingleObject(mutex_.get(),0);if(wait==WAIT_ABANDONED){ReleaseMutex(mutex_.get());throw std::runtime_error("snapshot_gate_abandoned");}if(wait!=WAIT_OBJECT_0)throw std::runtime_error("snapshot_gate_busy");
        try{heldNames.insert(name_);held_=true;}catch(...){ReleaseMutex(mutex_.get());throw;}
    }
    ~Gate(){if(held_){heldNames.erase(name_);ReleaseMutex(mutex_.get());}}
};
Snapshot::Snapshot(std::unique_ptr<Gate> gate,Handle file,HostPreferences preferences):gate_(std::move(gate)),file_(std::move(file)),preferences_(std::move(preferences)){}
Snapshot::~Snapshot()=default;
SaveResult Save(const std::filesystem::path& root,const HostPreferences& before,const HostPreferences& desired)noexcept{
    try{
        Gate gate(root);auto file=Pin(root/L"preferences.json",false);auto actual=ReadHostPreferences(root);
        if(EncodeHostPreferences(actual)!=EncodeHostPreferences(before))throw std::runtime_error("snapshot_changed_concurrently");
        file.reset();SaveHostPreferences(root,desired);return {SaveState::Committed,{}};
    }catch(...){return {SaveState::Unknown,std::current_exception()};}
}
std::unique_ptr<Snapshot> Snapshot::Acquire(const std::filesystem::path& root,const HostPreferences& before,const HostPreferences& desired){
    auto gate=std::make_unique<Gate>(root);auto file=Pin(root/L"preferences.json",false);auto actual=ReadHostPreferences(root);auto bytes=EncodeHostPreferences(actual);
    if(bytes!=EncodeHostPreferences(before)&&bytes!=EncodeHostPreferences(desired))throw std::runtime_error("snapshot_changed_concurrently");
    return std::unique_ptr<Snapshot>(new Snapshot(std::move(gate),std::move(file),std::move(actual)));
}
std::unique_ptr<Snapshot> Snapshot::AcquireForReload(const std::filesystem::path& root){
    auto gate=std::make_unique<Gate>(root);auto file=Pin(root/L"preferences.json",false);auto actual=ReadHostPreferences(root);
    return std::unique_ptr<Snapshot>(new Snapshot(std::move(gate),std::move(file),std::move(actual)));
}
}
