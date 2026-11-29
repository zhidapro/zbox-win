#include "common.hpp"
#include "host_update.hpp"
#include <shellapi.h>
#include <fstream>
using namespace zbox;
namespace {
Handle StartProcess(const std::filesystem::path& executable,std::wstring command){
    STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};
    Check(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process),"Start installer");
    CloseHandle(process.hThread);
    return Handle(process.hProcess);
}
void Restart(const std::filesystem::path& directory){
    const auto exe=directory/L"zbox-host.exe";
    StartProcess(exe,L"\""+exe.wstring()+L"\"");
}
void InstallMsi(const std::filesystem::path& installer,const std::filesystem::path& directory,
                const updates::Release& release,const std::wstring& scope){
    if(scope!=L"machine"&&scope!=L"user")throw std::runtime_error("invalid_update_msi_scope");
    // Keep the verified file and its path stable until Windows Installer has consumed it.
    std::vector<Handle> folders;
    for(auto folder=installer.parent_path();folder!=folder.root_path();folder=folder.parent_path()){
        Handle lock(CreateFileW(folder.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,
                                FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        Check(lock&&GetFileInformationByHandle(lock.get(),&info)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),"Lock update path");
        folders.push_back(std::move(lock));
    }
    Handle file(CreateFileW(installer.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    Check(file&&GetFileInformationByHandle(file.get(),&info)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),"Lock update package");
    updates::VerifyMsi(installer,release);
    wchar_t system[MAX_PATH]{};
    const auto length=GetSystemDirectoryW(system,ARRAYSIZE(system));
    Check(length&&length<ARRAYSIZE(system),"Locate Windows Installer");
    const auto msiexec=std::filesystem::path(system)/L"msiexec.exe";
    const bool background=Argument(L"--background")==L"1";
    auto arguments=L"/i \""+installer.wstring()+(background?L"\" /quiet":L"\" /passive");
    arguments+=L" /norestart VELOPACK_INSTALLDIR=\""+directory.parent_path().wstring()+L"\"";
    arguments+=scope==L"machine"?L" ALLUSERS=1":L" ALLUSERS=2 MSIINSTALLPERUSER=1";
    Handle process;
    if(background&&scope==L"machine"){
        SHELLEXECUTEINFOW launch{sizeof(launch)};
        launch.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
        launch.lpVerb=L"runas";launch.lpFile=msiexec.c_str();launch.lpParameters=arguments.c_str();launch.nShow=SW_HIDE;
        Check(ShellExecuteExW(&launch),"Start Windows Installer");
        process=Handle(launch.hProcess);
    }else process=StartProcess(msiexec,L"\""+msiexec.wstring()+L"\" "+arguments);
    Check(WaitForSingleObject(process.get(),INFINITE)==WAIT_OBJECT_0,"Wait for Windows Installer");
    DWORD status=0;Check(GetExitCodeProcess(process.get(),&status),"Windows Installer result");
    if(status!=ERROR_SUCCESS)throw std::runtime_error("Windows Installer: "+std::to_string(status));
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    auto installer=std::filesystem::path(Argument(L"--installer")),directory=std::filesystem::path(Argument(L"--directory"));
    try{
        auto pid=std::stoul(Argument(L"--pid"));Handle parent(OpenProcess(SYNCHRONIZE,FALSE,pid));if(!parent&&GetLastError()!=ERROR_INVALID_PARAMETER)throw std::runtime_error("Cannot verify host exit.");if(parent&&WaitForSingleObject(parent.get(),120000)!=WAIT_OBJECT_0)throw std::runtime_error("Host did not exit; installation cancelled.");
        updates::Release release;release.sha256=Utf8(Argument(L"--sha256"));release.bytes=std::stoull(Argument(L"--bytes"));
        if(auto scope=Argument(L"--msi");!scope.empty()){
            release.version=Utf8(Argument(L"--version"));
            InstallMsi(installer,directory,release,scope);
            Restart(directory);return 0;
        }
        updates::VerifyFile(installer,release);
        auto command=L"\""+installer.wstring()+L"\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /RESTARTZBOX=1 /DIR=\""+directory.wstring()+L"\" /LOG=\""+(installer.parent_path()/L"install.log").wstring()+L"\"";
        STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};Check(CreateProcessW(installer.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi),"Start installer");Handle process(pi.hProcess),thread(pi.hThread);WaitForSingleObject(process.get(),INFINITE);DWORD code=1;Check(GetExitCodeProcess(process.get(),&code),"Installer result");if(code!=0)throw std::runtime_error("Installer failed: "+std::to_string(code));return 0;
    }catch(const std::exception& e){std::ofstream(std::filesystem::path(Argument(L"--error-file")))<<e.what();try{Restart(directory);}catch(const std::exception&){}return 1;}
}
