#pragma once
#include <string_view>
// Exact synthetic fixture names only; this is not a product package resolver.
inline const wchar_t* CustomFixtureFile(std::wstring_view u) {
    if(u==L"zbox-test://package/index.html")return L"index.html";
    if(u==L"zbox-test://package/local.js")return L"local.js";
    if(u==L"zbox-test://package/local.css")return L"local.css";
    if(u==L"zbox-test://package/local.svg")return L"local.svg";
    if(u==L"zbox-test://package/worker.js")return L"worker.js";
    if(u==L"zbox-test://package/service-worker.js")return L"service-worker.js";
    return nullptr;
}
