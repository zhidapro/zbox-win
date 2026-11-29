#include "../src/colorpicker_clipboard.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace zbox::colorpicker;
void Require(bool condition) {if(!condition)throw std::runtime_error("clipboard check failed");}
struct Fake final : ClipboardOps {
    std::string failure,events;
    std::vector<wchar_t> buffer;
    void* Allocate(std::size_t bytes) override {events+='A';if(failure=="allocate")return nullptr;buffer.resize(bytes/sizeof(wchar_t));return this;}
    void* Lock(void*) override {events+='L';return failure=="lock"?nullptr:buffer.data();}
    void Unlock(void*) override {events+='U';}
    void Free(void*) override {events+='F';}
    bool Open() override {events+='O';return failure!="open";}
    bool Empty() override {events+='E';return failure!="empty";}
    bool SetText(void*) override {events+='S';return failure!="set";}
    void Close() override {events+='C';}
};
int Run(){
    for(const auto& item:std::vector<std::pair<std::string,std::string>>{{"allocate","A"},{"lock","ALF"},{"open","ALUOF"},{"empty","ALUOECF"},{"set","ALUOESCF"},{"","ALUOESC"}}){
        Fake fake;fake.failure=item.first;auto copied=CopyText(fake,L"#3B7BF8");
        const auto expected=item.first.empty()?CopyResult::Copied:item.first=="set"?CopyResult::WriteFailedAfterClear:CopyResult::Unavailable;
        Require(copied==expected);Require(fake.events==item.second);
        if(item.first!="allocate"&&item.first!="lock")Require(std::wstring(fake.buffer.data())==L"#3B7BF8");
    }
    return 0;
}
int main(){try{return Run();}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
