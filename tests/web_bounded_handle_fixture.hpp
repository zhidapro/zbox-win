#pragma once
#include "../src/common.hpp"
#include <cstdint>
#include <vector>

// Test-only bounded synchronous receiver; caller serializes access.
namespace web_bounded_fixture {
struct Identity {DWORD volume,high,low;};
struct Limits {size_t perFile,total,count;};
enum class Result {Ok,InvalidHandle,UnsafeFile,IdentityMismatch,FileLimit,Budget,ReadFailed};
class Receiver {
    Limits limits_;size_t bytes_=0,count_=0;
public:
    explicit Receiver(Limits limits):limits_(limits){}
    size_t Bytes()const{return bytes_;}size_t Count()const{return count_;}
    // Takes ownership even on rejection. Never returns bytes after failure.
    Result Consume(zbox::Handle file,const Identity& expected,std::vector<BYTE>& output){
        output.clear();BY_HANDLE_FILE_INFORMATION info{};
        if(!file||GetFileType(file.get())!=FILE_TYPE_DISK||!GetFileInformationByHandle(file.get(),&info))return Result::InvalidHandle;
        if((info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE))||info.nNumberOfLinks!=1)return Result::UnsafeFile;
        if(info.dwVolumeSerialNumber!=expected.volume||info.nFileIndexHigh!=expected.high||info.nFileIndexLow!=expected.low)return Result::IdentityMismatch;
        uint64_t size=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
        if(size>limits_.perFile||size>MAXDWORD)return Result::FileLimit;
        if(count_>=limits_.count||bytes_>limits_.total||size>limits_.total-bytes_)return Result::Budget;
        LARGE_INTEGER zero{};if(!SetFilePointerEx(file.get(),zero,nullptr,FILE_BEGIN))return Result::ReadFailed;
        std::vector<BYTE> contents(static_cast<size_t>(size));DWORD count=0;
        if(size&&(!ReadFile(file.get(),contents.data(),static_cast<DWORD>(size),&count,nullptr)||count!=size))return Result::ReadFailed;
        ++count_;bytes_+=static_cast<size_t>(size);output=std::move(contents);return Result::Ok;
    }
};
}
