#pragma once

#include <filesystem>

namespace zbox {
// Keep validation and persisted identities in their original form. Only use the
// extended form for unambiguous, absolute drive paths at I/O boundaries.
inline std::filesystem::path IoPath(std::filesystem::path path, bool recursive = false) {
    path.make_preferred();
    if(path.has_relative_path()&&path.filename().empty())path=path.parent_path();
    const auto& name=path.native();
    // Recursive operations append child names themselves, which can exceed MAX_PATH.
    if(name.size()<3||(!recursive&&name.size()<240)||!((name[0]>=L'A'&&name[0]<=L'Z')||(name[0]>=L'a'&&name[0]<=L'z'))||name[1]!=L':'||name[2]!=L'\\'||name.find(L'\0')!=name.npos||path!=path.lexically_normal()) return path;
    for(const auto& component:path.relative_path()){
        auto part=component.native();
        if(part.empty()||part==L"."||part==L".."||part.back()==L'.'||part.back()==L' '||part.find_first_of(L":<>\"|?*")!=part.npos) return path;
        for(auto c:part)if(c<32)return path;
        auto base=part.substr(0,part.find(L'.'));
        while(!base.empty()&&(base.back()==L'.'||base.back()==L' '))base.pop_back();
        for(auto& c:base)if(c>=L'a'&&c<=L'z')c-=L'a'-L'A';
        if(base==L"CON"||base==L"PRN"||base==L"AUX"||base==L"NUL"||base==L"CONIN$"||base==L"CONOUT$"||base==L"CLOCK$"||
           (base.size()==4&&(base.starts_with(L"COM")||base.starts_with(L"LPT"))&&std::wstring_view(L"123456789¹²³").find(base[3])!=std::wstring_view::npos)) return path;
    }
    return std::filesystem::path(L"\\\\?\\"+name);
}
}
