#pragma once
#include <string_view>
inline const wchar_t* RoundtripFixtureFile(std::wstring_view url){
    if(url==L"zbox-test://package/index.html")return L"index.html";
    if(url==L"zbox-test://package/local.js")return L"local.js";
    return nullptr;
}
