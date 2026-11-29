#include "formal_root.hpp"
#include "data_root.hpp"
#include "io_path.hpp"
#include "host_preferences.hpp"
#include "plugin_install.hpp"
#include <aclapi.h>
#include <winioctl.h>
#include <fstream>
#include <iostream>

using namespace zbox;
namespace fs=std::filesystem;
namespace {
void Require(bool ok,const char* why="assertion failed"){if(!ok)throw std::runtime_error(why);}
void Write(const fs::path& path,const std::string& data){std::ofstream out(path,std::ios::binary);out.write(data.data(),data.size());Require(bool(out),"fixture write");}
std::string Read(const fs::path& path){std::ifstream in(path,std::ios::binary);Require(bool(in),"fixture read");return {std::istreambuf_iterator<char>(in),{}};}
struct Fixture{
    fs::path root,local,legacy,staging;std::string settings="[settings]\r\npinInstalled=0\r\nswitchInstalled=0\r\n";
    Fixture(){static unsigned seq=0;root=fs::temp_directory_path()/(L"zbox-formal-root-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(++seq));Require(fs::create_directory(root));local=root/L"local";legacy=local/L"ZhidaToolsPrototype";staging=root/L"staging";fs::create_directories(legacy/L"nested/空目录");fs::create_directory(staging);Write(legacy/L"settings.ini",settings);Write(legacy/L"nested/blob.bin",std::string("data\0bytes",10));Write(root/L"outside","user sentinel");}
    ~Fixture(){
#ifdef ZBOX_FORMAL_ROOT_TESTING
        SetFormalRootTestHook({});
#endif
        try{if(root.is_absolute()&&root.parent_path()==fs::temp_directory_path()&&root.filename().wstring().starts_with(L"zbox-formal-root-"))fs::remove_all(root);}catch(...){std::cerr<<"fixture retained: "<<root<<'\n';}}
    void Intact(){Require(Read(root/L"outside")=="user sentinel");Require(Read(legacy/L"nested/blob.bin")==std::string("data\0bytes",10));}
};
fs::path FixtureExtended(fs::path path){return fs::path(L"\\\\?\\"+path.make_preferred().wstring());}
struct LongFixture{
    fs::path root,local,staging;
    explicit LongFixture(const Fixture& fixture):root(fixture.root/std::wstring(150,L'a')),local(root/L"local"),staging(root/L"staging"){
        fs::create_directories(FixtureExtended(local/L"ZhidaToolsPrototype"));
        fs::create_directory(FixtureExtended(staging));
        Write(FixtureExtended(local/L"ZhidaToolsPrototype/settings.ini"),"[settings]\n");
    }
    ~LongFixture(){std::error_code error;fs::remove_all(FixtureExtended(root),error);if(error)std::cerr<<"long fixture retained: "<<error.value()<<'\n';}
};
template<class F>fs::path Reject(const char* code,F action){try{action();}catch(const FormalRootError& e){Require(e.code==code,(std::string("expected ")+code+", got "+e.code).c_str());return e.residualRoot;}throw std::runtime_error(std::string("expected ")+code);}
struct Junction{fs::path path;Junction(fs::path link,const fs::path& target):path(std::move(link)){fs::create_directory(path);Handle file(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));Require(bool(file));struct Buffer{DWORD tag;WORD length,reserved,subOffset,subLength,printOffset,printLength;wchar_t text[2048];} data{};auto sub=L"\\??\\"+target.wstring(),print=target.wstring();Require(sub.size()+print.size()+2<2048);data.tag=IO_REPARSE_TAG_MOUNT_POINT;data.subLength=static_cast<WORD>(sub.size()*2);data.printOffset=data.subLength+2;data.printLength=static_cast<WORD>(print.size()*2);std::copy(sub.begin(),sub.end(),data.text);std::copy(print.begin(),print.end(),data.text+sub.size()+1);data.length=static_cast<WORD>(8+data.subLength+2+data.printLength+2);DWORD returned=0;Require(DeviceIoControl(file.get(),FSCTL_SET_REPARSE_POINT,&data,data.length+8,nullptr,0,&returned,nullptr)!=0);}~Junction(){RemoveDirectoryW(path.c_str());}};
const HostCompatibility host{"0.1.0","windows-x86_64",1};
fs::path InitializeFixture(const HostInstanceGuard& guard,const fs::path& local,const fs::path& staging,const fs::path& fixtures){
    std::vector<PreparedPlugin> packages;
    std::vector<std::reference_wrapper<const PreparedPlugin>> refs;
    for(auto id:{"official.screenshot","official.pin","official.capture-pin"})packages.push_back(PreparePluginPackage(fixtures/(std::string(id)+".zip"),staging,host,PackageSource::Bundled));
    for(const auto& package:packages)refs.push_back(std::cref(package));
    return InitializeFormalRoot(guard,local,staging,host,refs);
}
#ifdef ZBOX_FORMAL_ROOT_TESTING
void BootstrapCrash(const fs::path& root,const wchar_t* point,const fs::path& fixtures){wchar_t exe[32768]{};Require(GetModuleFileNameW(nullptr,exe,32768));auto command=std::wstring(L"\"")+exe+L"\" --bootstrap-crash \""+root.wstring()+L"\" "+point+L" \""+fixtures.wstring()+L"\"";STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};Require(CreateProcessW(exe,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process));Handle child(process.hProcess),thread(process.hThread);Require(WaitForSingleObject(child.get(),30000)==WAIT_OBJECT_0);DWORD code=0;Require(GetExitCodeProcess(child.get(),&code)&&code==73);}
#endif
}
int wmain(int argc,wchar_t** argv){
#ifdef ZBOX_FORMAL_ROOT_TESTING
    if(argc==5&&std::wstring(argv[1])==L"--bootstrap-crash"){try{HostInstanceGuard guard;auto root=fs::path(argv[2]);auto point=fs::path(argv[3]).string();SetFormalRootTestHook([&](const char* at,const fs::path&){if(point==at)ExitProcess(73);});InitializeFixture(guard,root/L"local",root/L"staging",argv[4]);return 74;}catch(...){return 75;}}
#endif
    if(argc!=2)return 2;auto fixtures=fs::path(argv[1]);
    std::cout<<std::unitbuf;int passed=0,failed=0;
    auto test=[&](const char* name,auto action){try{Fixture f;action(f);f.Intact();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
    test("long I/O paths preserve ambiguous Windows names",[](Fixture& f){auto base=f.root/std::wstring(180,L'a');auto safe=base/L"safe"/std::wstring(80,L'b');Require(IoPath(safe).native().starts_with(L"\\\\?\\"));for(auto name:{L"CON",L"NUL .txt",L"trailing.",L"trailing ",L"stream:name",L".."}){auto path=base/name/std::wstring(80,L'b');Require(!IoPath(path).native().starts_with(L"\\\\?\\"));}});
    test("long root ancestor junction is rejected without touching outside",[](Fixture& f){LongFixture longFixture(f);auto alias=longFixture.root/L"alias";Junction link(FixtureExtended(alias),f.staging);try{InspectDataRoot(alias);throw std::runtime_error("ancestor junction accepted");}catch(const DataRootError& e){Require(e.code=="unsafe_root_object");}Require(fs::is_empty(f.staging));});
    test("long root fresh install and preferences round trip",[&](Fixture& f){LongFixture longFixture(f);auto local=longFixture.root/L"fresh";fs::create_directory(FixtureExtended(local));std::vector<std::unique_ptr<PreparedPlugin>> owners;std::vector<std::reference_wrapper<const PreparedPlugin>> payloads;for(auto id:{"official.screenshot","official.pin","official.capture-pin"}){owners.push_back(std::make_unique<PreparedPlugin>(PreparePluginPackage(fixtures/(std::string(id)+".zip"),longFixture.staging,host,PackageSource::Bundled)));payloads.push_back(std::cref(*owners.back()));}HostInstanceGuard guard;auto root=InitializeFormalRoot(guard,local,longFixture.staging,host,payloads);Require(HasInitializedFormalRoot(local));for(auto id:{"official.screenshot","official.pin","official.capture-pin"}){auto state=PluginInstaller::Read(root,id);Require(state&&state->installed&&state->enabled);Require(PluginInstaller::Describe(root,id,host).id==id);}Require(PluginInstaller::InstalledIDs(root).size()==3);Require(!PluginInstaller::SetEnabled(root,"official.pin",false).enabled);auto prefs=ReadHostPreferences(root);prefs.language="en";SaveHostPreferences(root,prefs);Require(ReadHostPreferences(root).language=="en");LightAppData data;data.opens=9;SaveLightAppData(root,"official.pin",data);Require(ReadLightAppData(root,"official.pin").opens==9);});
    test("formal initialization never overwrites an existing root",[](Fixture& f){HostInstanceGuard guard;fs::create_directory(f.local/L"zBox");Write(f.local/L"zBox/keep","existing");Reject("formal_root_exists",[&]{InitializeFormalRoot(guard,f.local,f.staging,host,{});});Require(Read(f.local/L"zBox/keep")=="existing"&&!HasInitializedFormalRoot(f.local));});
    test("formal marker cannot be transplanted to another root identity",[&](Fixture& f){HostInstanceGuard guard;auto root=InitializeFixture(guard,f.local,f.staging,fixtures);auto marker=Read(root/L"initialization.json"),prefs=Read(root/L"preferences.json");fs::rename(root,f.root/L"saved-formal");fs::create_directory(root);Write(root/L"initialization.json",marker);Write(root/L"preferences.json",prefs);Reject("invalid_formal_marker",[&]{HasInitializedFormalRoot(f.local);});Require(Read(f.root/L"saved-formal/preferences.json")==prefs);});
    test("fresh initialization installs all validated bundles enabled",[&](Fixture& f){auto local=f.root/L"fresh";fs::create_directory(local);std::vector<std::unique_ptr<PreparedPlugin>> owners;std::vector<std::reference_wrapper<const PreparedPlugin>> payloads;for(auto id:{"official.screenshot","official.pin","official.capture-pin"}){owners.push_back(std::make_unique<PreparedPlugin>(PreparePluginPackage(fixtures/(std::string(id)+".zip"),f.staging,host,PackageSource::Bundled)));payloads.push_back(std::cref(*owners.back()));}HostInstanceGuard guard;auto root=InitializeFormalRoot(guard,local,f.staging,host,payloads);Require(HasInitializedFormalRoot(local)&&!fs::exists(root/L"legacy"));for(auto id:{"official.screenshot","official.pin","official.capture-pin"}){auto state=PluginInstaller::Read(root,id);Require(state&&state->installed&&state->enabled);}Require(fs::is_empty(root/L"business"));});
    test("fresh missing payload leaves only isolated candidate",[](Fixture& f){auto local=f.root/L"fresh";fs::create_directory(local);HostInstanceGuard guard;auto residual=Reject("initialization_payload_unavailable",[&]{InitializeFormalRoot(guard,local,f.staging,host,{});});Require(!residual.empty()&&fs::exists(residual)&&!HasInitializedFormalRoot(local));});
    test("initialization ignores prototype settings and keeps its files intact",[&](Fixture& f){Write(f.legacy/L"settings.ini","[settings]\nbackground=0\npinInstalled=1\npinEnabled=1\n");HostInstanceGuard guard;auto root=InitializeFixture(guard,f.local,f.staging,fixtures);Require(root==f.local/L"zBox"&&HasInitializedFormalRoot(f.local));Require(!fs::exists(root/L"legacy")&&!fs::exists(root/L"settings.ini")&&!fs::exists(root/L"preparation.json"));Require(ReadHostPreferences(root).background&&ReadHostPreferences(root).menuBar);auto pin=PluginInstaller::Read(root,"official.pin");Require(pin&&pin->installed&&pin->enabled);Require(Read(f.legacy/L"settings.ini")=="[settings]\nbackground=0\npinInstalled=1\npinEnabled=1\n");});
    test("single instance guard releases the mutex",[](Fixture&){
        {
            HostInstanceGuard guard;
            bool duplicate=false;
            try{HostInstanceGuard other;}catch(const HostAlreadyRunning&){duplicate=true;}
            Require(duplicate,"second host must report an existing instance");
        }
        HostInstanceGuard guard;
    });
    test("staging inside the data parent is refused",[](Fixture& f){HostInstanceGuard guard;auto stage=f.local/L"staging";fs::create_directory(stage);Reject("staging_inside_data_root",[&]{InitializeFormalRoot(guard,f.local,stage,host,{});});Require(fs::is_empty(stage));});
    test("staging junction cannot redirect writes",[](Fixture& f){HostInstanceGuard guard;Junction link(f.root/L"stage-alias",f.staging);Reject("unsupported_object",[&]{InitializeFormalRoot(guard,f.local,f.root/L"stage-alias",host,{});});Require(fs::is_empty(f.staging));});
#ifdef ZBOX_FORMAL_ROOT_TESTING
    for(auto point:{L"formal_prepared",L"formal_before_commit",L"formal_committed"})test("formal initialization process crash preserves a complete old or new state",[&](Fixture& f){BootstrapCrash(f.root,point,fixtures);bool committed=std::wstring(point)==L"formal_committed";Require(HasInitializedFormalRoot(f.local)==committed&&Read(f.legacy/L"settings.ini")==f.settings);if(!committed){auto before=std::distance(fs::directory_iterator(f.staging),fs::directory_iterator{});HostInstanceGuard guard;InitializeFixture(guard,f.local,f.staging,fixtures);Require(HasInitializedFormalRoot(f.local)&&before==std::distance(fs::directory_iterator(f.staging),fs::directory_iterator{}));}});
    test("formal metadata tampering before commit is retained and rejected",[&](Fixture& f){HostInstanceGuard guard;SetFormalRootTestHook([](const char* at,const fs::path& path){if(std::string(at)=="formal_prepared")Write(path/L"preferences.json","{}");});auto residual=Reject("formal_metadata_changed",[&]{InitializeFixture(guard,f.local,f.staging,fixtures);});Require(!HasInitializedFormalRoot(f.local)&&Read(residual/L"preferences.json")=="{}");});
    test("new formal target appearing at commit is preserved",[&](Fixture& f){HostInstanceGuard guard;SetFormalRootTestHook([&](const char* at,const fs::path&){if(std::string(at)=="formal_before_commit")Write(f.local/L"zBox","concurrent target");});auto residual=Reject("formal_root_exists",[&]{InitializeFixture(guard,f.local,f.staging,fixtures);});Require(Read(f.local/L"zBox")=="concurrent target"&&fs::exists(residual));});
#endif
    std::cout<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}
