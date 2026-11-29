#include <windows.h>
#include <filesystem>
#include <string>

// Older MSI update helpers and existing login entries invoke this filename.
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR arguments,int) {
    wchar_t path[32768];
    auto length=GetModuleFileNameW(nullptr,path,ARRAYSIZE(path));
    if(!length||length==ARRAYSIZE(path))return 1;
    auto host=std::filesystem::path(path).parent_path()/L"zbox-host.exe";
    auto command=L"\""+host.wstring()+L"\" "+arguments;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(host.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))return 1;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return 0;
}
