#include "web_json_fixture_navigation.hpp"
#include <cstdio>
int main(){
    int calls=0;auto navigate=[&]{++calls;return true;};
    if(JsonFixtureAfterBridge(false,true,navigate) || JsonFixtureAfterBridge(true,false,navigate) || calls!=0 ||
       !JsonFixtureAfterBridge(true,true,navigate) || calls!=1){std::fputs("FAIL script registration gate\n",stderr);return 1;}
    std::puts("PASS script registration gate");return 0;
}
