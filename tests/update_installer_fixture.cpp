#include "common.hpp"
#include <shellapi.h>
#include <fstream>
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    int n=0;auto args=CommandLineToArgvW(GetCommandLineW(),&n);std::filesystem::path root=zbox::ExeDirectory();bool install=false;
    for(int i=1;i<n;++i)if(std::wstring_view(args[i]).starts_with(L"/DIR=")){root=std::wstring(args[i]+5);install=true;}
    std::ofstream(root/(install?L"installed.txt":L"restarted.txt"))<<zbox::Utf8(GetCommandLineW());LocalFree(args);return std::filesystem::exists(root/L"fail")?1:0;
}

