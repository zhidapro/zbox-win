#include "web_custom_scheme_policy.hpp"
#include <cstdio>
int main(){
    if(!CustomFixtureFile(L"zbox-test://package/index.html") ||
       !CustomFixtureFile(L"zbox-test://package/worker.js") ||
       CustomFixtureFile(L"zbox-test://package/missing.js") ||
       CustomFixtureFile(L"zbox-test://package/../worker.js") ||
       CustomFixtureFile(L"zbox-test://package/worker.js?x") ||
       CustomFixtureFile(L"http://127.0.0.1:18765/worker.js")){
        std::fputs("FAIL custom fixture policy\n",stderr); return 1;
    }
    std::puts("PASS custom fixture policy"); return 0;
}
