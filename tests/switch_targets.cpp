#include "../src/switch_targets.hpp"
#include <fstream>
#include <objbase.h>
#include <iostream>
#include <stdexcept>
using namespace zbox;using namespace zbox::appswitch;
void Require(bool value){if(!value)throw std::runtime_error("switch targets check failed");}
template<class F> void Reject(F f){bool rejected=false;try{f();}catch(...){rejected=true;}Require(rejected);}
int wmain(int argc,wchar_t** argv){try{
    Require(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));struct Com{~Com(){CoUninitialize();}} com;
    // Optional installed-app regression: compare an AppsFolder entry with its EXE/LNK.
    if(argc==3){auto shell=ResolveSelection(argv[1]),file=ResolveSelection(argv[2]);Require(SameTarget(shell,file));Require(DecodeTargets(EncodeTargets({shell}))[0]==shell);}
    Item item{NewTargetID(),"C:\\Apps\\测试.exe","测试应用",static_cast<uint16_t>(0x650)};
    std::vector<Item> list{item};Require(DecodeTargets(EncodeTargets(list))==list);
    auto added=list;auto unbound=item;unbound.id=NewTargetID();unbound.path="C:\\Apps\\new.exe";unbound.shortcut=0;added.push_back(unbound);
    Require(!RequiresShortcutUpdate(list,added,true)); // Adding an unbound app does not register any key.
    auto metadata=list;metadata[0].name="Renamed";metadata[0].path="C:\\Apps\\renamed.exe";Require(!RequiresShortcutUpdate(list,metadata,true));
    std::reverse(added.begin(),added.end());Require(!RequiresShortcutUpdate(list,added,true));
    added[0].shortcut=0x651;Require(RequiresShortcutUpdate(list,added,true));Require(!RequiresShortcutUpdate(list,added,false));
    auto cleared=list;cleared[0].shortcut=0;Require(RequiresShortcutUpdate(list,cleared,true));Require(RequiresShortcutUpdate(list,{},true));
    auto duplicate=list;duplicate.push_back(item);Reject([&]{EncodeTargets(duplicate);});
    auto invalid=list;invalid[0].path="relative.exe";Reject([&]{EncodeTargets(invalid);});
    invalid=list;invalid[0].shortcut='A';Reject([&]{EncodeTargets(invalid);});
    Reject([&]{DecodeTargets("{\"schemaVersion\":1,\"schemaVersion\":1,\"targets\":[]}");});
    Reject([&]{DecodeTargets("{\"schemaVersion\":1,\"targets\":[],\"unknown\":true}");});
    Reject([&]{DecodeTargets("{\"schemaVersion\":1,\"targets\":[null]}");});
    Reject([&]{DecodeTargets(std::string(65537,' '));});
    auto root=std::filesystem::temp_directory_path()/Wide("zbox-switch-targets-"+NewTargetID());std::filesystem::create_directory(root);
    auto executable=root/L"app.exe";{std::ofstream out(executable);out<<"fixture";}
    auto original=ResolveSelection(executable.wstring());Require(!original.identity.empty());
    auto moved=root/L"renamed.exe";std::filesystem::rename(executable,moved);auto relocated=ResolveSelection(moved.wstring());Require(SameTarget(original,relocated));std::filesystem::remove(moved);
    auto badUtf=list;badUtf[0].name=std::string(1,static_cast<char>(0xff));Reject([&]{EncodeTargets(badUtf);});
    Require(ReadTargets(root).empty());SaveTargets(root,{},list);Require(ReadTargets(root)==list);
    Reject([&]{SaveTargets(root,{},{});});Require(ReadTargets(root)==list);
    auto path=root/L"business"/L"official.switch"/L"targets.json";
    {std::ofstream out(path,std::ios::binary|std::ios::trunc);out<<"broken";}
    Reject([&]{ReadTargets(root);});Reject([&]{SaveTargets(root,list,{});});
    {std::ifstream in(path);std::string bytes;in>>bytes;Require(bytes=="broken");}
    std::filesystem::remove(path);std::filesystem::remove(path.parent_path());std::filesystem::remove(root/L"business");std::filesystem::remove(root);
    std::cout<<"PASS schema, Unicode, duplicate IDs, conflicts, bounded data, atomic persistence and damaged/stale snapshot preservation\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
