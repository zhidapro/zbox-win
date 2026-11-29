#include "host_feedback.hpp"
namespace zbox {
std::string FeedbackDraft(int type,bool english,const std::wstring& description,const std::wstring& contact){
    if(type<0||type>2)throw std::invalid_argument("invalid_feedback_type");
    bool content=false;for(auto ch:description){WORD kind{};if(!GetStringTypeW(CT_CTYPE1,&ch,1,&kind))throw std::runtime_error("feedback_text_validation");if(!(kind&C1_SPACE))content=true;}
    if(!content)throw std::invalid_argument("feedback_description_required");
    const wchar_t* chinese[]={L"问题反馈",L"功能建议",L"使用体验"};const wchar_t* translated[]={L"Bug report",L"Feature request",L"Experience"};
    auto lines=[](const std::wstring& value){std::wstring result;for(size_t i=0;i<value.size();++i){if(value[i]==L'\r'){result+=L'\n';if(i+1<value.size()&&value[i+1]==L'\n')++i;}else result+=value[i];}return result;};
    return Utf8((english?translated:chinese)[type])+"\n\n"+Utf8(lines(description))+"\n\n"+Utf8(lines(contact));
}
void SaveFeedbackDraft(const std::filesystem::path& path,const std::string& text){
    if(!path.is_absolute()||path.filename().empty())throw std::invalid_argument("invalid_feedback_output");
    auto nonce=RandomPipeName();auto temporary=path.parent_path()/(L".zbox-feedback-"+nonce.substr(nonce.find_last_of(L'\\')+1)+L".tmp");
    Handle file(CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));Check(bool(file),"Create feedback draft");
    try{if(text.size()>MAXDWORD)throw std::runtime_error("feedback_too_large");DWORD written{};Check(WriteFile(file.get(),text.data(),static_cast<DWORD>(text.size()),&written,nullptr)&&written==text.size(),"Write feedback draft");Check(FlushFileBuffers(file.get()),"Flush feedback draft");file=Handle{};Check(MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH),"Save feedback draft");}
    catch(...){file=Handle{};DeleteFileW(temporary.c_str());throw;}
}
}
