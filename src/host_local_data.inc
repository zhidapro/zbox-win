// Local package data excludes executables, grants, shortcuts and host usage records.
namespace localData {
namespace fs=std::filesystem;
[[noreturn]] void Fail(){throw std::runtime_error("local_data_unavailable");}
fs::path BusinessPath(const fs::path& root,const std::string& id){
    const auto relative=ValidatePluginRelativePath(id,"business.id");
    if(relative.has_parent_path()||id.starts_with("official.")||id.starts_with("dev."))Fail();
    return root/L"business"/relative;
}
bool Present(const fs::path& path){
    if(GetFileAttributesW(IoPath(path).c_str())!=INVALID_FILE_ATTRIBUTES)return true;
    auto error=GetLastError();
    if(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND)return false;
    Fail();
}
Handle Open(const fs::path& path,bool directory){
    Handle file(CreateFileW(IoPath(path).c_str(),directory?FILE_READ_ATTRIBUTES:GENERIC_READ,FILE_SHARE_READ,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if(!file||!GetFileInformationByHandle(file.get(),&info)||
       (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||
       bool(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=directory||(!directory&&info.nNumberOfLinks!=1))Fail();
    return file;
}
std::vector<Handle> Pin(const fs::path& folder){
    if(!folder.is_absolute()||folder.root_name().native().size()!=2||folder!=folder.lexically_normal())Fail();
    std::vector<Handle> locks;
    auto parent=folder.root_path();
    for(const auto& part:folder.relative_path()){
        parent/=part;
        locks.push_back(Open(parent,true));
    }
    return locks;
}
struct LocalDataFiles {
    std::vector<Handle> locks;
    std::vector<fs::path> files;
    uint64_t bytes=0;

    void Visit(const fs::path& base,const fs::path& relative,unsigned depth){
        if(depth>64||locks.size()>=8192)Fail();
        const auto path=base/relative;
        const auto attrs=GetFileAttributesW(IoPath(path).c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))Fail();
        if(attrs&FILE_ATTRIBUTE_DIRECTORY){
            if(!depth&&relative!=L"web-storage")Fail();
            locks.push_back(Open(path,true));
            for(const auto& entry:fs::directory_iterator(IoPath(path))){
                auto name=entry.path().filename();
                if(name!=ValidatePluginRelativePath(Utf8(name.wstring()),"storage.file"))Fail();
                Visit(base,relative/name,depth+1);
            }
        }else{
            locks.push_back(Open(path,false));
            LARGE_INTEGER length{};
            if(!GetFileSizeEx(locks.back().get(),&length)||length.QuadPart<0||length.QuadPart>33554432)Fail();
            bytes+=static_cast<uint64_t>(length.QuadPart);
            if(bytes>64*1024*1024)Fail();
            files.push_back(relative);
        }
    }
    LocalDataFiles(const fs::path& root,const std::string& id){
        auto base=BusinessPath(root,id);
        locks=Pin(root);
        if(!Present(root/L"business"))return;
        locks.push_back(Open(root/L"business",true));
        if(!Present(base))return;
        locks.push_back(Open(base,true));
        for(auto name:{L"settings.json",L"web-storage"})
            if(Present(base/name))Visit(base,name,0);
    }
};
uint64_t LocalWebDataSize(const fs::path& root,const std::string& id){
    LocalDataFiles data(root,id);
    return data.files.empty()?0:std::max<uint64_t>(1,data.bytes);
}
void BackupLocalWebData(const fs::path& root,const std::string& id,const fs::path& destination){
    LocalDataFiles data(root,id);
    const auto base=BusinessPath(root,id);
    auto pins=Pin(destination.parent_path());
    for(auto folder=destination.parent_path();folder!=folder.root_path();folder=folder.parent_path()){
        if(fs::equivalent(IoPath(root),IoPath(folder)))Fail();
    }
    if(data.files.empty()||!CreateDirectoryW(IoPath(destination).c_str(),nullptr))Fail();
    pins.push_back(Open(destination,true));
    std::set<fs::path> created;
    for(auto& relative:data.files){
        auto folder=destination;
        for(const auto& component:relative.parent_path()){
            folder/=component;
            if(!created.insert(folder).second)continue;
            if(!CreateDirectoryW(IoPath(folder).c_str(),nullptr))Fail();
            pins.push_back(Open(folder,true));
        }
        if(!CopyFileW(IoPath(base/relative).c_str(),IoPath(destination/relative).c_str(),TRUE))Fail();
    }
}
void Clear(const fs::path& root,const std::string& id){
    auto parents=Pin(BusinessPath(root,id));
    ClearLightAppManagedFiles(root,id,{"settings.json","web-storage"});
}
}
