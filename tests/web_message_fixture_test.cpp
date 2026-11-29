#include "web_message_fixture.hpp"
#include <cstdio>
#include <string>
using namespace web_message_fixture;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}} while(false)
int main(){
    Validator v;Request out;Source good{true,"zbox-test://package",1};
    const std::string valid=R"({"id":"1","method":"lifecycle.setDirty","value":true})";
    CHECK(!v.Admit(good,valid,out));CHECK(v.Start(1));CHECK(!v.Start(1));
    CHECK(!v.Admit({false,good.origin,1},valid,out));CHECK(!v.Admit({true,"https://evil.invalid",1},valid,out));CHECK(!v.Admit({true,good.origin,2},valid,out));
    CHECK(!v.Admit(good,R"({"id":"1","id":"2","method":"lifecycle.setDirty","value":true})",out));
    CHECK(!v.Admit(good,R"({"id":"1","method":"lifecycle.setDirty","value":1})",out));
    CHECK(!v.Admit(good,R"({"id":"1","method":"unknown","value":true})",out));
    CHECK(!v.Admit(good,R"({"id":"a","method":"lifecycle.setDirty","value":true})",out));
    CHECK(!v.Admit(good,"{\"id\":\""+std::string(129,'1')+"\",\"method\":\"lifecycle.setDirty\",\"value\":true}",out));
    CHECK(!v.Admit(good,R"({"id":"1","method":"lifecycle.setDirty","value":true,"extra":0})",out));
    CHECK(!v.Admit(good,"{\"id\":\"1\",\"method\":\"clipboard.writeText\",\"value\":\""+std::string(1,static_cast<char>(0xff))+"\"}",out));
    CHECK(!v.Admit(good,std::string(8193,' '),out));
    CHECK(v.Admit(good,valid,out));CHECK(out.id=="1"&&out.dirty);CHECK(!v.Admit(good,valid,out));
    CHECK(!v.Finish(2,"1"));CHECK(v.Cancel(1,"1"));CHECK(!v.Finish(1,"1"));CHECK(!v.Admit(good,valid,out));
    CHECK(v.Admit(good,R"({"id":"2","method":"clipboard.writeText","value":"synthetic"})",out));CHECK(out.method=="clipboard.writeText");
    CHECK(!v.Admit(good,"{\"id\":\"3\",\"method\":\"clipboard.writeText\",\"value\":\""+std::string(4097,'x')+"\"}",out));
    CHECK(v.Start(2));CHECK(!v.Finish(1,"2"));good.generation=2;CHECK(v.Admit(good,valid,out));v.Close();CHECK(!v.Finish(2,"1"));CHECK(!v.Admit(good,valid,out));
    CHECK(v.Start(3));good.generation=3;
    for(int i=0;i<32;i++){auto j="{\"id\":\""+std::to_string(i)+"\",\"method\":\"lifecycle.setDirty\",\"value\":false}";CHECK(v.Admit(good,j,out));}
    CHECK(!v.Admit(good,R"({"id":"99","method":"lifecycle.setDirty","value":false})",out));
    CHECK(v.Finish(3,"0"));CHECK(v.Admit(good,R"({"id":"99","method":"lifecycle.setDirty","value":false})",out));
    CHECK(v.Start(4));good.generation=4;
    CHECK(!v.Admit(good,R"({"id":"1","method":"lifecycle.setDirty","value":{"x":true,"x":false}})",out));
    CHECK(!v.Admit(good,R"({"id":"1","method":"clipboard.writeText","value":["x"]})",out));
    CHECK(!v.Admit(good,"{\"id\":\"1\",\"method\":\"lifecycle.setDirty\",\"value\":"+std::string(1000,'[')+"true"+std::string(1000,']')+"}",out));
    const std::string prefix="{\"id\":\"4\",\"method\":\"clipboard.writeText\",\"value\":\"";
    std::string multibyte;for(int i=0;i<2048;i++)multibyte+="\xc3\xa9";
    CHECK(v.Admit(good,prefix+multibyte+"\"}",out));CHECK(v.Finish(4,"4"));
    CHECK(!v.Admit(good,"{\"id\":\"5\",\"method\":\"clipboard.writeText\",\"value\":\""+multibyte+"x\"}",out));
    CHECK(!v.Admit(good,"{\"id\":\"5\",\"method\":\"clipboard.writeText\",\"value\":\"\xc3\"}",out));
    CHECK(v.Admit(good,R"({"id":"6","method":"lifecycle.setDirty","value":true})",out));
    CHECK(v.Cancel(4,"6"));CHECK(!v.Finish(4,"6"));CHECK(!v.Admit(good,R"({"id":"6","method":"lifecycle.setDirty","value":false})",out));
    CHECK(v.Start(5));good.generation=5;
    CHECK(!v.Finish(4,"6"));CHECK(!v.Admit({false,good.origin,5},valid,out));
    CHECK(v.Admit(good,valid,out));CHECK(v.Finish(5,"1"));
    for(int i=2;i<=256;i++){auto j="{\"id\":\""+std::to_string(i)+"\",\"method\":\"lifecycle.setDirty\",\"value\":false}";CHECK(v.Admit(good,j,out));CHECK(v.Finish(5,std::to_string(i)));}
    CHECK(!v.Admit(good,R"({"id":"257","method":"lifecycle.setDirty","value":false})",out));
    CHECK(v.Start(6));good.generation=6;CHECK(v.Admit(good,valid,out));v.Close();CHECK(!v.Cancel(6,"1"));CHECK(!v.Start(6));
    std::puts("PASS synthetic web message validation");return 0;
}
