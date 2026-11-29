#include "web_json_fixture_policy.hpp"
#include <cstdio>
#include <initializer_list>
int main(){
    for(const auto* url:{L"zbox-test://package/index.html",L"zbox-test://package/style.css",L"zbox-test://package/json.css",L"zbox-test://package/skin.css",L"zbox-test://package/icon.png",L"zbox-test://package/editors.js",L"zbox-test://package/app.js"})
        if(!JsonFixtureFile(url)){std::fputs("FAIL allowed file\n",stderr);return 1;}
    for(const auto* url:{L"zbox-test://package/../app.js",L"zbox-test://package/app.js?x",L"zbox-test://other/app.js",L"http://127.0.0.1:18765/app.js",L"zbox-test://package/missing.js"})
        if(JsonFixtureFile(url)){std::fputs("FAIL rejected file\n",stderr);return 1;}
    std::puts("PASS JSON fixture paths");return 0;
}
