#include "web_bounded_handle_fixture.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace zbox;using namespace web_bounded_fixture;
void Require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int wmain(){
    try{
        std::vector<wchar_t> path(32768);DWORD length=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));Require(length>0&&length<path.size(),"exe path");
        auto root=std::filesystem::path(std::wstring(path.data(),length)).parent_path()/(L"bounded-run-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));Require(std::filesystem::create_directory(root),"root");auto file=root/L"synthetic.txt";
        {std::ofstream out(file,std::ios::binary);out<<"abcdefgh";Require(bool(out),"fixture write");}
        auto open=[&](){Handle h(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));Require(bool(h),"open fixture");return h;};
        auto initial=open();BY_HANDLE_FILE_INFORMATION info{};Check(GetFileInformationByHandle(initial.get(),&info),"identity");Identity id{info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow};initial.reset();
        Receiver receiver({8,16,2});std::vector<BYTE> output{99};
        Require(receiver.Consume(Handle{},id,output)==Result::InvalidHandle&&output.empty(),"invalid handle");
        auto wrong=id;wrong.low^=1;auto denied=open();HANDLE deniedRaw=denied.get();Require(receiver.Consume(std::move(denied),wrong,output)==Result::IdentityMismatch&&output.empty(),"identity mismatch");DWORD flags=0;Require(!GetHandleInformation(deniedRaw,&flags),"rejected handle leak");
        auto success=open();HANDLE successRaw=success.get();Require(receiver.Consume(std::move(success),id,output)==Result::Ok&&std::string(output.begin(),output.end())=="abcdefgh","valid read");Require(!GetHandleInformation(successRaw,&flags),"successful handle leak");
        Require(receiver.Consume(open(),id,output)==Result::Ok&&receiver.Bytes()==16&&receiver.Count()==2,"budget boundary");
        Require(receiver.Consume(open(),id,output)==Result::Budget&&output.empty(),"count bound");
        Receiver fileBound({7,16,2});Require(fileBound.Consume(open(),id,output)==Result::FileLimit&&fileBound.Bytes()==0,"file bound");
        Receiver totalBound({8,7,2});Require(totalBound.Consume(open(),id,output)==Result::Budget&&totalBound.Bytes()==0,"total bound");
        Handle directory(CreateFileW(root.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr));Require(receiver.Consume(std::move(directory),id,output)==Result::UnsafeFile,"directory accepted");
        std::cout<<"PASS bounded identity, file/total/count limits, output and ownership\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
