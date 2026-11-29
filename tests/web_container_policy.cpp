#include "web_container_policy.hpp"
#include <iostream>
#include <stdexcept>

void Require(bool value){if(!value)throw std::runtime_error("policy sample failed");}
int main(){try{
    using namespace webfixture;
    Require(MayNavigate(L"https://zbox-package.invalid/index.html"));
    Require(MayLoad(L"https://zbox-package.invalid/worker.js"));
    Require(MayLoad(L"https://zbox-package.invalid/service-worker.js"));
    Require(std::wstring_view(FixtureFile(L"https://zbox-package.invalid/worker.js"))==L"worker.js");
    Require(std::wstring_view(ResponseFixtureFile(L"http://127.0.0.1:18765/worker.js"))==L"worker.js");
    Require(ResponseFixtureFile(L"http://127.0.0.1:18765/../outside.txt")==nullptr);
    Require(ResponseFixtureFile(L"http://127.0.0.1:18765/worker.js?x=1")==nullptr);
    Require(ResponseFixtureFile(L"http://127.0.0.1.evil:18765/index.html")==nullptr);
    Require(MayLoad(L"https://zbox-package.invalid/local.css"));
    for(const auto* url:{L"https://example.com/",L"file:///C:/secret",L"https://zbox-package.invalid/../outside.txt",L"https://zbox-package.invalid/%2e%2e/outside.txt",L"https://zbox-package.invalid/local.js?x=1",L"https://zbox-package.invalid.evil/index.html",L"https://zbox-package.invalid@evil/index.html",L"https://zbox-package.invalid:444/index.html",L"https://zbox-package.invalid/outside.txt"})Require(!MayLoad(url));
    Require(!MayNavigate(L"https://zbox-package.invalid/local.js"));
    std::cout<<"policy samples passed\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
