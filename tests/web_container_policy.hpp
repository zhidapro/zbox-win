#pragma once
#include <string_view>

// Test-fixture URLs only; not an implementation of a package URL parser.
namespace webfixture {
inline bool MayNavigate(std::wstring_view url) {return url==L"https://zbox-package.invalid/index.html";}
inline const wchar_t* FixtureFile(std::wstring_view url) {
    if(MayNavigate(url))return L"index.html";
    if(url==L"https://zbox-package.invalid/local.css")return L"local.css";
    if(url==L"https://zbox-package.invalid/local.js")return L"local.js";
    if(url==L"https://zbox-package.invalid/local.svg")return L"local.svg";
    if(url==L"https://zbox-package.invalid/worker.js")return L"worker.js";
    if(url==L"https://zbox-package.invalid/service-worker.js")return L"service-worker.js";
    return nullptr;
}
inline bool MayLoad(std::wstring_view url) {return FixtureFile(url)!=nullptr;}
// Loopback-only host-response experiment; no network name resolution required.
inline const wchar_t* ResponseFixtureFile(std::wstring_view url) {
    if(url==L"http://127.0.0.1:18765/index.html")return L"index.html";
    if(url==L"http://127.0.0.1:18765/local.css")return L"local.css";
    if(url==L"http://127.0.0.1:18765/local.js")return L"local.js";
    if(url==L"http://127.0.0.1:18765/local.svg")return L"local.svg";
    if(url==L"http://127.0.0.1:18765/worker.js")return L"worker.js";
    if(url==L"http://127.0.0.1:18765/service-worker.js")return L"service-worker.js";
    return nullptr;
}
}
