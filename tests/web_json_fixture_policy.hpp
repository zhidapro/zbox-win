#pragma once
#include <string_view>
// Exact files from the synthetic JSON test package; not a production resolver.
inline const wchar_t* JsonFixtureFile(std::wstring_view u) {
    if(u==L"zbox-test://package/index.html")return L"index.html";
    if(u==L"zbox-test://package/style.css")return L"style.css";
    if(u==L"zbox-test://package/json.css")return L"json.css";
    if(u==L"zbox-test://package/skin.css")return L"skin.css";
    if(u==L"zbox-test://package/icon.png")return L"icon.png";
    if(u==L"zbox-test://package/editors.js")return L"editors.js";
    if(u==L"zbox-test://package/app.js")return L"app.js";
    return nullptr;
}
