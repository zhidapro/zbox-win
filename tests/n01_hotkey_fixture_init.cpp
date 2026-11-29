#include "../src/host_bootstrap.hpp"
#include <iostream>

using namespace zbox;
int wmain(int argc,wchar_t** argv){try{
    if(argc!=2)throw std::runtime_error("fixture name required");std::wstring name=argv[1];
    if(name.empty()||name.size()>48||name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789-")!=name.npos)throw std::runtime_error("invalid fixture name");
    auto fixtures=ExeDirectory()/L"fixtures";std::filesystem::create_directory(fixtures);auto root=fixtures/name;
    if(!std::filesystem::create_directory(root))throw std::runtime_error("fixture already exists");auto local=root/L"Local",staging=root/L"zBox-Staging";
    if(!std::filesystem::create_directory(local)||!std::filesystem::create_directory(staging))throw std::runtime_error("fixture directory creation failed");
    HostInstanceGuard guard;std::vector<PreparedPlugin> packages;std::vector<std::reference_wrapper<const PreparedPlugin>> references;
    for(const auto& bundle:WindowsBundles())packages.push_back(PreparePluginPackage(bundle.archive,staging,WindowsHost,PackageSource::Bundled));
    for(const auto& package:packages)references.push_back(std::cref(package));
    auto formal=InitializeFormalRoot(guard,local,staging,WindowsHost,references);if(!HasInitializedFormalRoot(local))throw std::runtime_error("fixture not initialized");
    std::wcout<<L"PASS isolated fixture "<<formal.wstring()<<L'\n';return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
