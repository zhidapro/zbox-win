#include "host_bootstrap.hpp"
#include <fstream>
#include <iostream>
using namespace zbox;
namespace fs=std::filesystem;
int wmain(int argc,wchar_t** argv){try{
    if(argc!=2)throw std::runtime_error("fixture name required");std::wstring name=argv[1];if(name.empty()||name.size()>48||name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789-")!=name.npos)throw std::runtime_error("invalid fixture name");
    auto parent=ExeDirectory()/L"fixtures";fs::create_directories(parent);auto root=parent/name;if(!fs::create_directory(root))throw std::runtime_error("fixture already exists");auto local=root/L"Local",staging=root/L"zBox-Staging";fs::create_directory(local);fs::create_directory(staging);
    HostInstanceGuard guard;std::vector<PreparedPlugin> packages;std::vector<std::reference_wrapper<const PreparedPlugin>> references;
    for(const auto& bundle:WindowsBundles())packages.push_back(PreparePluginPackage(bundle.archive,staging,WindowsHost,PackageSource::Bundled));for(const auto& package:packages)references.push_back(std::cref(package));auto formal=InitializeFormalRoot(guard,local,staging,WindowsHost,references);
    for(const auto& package:packages){auto state=PluginInstaller::Read(formal,package.Manifest().id);if(!state||!state->installed)PluginInstaller::Install(package,formal,WindowsHost,InstallIntent::Install);PluginInstaller::SetEnabled(formal,package.Manifest().id,package.Manifest().id=="official.wechat-editor"||package.Manifest().id=="official.json"||package.Manifest().id=="official.diff");}
    auto prefs=ReadHostPreferences(formal);prefs.background=false;prefs.menuBar=false;prefs.skin="clear-sky";prefs.theme="light";prefs.language="zh-CN";prefs.order={"official.wechat-editor","official.json","official.diff"};prefs.windowsShortcuts.clear();prefs.windowsShortcuts["official.wechat-editor"]=0x0657;SaveHostPreferences(formal,prefs);
    auto business=formal/L"business"/L"official.wechat-editor",articles=root/L"Articles"/L"zBox-official.wechat-editor";fs::create_directories(business);fs::create_directories(articles/L"documents");std::ofstream(articles/L".zbox-document-archive",std::ios::binary)<<"zBox document archive 1\n";std::ofstream(business/L"archive-location.txt",std::ios::binary)<<Utf8(articles.wstring());std::ofstream(business/L"archive-initialized");
    std::cout<<"PASS isolated installed fixture: "<<Utf8(local.wstring())<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
