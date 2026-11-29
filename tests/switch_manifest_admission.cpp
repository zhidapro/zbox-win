#include "../src/plugin_manifest.hpp"
#include "../src/plugin_wire.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace zbox;
namespace fs=std::filesystem;
std::string Read(const fs::path& path){std::ifstream input(path,std::ios::binary);if(!input)throw std::runtime_error("missing sample");return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};}
void Require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>void Reject(F action,const char* code){try{action();}catch(const ManifestError& e){Require(e.code==code,"wrong rejection code");return;}throw std::runtime_error("expected rejection");}
int wmain(int argc,wchar_t** argv){try{
    Require(argc==3,"sample and empty root required");auto samples=fs::absolute(argv[1]);auto root=fs::absolute(argv[2]);Require(fs::is_directory(root)&&fs::is_empty(root),"new empty root required");fs::create_directory(root/L"bin");std::ofstream(root/L"bin/tool.exe",std::ios::binary)<<"fixture only; never executed";std::ofstream(root/L"icon.png")<<"fixture";std::ofstream(root/L"icon-hover.png")<<"fixture";
    auto parse=[&](const wchar_t* name){return ReadPluginManifest(Read(samples/name),{"0.1.0","windows-x86_64",1},PackageSource::LocalImport,root);};
    Reject([&]{parse(L"activate-only.json");},"missing_open");Reject([&]{parse(L"open-and-activate.json");},"unsupported_capability");
    auto control=parse(L"control-no-capability.json");Require(control.actions.size()==2&&control.capabilities.empty(),"control declaration");
    auto request=PluginInvocation{1,"req","example.switch","activate",{{"path","C:\\fixture\\owned.exe"}}};ValidatePluginInvocation(control,request,false);
    auto missing=request;missing.arguments.clear();Reject([&]{ValidatePluginInvocation(control,missing,false);},"missing_argument");
    auto extra=request;extra.arguments["extra"]="x";Reject([&]{ValidatePluginInvocation(control,extra,false);},"unknown_argument");
    Reject([&]{ValidatePluginInvocation(control,request,true);},"not_agent_callable");
    auto empty=request;empty.arguments["path"]="";ValidatePluginInvocation(control,empty,false);
    auto relative=request;relative.arguments["path"]="relative.exe";ValidatePluginInvocation(control,relative,false);
    auto nul=request;nul.arguments["path"]=std::string("x\0.exe",6);ValidatePluginInvocation(control,nul,false);
    auto invalid=request;invalid.arguments["path"]=std::string(1,static_cast<char>(0xff));Reject([&]{ValidatePluginInvocation(control,invalid,false);},"invalid_utf8");
    bool wrongType=false;try{DecodePluginInvocation("{\"protocolVersion\":1,\"requestID\":\"req\",\"pluginID\":\"example.switch\",\"action\":\"activate\",\"arguments\":{\"path\":42}}",control,false);}catch(const WireError& e){wrongType=e.code=="expected_string";}Require(wrongType,"non-string path accepted");
    auto optionalText=Read(samples/L"control-no-capability.json");auto position=optionalText.find("\"required\":true");Require(position!=std::string::npos,"sample mutation");optionalText.replace(position,std::string("\"required\":true").size(),"\"required\":false");
    auto optional=ReadPluginManifest(optionalText,{"0.1.0","windows-x86_64",1},PackageSource::LocalImport,root);ValidatePluginInvocation(optional,missing,false);
    auto official=Read(samples/L"official-switch-proposed.json");
    Reject([&]{ReadPluginManifest(official,{"0.1.0","windows-x86_64",1},PackageSource::LocalImport,root);},"reserved_or_unqualified_id");
    Reject([&]{ReadPluginManifest(official,{"0.1.0","windows-x86_64",1},PackageSource::Bundled,root);},"unsupported_capability");
    auto needle=std::string("\"app.activate\"");position=official.find(needle);Require(position!=std::string::npos,"official capability");official.erase(position,needle.size());
    auto skeleton=ReadPluginManifest(official,{"0.1.0","windows-x86_64",1},PackageSource::Bundled,root);Require(skeleton.id=="official.switch"&&skeleton.actions.size()==2&&skeleton.capabilities.empty(),"official skeleton structure");
    auto spec=skeleton.actions.at(1);Require(spec.id=="activate"&&spec.input.size()==1&&spec.input.at("path").required&&spec.output.contains("status")&&!spec.requiresUI&&!spec.agentCallable,"official action contract");
    auto legacy=ReadPluginManifest(Read(samples.parent_path()/L"manifest/legacy.json"),{"0.1.0","windows-x86_64",1},PackageSource::LocalImport,root);Require(legacy.actions.size()==1&&legacy.actions[0].id=="open","legacy open fallback changed");
    std::cout<<"PASS official proposed admission boundaries, legacy fallback, capability gap, parameter presence/type/UTF-8 and path semantics\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
