#pragma once
#include "common.hpp"
namespace zbox {
std::string FeedbackDraft(int type,bool english,const std::wstring& description,const std::wstring& contact);
void SaveFeedbackDraft(const std::filesystem::path&,const std::string&);
}
