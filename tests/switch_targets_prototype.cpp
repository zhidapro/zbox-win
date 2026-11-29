#include "../src/switch_targets_prototype.hpp"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>

using namespace zbox::appswitch::prototype;
namespace fs=std::filesystem;
void Require(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
std::string Read(const fs::path& path){std::ifstream f(path,std::ios::binary);Require(bool(f),"fixture read");return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};}
void Write(const fs::path& path,const std::string& value){std::ofstream f(path,std::ios::binary);f<<value;Require(bool(f),"fixture write");}
template<class F>void Reject(F operation){bool failed=false;try{operation();}catch(const std::exception&){failed=true;}Require(failed,"expected rejection");}
int wmain(int argc,wchar_t** argv){try{
    Require(argc==2,"empty fixture directory required");auto root=fs::absolute(argv[1]).lexically_normal();Require(fs::is_directory(root)&&fs::is_empty(root),"fixture directory must be empty");auto file=root/L"targets.json";
    std::map<std::string,std::string> identity{{"C:\\fixture\\one.exe","file-one"},{"C:\\fixture\\alias.exe","file-one"},{"C:\\fixture\\two.exe","file-two"},{"C:\\fixture\\new.exe","file-new"}};
    Identity resolver=[&](const std::string& path){auto it=identity.find(path);return it==identity.end()?std::string{}:it->second;};
    std::map<std::string,std::uint16_t> registered;bool injected=false;const std::uint16_t reserved=static_cast<std::uint16_t>((2u<<8)|'H');
    Commit commit=[&](const std::vector<Item>& items,const std::function<void()>& persist){std::map<std::string,std::uint16_t> next;for(const auto& item:items){if(item.shortcut==reserved)throw std::runtime_error("external_conflict");if(item.shortcut)next[item.id]=item.shortcut;}if(injected)throw std::runtime_error("registration_failed");persist();registered.swap(next);};
    Store store(file,resolver);Require(store.Items().empty()&&!fs::exists(file),"initial load creates file");
    store.Add("C:\\fixture\\one.exe",commit);auto id=store.Items().at(0).id;Require(id.size()==32&&store.Items().at(0).shortcut==0,"add/id");auto old=Read(file);
    Reject([&]{store.Remove(id,[](const auto&,const auto&){});});Require(Read(file)==old&&store.Items().size()==1,"missing commit accepted");
    Reject([&]{store.Add("C:\\fixture\\alias.exe",commit);});Require(Read(file)==old&&store.Items().size()==1,"duplicate mutated");
    Reject([&]{store.Add("relative.exe",commit);});Reject([&]{store.Add("C:\\fixture\\unknown.exe",commit);});Require(Read(file)==old,"bad path mutated");
    store.Add("C:\\fixture\\two.exe",commit);auto id2=store.Items().at(1).id;Require(id!=id2,"duplicate generated id");
    auto key=static_cast<std::uint16_t>((2u<<8)|'K');store.Shortcut(id,key,commit);Require(registered.at(id)==key,"shortcut registration");old=Read(file);
    Reject([&]{store.Shortcut(id2,key,commit);});Reject([&]{store.Shortcut(id2,reserved,commit);});Reject([&]{store.Shortcut(id2,static_cast<std::uint16_t>((1u<<8)|'X'),commit);});Require(Read(file)==old&&registered.size()==1&&registered.at(id)==key,"conflict rollback");
    injected=true;Reject([&]{store.Shortcut(id2,static_cast<std::uint16_t>((4u<<8)|'Z'),commit);});injected=false;Require(Read(file)==old&&registered.size()==1,"registration failure rollback");
    HANDLE lock=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);Require(lock!=INVALID_HANDLE_VALUE,"lock fixture");Reject([&]{store.Shortcut(id2,static_cast<std::uint16_t>((4u<<8)|'Z'),commit);});CloseHandle(lock);Require(Read(file)==old&&registered.size()==1&&store.Items().at(1).shortcut==0,"replace failure rollback");
    Reject([&]{store.Relink(id,"C:\\fixture\\two.exe",commit);});Require(Read(file)==old,"relink collision mutated");
    store.Relink(id,"C:\\fixture\\new.exe",commit);Require(store.Items().at(0).id==id&&store.Items().at(0).shortcut==key,"relink lost identity or key");
    Store reload(file,resolver);Require(reload.Items().size()==2&&reload.Items().at(0).id==id&&reload.Items().at(0).path=="C:\\fixture\\new.exe"&&reload.Items().at(0).shortcut==key,"restart persistence");
    old=Read(file);Write(file,"{damaged");Reject([&]{store.Remove(id2,commit);});Require(Read(file)=="{damaged"&&store.Items().size()==2&&registered.at(id)==key,"corruption after load overwritten");Write(file,old);
    identity.erase("C:\\fixture\\two.exe");Reject([&]{store.Add("C:\\fixture\\one.exe",commit);});Require(Read(file)==old&&store.Items().size()==2,"unknown identity silently accepted");identity["C:\\fixture\\two.exe"]="file-two";
    store.Remove(id2,commit);Require(store.Items().size()==1&&registered.at(id)==key,"remove");store.Shortcut(id,0,commit);Require(registered.empty(),"clear shortcut");store.Remove(id,commit);Require(store.Items().empty()&&Store(file,resolver).Items().empty(),"empty persistence");
    const std::vector<std::string> bad={"{}","{\"schemaVersion\":2,\"targets\":[]}","{\"schemaVersion\":1,\"schemaVersion\":1,\"targets\":[]}","{\"schemaVersion\":1,\"targets\":[],\"unknown\":true}","{\"schemaVersion\":1,\"targets\":[{\"id\":\"00000000000000000000000000000000\",\"path\":\"C:\\\\a.exe\",\"path\":\"C:\\\\b.exe\",\"shortcut\":0}]}",std::string(65537,'x')};
    for(const auto& text:bad){Write(file,text);Reject([&]{Store broken(file,resolver);});Require(Read(file)==text,"invalid bytes overwritten");}
    std::cout<<"PASS isolated targets add, duplicate identity, relink, remove, conflict rollback, persistence and failure preservation\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
