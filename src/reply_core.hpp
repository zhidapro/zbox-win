#pragma once
#include "host_preferences.hpp"

namespace zbox::reply {
inline constexpr char ID[]="official.reply";
struct Group {std::string id;std::wstring name;};
struct Phrase {std::string id,group;std::wstring title,text;};
struct Library {
    std::vector<Group> groups;
    std::vector<Phrase> phrases;
};
Library Read(const std::filesystem::path&,bool english);
void Save(const std::filesystem::path&,const Library&);
std::string NewID();
std::wstring Trim(std::wstring value);
std::vector<size_t> Filter(const Library&,const std::wstring& query,const std::string& group={});
void Copy(HWND,const std::wstring&);
}
