#include "web_roundtrip_fixture.hpp"
#include <cstdio>
using namespace web_message_fixture;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(false)
int main(){
    Roundtrip r;Ticket t;Source source{true,"zbox-test://package",1};
    const auto dirty=R"({"id":"1","method":"lifecycle.setDirty","value":true})";
    CHECK(r.Navigate(1));CHECK(!r.Submit({false,source.origin,1},dirty,t));
    CHECK(r.Submit(source,dirty,t));CHECK(t.ok);CHECK(r.Complete(t));CHECK(!r.Complete(t));
    CHECK(r.Submit(source,R"({"id":"2","method":"clipboard.writeText","value":"synthetic"})",t));CHECK(!t.ok);CHECK(r.Complete(t));
    CHECK(r.Submit(source,R"({"id":"3","method":"lifecycle.setDirty","value":false})",t));CHECK(r.Cancel(t));CHECK(!r.Complete(t));
    CHECK(r.Submit(source,R"({"id":"4","method":"lifecycle.setDirty","value":false})",t));CHECK(r.Navigate(2));CHECK(!r.Complete(t));
    source.generation=2;CHECK(r.Submit(source,dirty,t));r.Exit();CHECK(!r.Complete(t));CHECK(!r.Submit(source,dirty,t));
    std::puts("PASS simulated endpoint roundtrip and cancellation");return 0;
}
