#include "data_root.hpp"
#include <aclapi.h>
#include "link_fixtures.hpp"
#include <fstream>
#include <iostream>
#include <map>

using namespace zbox;
namespace fs=std::filesystem;
namespace {
void Require(bool value,const char* message="assertion failed"){if(!value)throw std::runtime_error(message);}
void Write(const fs::path& path,const std::string& data){std::ofstream out(path,std::ios::binary);out<<data;Require(bool(out));}
std::string Read(const fs::path& path){std::ifstream in(path,std::ios::binary);Require(bool(in));return {std::istreambuf_iterator<char>(in),{}};}
struct Fixture {
    fs::path root,local,formal,legacy;
    Fixture(){static unsigned seq=0;root=fs::temp_directory_path()/(L"zbox-data-roots-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(++seq));Require(fs::create_directory(root));local=root/L"Local AppData 中文";fs::create_directory(local);formal=local/L"zBox";legacy=local/L"ZhidaToolsPrototype";Write(root/L"keep","outside data");}
    ~Fixture(){try{if(root.is_absolute()&&root.parent_path()==fs::temp_directory_path()&&root.filename().wstring().starts_with(L"zbox-data-roots-"))fs::remove_all(root);}catch(...){std::cerr<<"fixture retained: "<<root<<'\n';}}
    void Intact(){Require(Read(root/L"keep")=="outside data");Require(!fs::exists(formal/L".install.lock")&&!fs::exists(formal/L"plugins/.transactions"));}
};
using Tree=std::map<fs::path,std::string>;
Tree Snapshot(const fs::path& root){Tree result;for(const auto& entry:fs::recursive_directory_iterator(root))result.emplace(fs::relative(entry.path(),root),entry.is_directory()?"directory":Read(entry.path()));return result;}
template<class F>void Reject(const char* code,F action,DWORD native=0){try{action();}catch(const DataRootError& e){Require(e.code==code,(std::string("expected ")+code+", got "+e.code).c_str());if(native)Require(e.win32Error==native,"native error preserved");return;}throw std::runtime_error(std::string("expected ")+code);}
// Create the fixture with the restriction already in place. Changing an
// existing DACL may return success without changing access in AppContainer.
// Deny directory listing only. Keep access to known child files and cleanup.
struct UnreadableDirectory {
    fs::path path;
    explicit UnreadableDirectory(const fs::path& folder):path(folder){
        auto parent=path.parent_path().wstring();
        PACL inherited{},limited{};
        PSECURITY_DESCRIPTOR original{};
        auto status=GetNamedSecurityInfoW(parent.data(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,
                                          nullptr,nullptr,&inherited,nullptr,&original);
        if(status!=ERROR_SUCCESS)throw std::runtime_error("fixture setup: read parent ACL (Win32 "+std::to_string(status)+")");
        std::unique_ptr<void,decltype(&LocalFree)> releaseParent(original,LocalFree);
        Require(inherited!=nullptr,"fixture setup: missing parent ACL");
        alignas(DWORD) BYTE everyone[SECURITY_MAX_SID_SIZE]{};
        DWORD bytes=sizeof(everyone);
        Check(CreateWellKnownSid(WinWorldSid,nullptr,everyone,&bytes),"fixture setup: world SID");
        EXPLICIT_ACCESSW deny{};
        deny.grfAccessPermissions=FILE_LIST_DIRECTORY;
        deny.grfAccessMode=DENY_ACCESS;
        BuildTrusteeWithSidW(&deny.Trustee,everyone);
        status=SetEntriesInAclW(1,&deny,inherited,&limited);
        if(status!=ERROR_SUCCESS)throw std::runtime_error("fixture setup: build test ACL (Win32 "+std::to_string(status)+")");
        std::unique_ptr<void,decltype(&LocalFree)> releaseLimited(limited,LocalFree);
        SECURITY_DESCRIPTOR descriptor{};
        Check(InitializeSecurityDescriptor(&descriptor,SECURITY_DESCRIPTOR_REVISION),"fixture setup: security descriptor");
        Check(SetSecurityDescriptorDacl(&descriptor,TRUE,limited,FALSE),"fixture setup: deny listing");
        SECURITY_ATTRIBUTES attributes{sizeof(attributes),&descriptor,FALSE};
        Check(CreateDirectoryW(path.c_str(),&attributes),"fixture setup: create restricted directory");
    }
    void Verify() const {
        Handle probe(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                                 OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        const auto error=GetLastError();
        Require(!probe,"fixture setup: directory is still readable");
        if(error!=ERROR_ACCESS_DENIED)
            throw std::runtime_error("fixture setup: expected ERROR_ACCESS_DENIED, got Win32 "+std::to_string(error));
    }
    ~UnreadableDirectory(){
        DeleteFileW((path/L"settings.ini").c_str());
        if(!RemoveDirectoryW(path.c_str()))std::cerr<<"fixture cleanup failed: "<<GetLastError()<<'\n';
    }
};
struct Junction {
    fs::path path;
    Junction(const fs::path& link,const fs::path& target):path(link){test::CreateDirectoryJunction(path,target);}
    ~Junction(){RemoveDirectoryW(path.c_str());}
};
}
int wmain(int argc,wchar_t** argv){
    std::cout<<std::unitbuf;
    if(argc==2&&std::wstring(argv[1])==L"--inspect-local"){
        try{auto p=InspectDataRoot(LocalAppDataDirectory());std::cout<<"formal="<<Utf8(p.formalRoot.wstring())<<"\nformal_exists="<<p.formalExists<<"\nformat_validated=false\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
    }
    const bool accessOnly=argc==2&&std::wstring_view(argv[1])==L"--access";
    if(argc!=1&&!accessOnly)return 2;
    int passed=0,failed=0;
    auto test=[&](const char* name,auto body){try{Fixture f;body(f);f.Intact();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
    test("fresh probe creates no product directories or installer artifacts",[](Fixture& f){auto before=Snapshot(f.root);auto p=InspectDataRoot(f.local);Require(!p.formalExists&&p.formalRoot==f.formal);Require(Snapshot(f.root)==before);});
    test("readable prototype data is left alone",[](Fixture& f){
        fs::create_directory(f.legacy);Write(f.legacy/L"settings.ini","keep old data");
        auto before=Snapshot(f.root);Require(!InspectDataRoot(f.local).formalExists);Require(Snapshot(f.root)==before);
        fs::create_directory(f.formal);before=Snapshot(f.root);Require(InspectDataRoot(f.local).formalExists);Require(Snapshot(f.root)==before);
    });
    test("locked root is an error and preserves the native status",[](Fixture& f){
        fs::create_directory(f.formal);
        Handle lock(CreateFileW(f.formal.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr));
        Require(bool(lock),"fixture setup: open exclusive directory");
        Reject("root_inspection_failed",[&]{InspectDataRoot(f.local);},ERROR_SHARING_VIOLATION);
    });
    test("prototype directory is ignored even if unreadable",[](Fixture& f){
        UnreadableDirectory denied(f.legacy);
        Write(f.legacy/L"settings.ini","keep old data");
        denied.Verify();
        Require(!InspectDataRoot(f.local).formalExists);
        fs::create_directory(f.formal);Require(InspectDataRoot(f.local).formalExists);
        Require(Read(f.legacy/L"settings.ini")=="keep old data"&&!fs::exists(f.formal/L"settings.ini"));
    });
    test("denied root is an error not a missing directory",[](Fixture& f){
        fs::create_directory(f.legacy);
        UnreadableDirectory denied(f.formal);
        denied.Verify();
        Reject("root_inspection_failed",[&]{InspectDataRoot(f.local);},ERROR_ACCESS_DENIED);
    });
    test("formal inspection leaves existing data unchanged",[](Fixture& f){fs::create_directory(f.formal);Write(f.formal/L"unknown.bin","keep");auto before=Snapshot(f.root);Require(InspectDataRoot(f.local).formalExists);Require(Snapshot(f.root)==before);});
    test("root file collision never falls back to legacy",[](Fixture& f){Write(f.formal,"keep file");fs::create_directory(f.legacy);auto before=Snapshot(f.root);Reject("root_object_type",[&]{InspectDataRoot(f.local);});Require(Snapshot(f.root)==before);});
    test("missing LocalAppData is not created",[](Fixture& f){auto missing=f.root/L"missing";Reject("root_inspection_failed",[&]{InspectDataRoot(missing);});Require(!fs::exists(missing));});
    test("relative or noncanonical paths rejected",[](Fixture& f){Reject("invalid_local_app_data",[]{InspectDataRoot(L"relative");});Reject("invalid_local_app_data",[&]{InspectDataRoot(f.local/L".."/L"other");});Reject("invalid_local_app_data",[&]{InspectDataRoot(f.local/L"name.");});Reject("invalid_local_app_data",[&]{InspectDataRoot(f.local/L"file:stream");});});
    test("repeated probe closes handles without creating locks",[](Fixture& f){fs::create_directory(f.legacy);Write(f.legacy/L"settings.ini","keep");for(int i=0;i<3;++i)InspectDataRoot(f.local);DWORD before=0,after=0;GetProcessHandleCount(GetCurrentProcess(),&before);auto began=GetTickCount64();for(int i=0;i<30;++i)InspectDataRoot(f.local);GetProcessHandleCount(GetCurrentProcess(),&after);std::cout<<"ROOT_PROBES count=30 handles_before="<<before<<" handles_after="<<after<<" elapsed_ms="<<GetTickCount64()-began<<'\n';Require(before==after);});
    if(!accessOnly){
        test("root junction rejected without following target",[](Fixture& f){Junction link(f.formal,f.root);Reject("unsafe_root_object",[&]{InspectDataRoot(f.local);});});
        test("ancestor junction rejected",[](Fixture& f){auto alias=f.root/L"alias";Junction link(alias,f.local);Reject("unsafe_root_object",[&]{InspectDataRoot(alias);});});
    }
    std::cout<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}
