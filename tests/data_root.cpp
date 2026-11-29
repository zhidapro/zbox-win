#include "data_root.hpp"
#include <aclapi.h>
#include <winioctl.h>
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
struct DenyRead {
    Handle file;PSECURITY_DESCRIPTOR descriptor{};PACL previous{};ACL empty{};bool protectedDacl=false;
    explicit DenyRead(const fs::path& path):file(CreateFileW(path.c_str(),READ_CONTROL|WRITE_DAC,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr)){
        Require(bool(file));Require(GetSecurityInfo(file.get(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION,nullptr,nullptr,&previous,nullptr,&descriptor)==ERROR_SUCCESS);SECURITY_DESCRIPTOR_CONTROL control{};DWORD revision{};Require(GetSecurityDescriptorControl(descriptor,&control,&revision));protectedDacl=(control&SE_DACL_PROTECTED)!=0;
        Require(InitializeAcl(&empty,sizeof(empty),ACL_REVISION));Require(SetSecurityInfo(file.get(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,nullptr,nullptr,&empty,nullptr)==ERROR_SUCCESS);
    }
    ~DenyRead(){if(descriptor){auto status=SetSecurityInfo(file.get(),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION|(protectedDacl?PROTECTED_DACL_SECURITY_INFORMATION:UNPROTECTED_DACL_SECURITY_INFORMATION),nullptr,nullptr,previous,nullptr);if(status!=ERROR_SUCCESS)std::cerr<<"fixture ACL restoration failed: "<<status<<'\n';LocalFree(descriptor);}}
};
struct Junction {
    fs::path path;
    Junction(const fs::path& link,const fs::path& target):path(link){fs::create_directory(path);Handle file(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));Require(bool(file));struct Buffer{DWORD tag;WORD length,reserved,subOffset,subLength,printOffset,printLength;wchar_t text[2048];} data{};auto sub=L"\\??\\"+target.wstring(),print=target.wstring();Require(sub.size()+print.size()+2<2048);data.tag=IO_REPARSE_TAG_MOUNT_POINT;data.subLength=static_cast<WORD>(sub.size()*2);data.printOffset=data.subLength+2;data.printLength=static_cast<WORD>(print.size()*2);std::copy(sub.begin(),sub.end(),data.text);std::copy(print.begin(),print.end(),data.text+sub.size()+1);data.length=static_cast<WORD>(8+data.subLength+2+data.printLength+2);DWORD returned=0;Require(DeviceIoControl(file.get(),FSCTL_SET_REPARSE_POINT,&data,data.length+8,nullptr,0,&returned,nullptr)!=0);}
    ~Junction(){RemoveDirectoryW(path.c_str());}
};
}
int wmain(int argc,wchar_t** argv){
    std::cout<<std::unitbuf;
    if(argc==2&&std::wstring(argv[1])==L"--inspect-local"){
        try{auto p=InspectDataRoot(LocalAppDataDirectory());std::cout<<"formal="<<Utf8(p.formalRoot.wstring())<<"\nformal_exists="<<p.formalExists<<"\nformat_validated=false\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
    }
    if(argc!=1)return 2;int passed=0,failed=0;
    auto test=[&](const char* name,auto body){try{Fixture f;body(f);f.Intact();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
    test("fresh probe creates no product directories or installer artifacts",[](Fixture& f){auto before=Snapshot(f.root);auto p=InspectDataRoot(f.local);Require(!p.formalExists&&p.formalRoot==f.formal);Require(Snapshot(f.root)==before);});
    test("prototype directory is ignored even if unreadable",[](Fixture& f){fs::create_directory(f.legacy);Write(f.legacy/L"settings.ini","keep old data");{DenyRead deny(f.legacy);Require(!InspectDataRoot(f.local).formalExists);fs::create_directory(f.formal);Require(InspectDataRoot(f.local).formalExists);}Require(Read(f.legacy/L"settings.ini")=="keep old data"&&!fs::exists(f.formal/L"settings.ini"));});
    test("formal inspection leaves existing data unchanged",[](Fixture& f){fs::create_directory(f.formal);Write(f.formal/L"unknown.bin","keep");auto before=Snapshot(f.root);Require(InspectDataRoot(f.local).formalExists);Require(Snapshot(f.root)==before);});
    test("root file collision never falls back to legacy",[](Fixture& f){Write(f.formal,"keep file");fs::create_directory(f.legacy);auto before=Snapshot(f.root);Reject("root_object_type",[&]{InspectDataRoot(f.local);});Require(Snapshot(f.root)==before);});
    test("root junction rejected without following target",[](Fixture& f){Junction link(f.formal,f.root);Reject("unsafe_root_object",[&]{InspectDataRoot(f.local);});});
    test("ancestor junction rejected",[](Fixture& f){auto alias=f.root/L"alias";Junction link(alias,f.local);Reject("unsafe_root_object",[&]{InspectDataRoot(alias);});});
    test("denied root is an error not a missing directory",[](Fixture& f){fs::create_directory(f.formal);fs::create_directory(f.legacy);DenyRead deny(f.formal);Reject("root_inspection_failed",[&]{InspectDataRoot(f.local);},ERROR_ACCESS_DENIED);});
    test("missing LocalAppData is not created",[](Fixture& f){auto missing=f.root/L"missing";Reject("root_inspection_failed",[&]{InspectDataRoot(missing);});Require(!fs::exists(missing));});
    test("relative or noncanonical paths rejected",[](Fixture& f){Reject("invalid_local_app_data",[]{InspectDataRoot(L"relative");});Reject("invalid_local_app_data",[&]{InspectDataRoot(f.local/L".."/L"other");});Reject("invalid_local_app_data",[&]{InspectDataRoot(f.local/L"name.");});Reject("invalid_local_app_data",[&]{InspectDataRoot(f.local/L"file:stream");});});
    test("repeated probe closes handles without creating locks",[](Fixture& f){fs::create_directory(f.legacy);Write(f.legacy/L"settings.ini","keep");for(int i=0;i<3;++i)InspectDataRoot(f.local);DWORD before=0,after=0;GetProcessHandleCount(GetCurrentProcess(),&before);auto began=GetTickCount64();for(int i=0;i<30;++i)InspectDataRoot(f.local);GetProcessHandleCount(GetCurrentProcess(),&after);std::cout<<"ROOT_PROBES count=30 handles_before="<<before<<" handles_after="<<after<<" elapsed_ms="<<GetTickCount64()-began<<'\n';Require(before==after);});
    std::cout<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}
