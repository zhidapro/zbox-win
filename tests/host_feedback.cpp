#include "host_feedback.hpp"
#include <fstream>
#include <iostream>
using namespace zbox;
namespace fs=std::filesystem;
void Require(bool value,const char* label){if(!value)throw std::runtime_error(label);}
std::string Read(const fs::path& path){std::ifstream input(path,std::ios::binary);return {std::istreambuf_iterator<char>(input),{}};}
int wmain(int argc,wchar_t** argv){
    if(argc!=2)return 2;try{
        auto text=FeedbackDraft(1,false,L"保留中文\nsecond line",L"mail@example.invalid");Require(text==Utf8(L"功能建议\n\n保留中文\nsecond line\n\nmail@example.invalid"),"Mac UTF-8 draft format");
        Require(FeedbackDraft(2,true,L"A",L"")=="Experience\n\nA\n\n","English optional contact");bool rejected=false;try{FeedbackDraft(0,false,L" \t\r\n\u3000",L"x");}catch(const std::invalid_argument&){rejected=true;}Require(rejected,"Unicode blank description rejects");
        Require(FeedbackDraft(0,true,L"A\r\nB\rC",L"")=="Bug report\n\nA\nB\nC\n\n","Windows edit line endings normalize to Mac draft content");
        auto nonce=RandomPipeName();auto root=fs::absolute(argv[1])/nonce.substr(nonce.find_last_of(L'\\')+1);fs::create_directories(root);auto output=root/L"反馈.txt";SaveFeedbackDraft(output,"original");Require(Read(output)=="original","new local draft");
        {Handle lock(CreateFileW(output.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));Require(bool(lock),"fixture locks old file");rejected=false;try{SaveFeedbackDraft(output,text);}catch(const std::exception&){rejected=true;}Require(rejected&&Read(output)=="original","failed replacement preserves old draft");}
        SaveFeedbackDraft(output,text);Require(Read(output)==text,"atomic replacement keeps full UTF-8 draft");size_t entries=0;for(const auto& entry:fs::directory_iterator(root)){(void)entry;++entries;}Require(entries==1,"no owned temporary residue");std::cout<<"PASS feedback format, blank validation, atomic save, failure preservation and cleanup\n";return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
