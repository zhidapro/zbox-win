#include "host_version.h"
#include "plugin_package.hpp"
#include <iostream>

// Developer tool only. Use the same snapshot, resource checks and range parser
// as local import. Never register, install or execute an inspected archive.
int wmain(int argc,wchar_t** argv) {
    using namespace zbox;
    namespace fs=std::filesystem;
    if(argc!=4&&argc!=5)return 2;
    try {
        const std::wstring_view target=argv[3];
        const bool mac=target==L"macos";
        if(!mac&&target!=L"windows-x86_64")throw ManifestError("unsupported_platform","--target");
        std::string version=argc==5?fs::path(argv[4]).string():(mac?"2.0.5":ZBOX_HOST_VERSION);
        HostCompatibility host{version,mac?"macos":"windows-x86_64",1};
        auto package=PreparePluginPackage(fs::absolute(argv[1]),fs::absolute(argv[2]),host,PackageSource::LocalImport);
        const auto& app=package.Manifest();
        if(app.schemaVersion!=3||app.runtime!="web")throw ManifestError("unsupported_schema","$.schemaVersion");
        std::cout<<package.Sha256()<<' '<<app.minimumHostVersion.value()<<'\n';
    }catch(const ManifestError& error){
        const auto& code=error.code;
        if(code=="host_too_old"||code=="host_too_new")std::cerr<<"incompatible_host --host-version";
        else if(code=="incompatible_platform")std::cerr<<"unsupported_platform $.platforms";
        else std::cerr<<code<<' '<<error.field;
        return 1;
    }catch(const PackageError& error){
        std::cerr<<error.code<<" archive";
        return 1;
    }catch(const std::exception&){
        std::cerr<<"invalid_package archive";
        return 1;
    }
    return 0;
}
