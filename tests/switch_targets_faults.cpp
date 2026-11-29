#include "../src/switch_targets_prototype.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <windows.h>
using namespace zbox::appswitch::prototype;
namespace fs=std::filesystem;
void Require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
template<class F>bool Fails(F operation){try{operation();return false;}catch(const std::exception&){return true;}}
template<class F>bool Error(F operation,const char* expected){try{operation();return false;}catch(const std::exception& error){return std::string(error.what())==expected;}}
int wmain(int argc,wchar_t** argv){try{
    Require(argc==2,"fixture root required");auto root=fs::absolute(argv[1]).lexically_normal();Require(fs::is_directory(root)&&fs::is_empty(root),"fixture root must be empty");
    Identity resolve=[](const std::string& path){return path=="C:\\fixture\\alias.exe"?std::string("C:\\fixture\\one.exe"):path;};Commit commit=[](const auto&,const auto& persist){persist();};
    auto file=root/L"concurrent.json";Store a(file,resolve),b(file,resolve);a.Add("C:\\fixture\\one.exe",commit);
    Require(Fails([&]{b.Add("C:\\fixture\\two.exe",commit);}),"stale writer overwrote committed data");
    Require(Store(file,resolve).Items().at(0).path=="C:\\fixture\\one.exe","first committed target lost");
    auto id=a.Items().at(0).id;a.Shortcut(id,static_cast<std::uint16_t>((2u<<8)|'K'),commit);a.Relink(id,"C:\\fixture\\alias.exe",commit);
    Require(a.Items().at(0).id==id&&a.Items().at(0).shortcut==((2u<<8)|'K')&&a.Items().at(0).path=="C:\\fixture\\alias.exe","same identity relink failed");
    bool fakeRegistration=false;Require(Error([&]{a.Shortcut(id,static_cast<std::uint16_t>((4u<<8)|'L'),[&](const auto&,const auto&){fakeRegistration=true;throw std::runtime_error("simulated_rollback_failed");});},"simulated_rollback_failed"),"failed simulated rollback concealed");
    Require(fakeRegistration&&a.Items().at(0).shortcut==((2u<<8)|'K')&&Store(file,resolve).Items().at(0).shortcut==((2u<<8)|'K'),"rollback failure state misreported");
    auto repeat=root/L"repeat.json";Store c(repeat,resolve);
    Require(Error([&]{c.Add("C:\\fixture\\three.exe",[](const auto&,const auto& persist){persist();persist();});},"commit_outcome_uncertain"),"double persist accepted");
    Require(c.Items().size()==Store(repeat,resolve).Items().size(),"post-commit error left memory divergent from disk");
    Require(Error([&]{c.Add("C:\\fixture\\four.exe",commit);},"store_outcome_uncertain"),"uncertain store accepted another change");
    Store d(root/L"throw-after.json",resolve);Require(Error([&]{d.Add("C:\\fixture\\four.exe",[](const auto&,const auto& persist){persist();throw std::runtime_error("post_commit_exception");});},"commit_outcome_uncertain"),"post-commit error concealed");
    Require(d.Items().size()==Store(root/L"throw-after.json",resolve).Items().size(),"post-commit exception left memory divergent");
    auto parallel=root/L"parallel.json";Store first(parallel,resolve),second(parallel,resolve);
    HANDLE entered=CreateEventW(nullptr,TRUE,FALSE,nullptr),resume=CreateEventW(nullptr,TRUE,FALSE,nullptr);Require(entered&&resume,"create events");bool completed=false;
    std::thread writer([&]{try{first.Add("C:\\fixture\\one.exe",[&](const auto&,const auto& persist){SetEvent(entered);if(WaitForSingleObject(resume,5000)!=WAIT_OBJECT_0)throw std::runtime_error("timeout");persist();});completed=true;}catch(...){}});
    bool started=WaitForSingleObject(entered,5000)==WAIT_OBJECT_0;bool denied=started&&Fails([&]{second.Add("C:\\fixture\\two.exe",commit);});SetEvent(resume);writer.join();CloseHandle(entered);CloseHandle(resume);
    Require(started&&denied&&completed&&Store(parallel,resolve).Items().at(0).path=="C:\\fixture\\one.exe","concurrent writer lock failed");
    std::cout<<"PASS stale/concurrent writers, repeated commit, simulated rollback failure and same-identity relink\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
