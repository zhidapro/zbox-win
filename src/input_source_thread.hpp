#pragma once
#include <windows.h>
#include <msctf.h>
#include <cstdint>

namespace zbox::inputsource::thread {
inline constexpr wchar_t MessageName[]=L"zBox.InputSource.Thread.v1";
inline constexpr uint64_t Magic=0x31534654424f585a;
struct Identity {uint64_t layout{};DWORD type{};LANGID language{};CLSID clsid{};GUID profile{};};
struct Packet {
    uint64_t magic=Magic,nonce{},window{},deadline{};
    DWORD size=sizeof(Packet),pid{},tid{},select{};
    Identity wanted{},before{},after{};
    HRESULT result=E_PENDING;
    LONG done=0;
};
inline bool Matches(const Identity& actual,const Identity& wanted){return wanted.type==TF_PROFILETYPE_INPUTPROCESSOR?
    actual.type==wanted.type&&actual.language==wanted.language&&actual.clsid==wanted.clsid&&actual.profile==wanted.profile:
    wanted.layout&&actual.layout==wanted.layout;}
// Runs only on the current thread. No registration, keyboard simulation or session activation.
void Execute(Packet&);
}
