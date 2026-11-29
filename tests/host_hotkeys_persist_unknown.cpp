// Isolated source-level fault fixture: only the owned target path is modified.
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fault {
bool reportFailureAfterMove=false;
BOOL WINAPI Move(LPCWSTR from,LPCWSTR to,DWORD flags){auto ok=::MoveFileExW(from,to,flags);if(ok&&reportFailureAfterMove){SetLastError(ERROR_WRITE_FAULT);return FALSE;}return ok;}
}
#define MoveFileExW fault::Move
#include "../src/host_preferences.cpp"
#undef MoveFileExW

using namespace zbox;
namespace fs=std::filesystem;
int wmain(int argc,wchar_t** argv){try{
    if(argc!=2)throw std::runtime_error("empty isolated root required");auto root=fs::absolute(argv[1]).lexically_normal();if(!fs::is_directory(root)||!fs::is_empty(root))throw std::runtime_error("new empty root required");
    HostPreferences original;original.windowsShortcuts["host"]=static_cast<WORD>((2u<<8)|'A');auto next=original;next.windowsShortcuts["host"]=static_cast<WORD>((2u<<8)|'B');
    {std::ofstream output(root/L"preferences.json",std::ios::binary);output<<EncodeHostPreferences(original);if(!output)throw std::runtime_error("seed failed");}
    fault::reportFailureAfterMove=true;bool reportedFailure=false;try{SaveHostPreferences(root,next);}catch(const std::exception&){reportedFailure=true;}fault::reportFailureAfterMove=false;
    auto actual=ReadHostPreferences(root);if(!reportedFailure||actual.windowsShortcuts.at("host")!=next.windowsShortcuts.at("host"))throw std::runtime_error("post-move fault not reproduced");
    std::cout<<"PASS injected post-move failure: save threw while new value persisted; exception alone cannot establish old state\n";return 0;
}catch(const std::exception& e){fault::reportFailureAfterMove=false;std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
