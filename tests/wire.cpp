#include "plugin_wire.hpp"
#include <fstream>
#include <functional>
#include <iostream>

using namespace zbox;
namespace {
void Require(bool value) { if(!value) throw std::runtime_error("assertion failed"); }
std::string Read(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary);Require(bool(file));return {std::istreambuf_iterator<char>(file),{}};
}
template<class F> void Reject(F action,const std::string& code) {
    try { action(); }
    catch(const WireError& e){if(e.code==code)return;throw std::runtime_error("expected "+code+", got "+e.code);}
    catch(const ManifestError& e){if(e.code==code)return;throw std::runtime_error("expected "+code+", got "+e.code);}
    throw std::runtime_error("expected rejection "+code);
}
PluginManifest Manifest() {
    PluginManifest manifest;manifest.id="example.wire";manifest.runtime="native";
    PluginAction open;open.id="open";
    PluginAction echo;echo.id="echo";echo.agentCallable=true;echo.input={{"text",{"文本",true}},{"mode",{"模式",false}}};echo.output={{"text","文本"}};
    manifest.actions={open,echo};return manifest;
}
ControlMessage Decode(const std::string& bytes) { ControlMessageDecoder d;auto messages=d.Append(bytes);d.Finish();Require(messages.size()==1);return messages[0]; }
std::string Replace(std::string text,const std::string& before,const std::string& after) { auto p=text.find(before);Require(p!=std::string::npos);text.replace(p,before.size(),after);return text; }
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2){std::cerr<<"fixture directory required\n";return 2;}
    int passed=0,failed=0;
    auto test=[&](const std::string& name,const std::function<void()>& action){try{action();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cerr<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
    const std::filesystem::path fixtures=argv[1];const auto manifest=Manifest();
    const PluginInvocation request{1,"req-1","example.wire","echo",{{"text","你好 / \"世界\"\n😀"}}};
    const PluginActionResult success{1,"req-1","example.wire","echo",true,request.arguments,{},{}};
    const ControlMessage base{1,"req-1","echo",request.arguments};
    const std::string minimal="{\"version\":1,\"id\":\"\",\"action\":\"\",\"values\":{}}\n";
    test("fixed control samples match Mac source fields",[&]{ControlMessageDecoder d;auto messages=d.Append(Read(fixtures/L"messages.jsonl"));d.Finish();Require(messages.size()==6&&messages[0].action=="ready"&&messages[1].values.at("language")=="zh"&&messages[2]==base&&messages[5].action=="stop");for(const auto& m:messages)Require(Decode(EncodeControlMessage(m))==m);});
    test("fixed invocation matches independent expected object",[&]{auto r=DecodePluginInvocation(Read(fixtures/L"invocation.json"),manifest,true);Require(r.requestID==request.requestID&&r.pluginID==request.pluginID&&r.action==request.action&&r.arguments==request.arguments);});
    test("fixed success result",[&]{auto r=DecodePluginActionResult(Read(fixtures/L"result-success.json"),manifest,request);Require(r.ok&&r.values==request.arguments&&!r.code&&!r.message);});
    test("fixed error result",[&]{auto r=DecodePluginActionResult(Read(fixtures/L"result-error.json"),manifest,request);Require(!r.ok&&r.values.empty()&&r.code=="unavailable"&&r.message=="暂不可用");});
    test("escaped duplicate key fixture rejected",[&]{Reject([&]{Decode(Read(fixtures/L"duplicate-key.json"));},"duplicate_key");});
    test("undeclared output fixture rejected",[&]{Reject([&]{DecodePluginActionResult(Read(fixtures/L"undeclared-output.json"),manifest,request);},"undeclared_output");});
    test("every split position including UTF8 and escape bytes",[&]{auto wire=EncodeControlMessage(base);for(size_t split=0;split<=wire.size();++split){ControlMessageDecoder d;auto a=d.Append(std::string_view(wire).substr(0,split));auto b=d.Append(std::string_view(wire).substr(split));a.insert(a.end(),b.begin(),b.end());d.Finish();Require(a.size()==1&&a[0]==base);}});
    test("one byte chunks",[&]{auto wire=EncodeControlMessage(base);ControlMessageDecoder d;std::vector<ControlMessage> all;for(char c:wire){auto batch=d.Append(std::string_view(&c,1));all.insert(all.end(),batch.begin(),batch.end());}d.Finish();Require(all.size()==1&&all[0]==base);});
    test("coalesced frames and partial tail",[&]{auto wire=EncodeControlMessage(base);ControlMessageDecoder d;auto batch=d.Append(wire+wire+wire.substr(0,10));Require(batch.size()==2&&d.PendingBytes()==10);Require(d.Append(wire.substr(10)).at(0)==base);d.Finish();});
    test("largest minimal-frame batch within chunk bound",[&]{std::string batch;while(batch.size()+minimal.size()<=ControlMessageLimit)batch+=minimal;ControlMessageDecoder d;Require(d.Append(batch).size()==batch.size()/minimal.size());d.Finish();});
    test("empty append and clean EOF are stable",[]{ControlMessageDecoder d;Require(d.Append("").empty());d.Finish();d.Finish();Reject([&]{d.Append("");},"stream_finished");});
    test("incomplete EOF poisons decoder",[&]{ControlMessageDecoder d;d.Append("{");Reject([&]{d.Finish();},"incomplete_frame");Require(d.PendingBytes()==0);Reject([&]{d.Append(minimal);},"stream_failed");Reject([&]{d.Finish();},"stream_failed");});
    test("valid JSON without LF is incomplete",[&]{auto wire=EncodeControlMessage(base);wire.pop_back();ControlMessageDecoder d;Require(d.Append(wire).empty());Reject([&]{d.Finish();},"incomplete_frame");});
    test("empty and whitespace frames rejected",[]{Reject([]{Decode("\n");},"invalid_json");Reject([]{Decode(" \t\r\n");},"invalid_json");});
    test("CRLF accepted and CR counts in JSON byte budget",[&]{auto wire=EncodeControlMessage(base);wire.insert(wire.size()-1,"\r");Require(Decode(wire)==base);});
    test("65536 JSON bytes plus separate LF accepted",[]{ControlMessage m{1,"i","a",{{"x",""}}};auto overhead=EncodeControlMessage(m).size()-1;m.values["x"]=std::string(ControlMessageLimit-overhead,'x');auto wire=EncodeControlMessage(m);Require(wire.size()==ControlMessageLimit+1);ControlMessageDecoder d;Require(d.Append(std::string_view(wire).substr(0,ControlMessageLimit)).empty());Require(d.PendingBytes()==ControlMessageLimit);Require(d.Append("\n").at(0)==m);d.Finish();});
    test("one oversized input chunk rejected before buffering",[]{ControlMessageDecoder d;Reject([&]{d.Append(std::string(ControlMessageLimit+1,'x'));},"chunk_oversized");Require(d.PendingBytes()==0);Reject([&]{d.Append("\n");},"stream_failed");});
    test("accumulated frame limit checked before append",[]{ControlMessageDecoder d;d.Append(std::string(ControlMessageLimit,' '));Reject([&]{d.Append(" \n");},"oversized");Require(d.PendingBytes()==0);});
    test("encoder rejects one excess JSON byte",[]{ControlMessage m{1,"i","a",{{"x",""}}};auto overhead=EncodeControlMessage(m).size()-1;m.values["x"]=std::string(ControlMessageLimit-overhead+1,'x');Reject([&]{EncodeControlMessage(m);},"oversized");});
    test("escape expansion is included in send budget",[]{ControlMessage m{1,"i","a",{{"x",std::string(12000,'\1')}}};Reject([&]{EncodeControlMessage(m);},"oversized");});
    test("all JSON control bytes escaped with no raw LF inside frame",[]{std::string chars;for(char c=0;c<32;++c)chars+=c;ControlMessage m{1,"i","a",{{"x",chars+"/\\\""}}};auto wire=EncodeControlMessage(m);Require(wire.find('\n')==wire.size()-1&&Decode(wire)==m);Require(wire.find("\\/")!=std::string::npos);});
    test("UTF8 bytes not character count bound encoding",[]{ControlMessage m{1,"i","a",{{"x",""}}};for(int i=0;i<22000;++i)m.values["x"]+="中";Reject([&]{EncodeControlMessage(m);},"oversized");});
    for(const auto& bytes:std::vector<std::string>{"\xc0\xaf","\xed\xa0\x80","\xf4\x90\x80\x80","\xe4\xb8"}) test("malformed UTF8 rejected both directions",[&,bytes]{ControlMessage m{1,"i","a",{{"x",bytes}}};Reject([&]{EncodeControlMessage(m);},"invalid_utf8");Reject([&]{Decode("{\"version\":1,\"id\":\""+bytes+"\",\"action\":\"a\",\"values\":{}}\n");},"invalid_utf8");});
    const std::vector<std::pair<std::string,std::string>> badFrames={
        {"not-json\n","invalid_json"},{"[]\n","expected_object"},{"null\n","expected_object"},
        {"{\"version\":2,\"id\":\"i\",\"action\":\"a\",\"values\":{}}\n","incompatible_protocol"},
        {"{\"version\":true,\"id\":\"i\",\"action\":\"a\",\"values\":{}}\n","incompatible_protocol"},
        {"{\"version\":1.0,\"id\":\"i\",\"action\":\"a\",\"values\":{}}\n","incompatible_protocol"},
        {"{\"id\":\"i\",\"action\":\"a\",\"values\":{}}\n","incompatible_protocol"},
        {"{\"version\":1,\"action\":\"a\",\"values\":{}}\n","expected_string"},
        {"{\"version\":1,\"id\":null,\"action\":\"a\",\"values\":{}}\n","expected_string"},
        {"{\"version\":1,\"id\":\"i\",\"action\":3,\"values\":{}}\n","expected_string"},
        {"{\"version\":1,\"id\":\"i\",\"action\":\"a\",\"values\":[]}\n","expected_object"},
        {"{\"version\":1,\"id\":\"i\",\"action\":\"a\",\"values\":{\"x\":true}}\n","expected_string"},
        {"{\"version\":1,\"id\":\"i\",\"action\":\"a\",\"values\":{\"x\":\"a\",\"x\":\"b\"}}\n","duplicate_key"},
        {"{\"version\":1,\"id\":\"\\ud800\",\"action\":\"a\",\"values\":{}}\n","invalid_json"},
        {"{\"version\":1,\"id\":\"i\",\"action\":\"a\",\"values\":{},}\n","invalid_json"}
    };
    for(size_t i=0;i<badFrames.size();++i)test("malformed frame "+std::to_string(i),[&,i]{ControlMessageDecoder d;Reject([&]{d.Append(badFrames[i].first);},badFrames[i].second);Reject([&]{d.Append(minimal);},"stream_failed");});
    test("BOM and unescaped NUL rejected",[&]{Reject([&]{Decode(std::string("\xef\xbb\xbf")+minimal);},"invalid_json");auto wire=Replace(minimal,"\"id\":\"\"",std::string("\"id\":\"")+char(0)+"\"");Reject([&]{Decode(wire);},"invalid_json");});
    test("surrogate escape pair decodes to UTF8",[&]{auto wire=Replace(minimal,"\"id\":\"\"","\"id\":\"\\ud83d\\ude00\"");Require(Decode(wire).id=="😀");});
    test("unknown fields ignored but duplicate nested keys rejected",[&]{auto wire=Replace(minimal,"\"values\":{}","\"values\":{},\"future\":{\"key\":1}");Require(Decode(wire).id.empty());wire=Replace(wire,"\"key\":1","\"key\":1,\"key\":2");Reject([&]{Decode(wire);},"duplicate_key");});
    test("valid prefix of malformed batch is not returned",[&]{ControlMessageDecoder d;Reject([&]{d.Append(minimal+"bad\n");},"invalid_json");Require(d.PendingBytes()==0);Reject([&]{d.Append(minimal);},"stream_failed");});
    test("deep unknown value rejected at parser depth budget",[&]{auto wire=Replace(minimal,"\"values\":{}","\"values\":{},\"future\":"+std::string(40,'[')+"0"+std::string(40,']'));Reject([&]{Decode(wire);},"invalid_json");});
    test("deterministic invocation encoding has string arguments",[&]{auto wire=EncodePluginInvocation(request,manifest,true);Require(wire.find("\\/")!=std::string::npos&&wire.find("\"arguments\":{")!=std::string::npos);Require(DecodePluginInvocation(wire,manifest,true).arguments==request.arguments);});
    test("invocation encoded 64511 accepted and 64512 rejected",[&]{auto r=request;r.arguments["text"]="";auto overhead=EncodePluginInvocation(r,manifest,false).size();r.arguments["text"]=std::string(InvocationEncodedLimit-1-overhead,'a');Require(EncodePluginInvocation(r,manifest,false).size()==InvocationEncodedLimit-1);r.arguments["text"]+='a';Reject([&]{EncodePluginInvocation(r,manifest,false);},"invocation_oversized");});
    test("received invocation checked after escape expansion",[&]{auto r=request;r.arguments["text"]=std::string(33000,'/');std::string json="{\"protocolVersion\":1,\"requestID\":\"req-1\",\"pluginID\":\"example.wire\",\"action\":\"echo\",\"arguments\":{\"text\":\""+r.arguments["text"]+"\"}}";Reject([&]{DecodePluginInvocation(json,manifest,false);},"oversized");});
    test("request ID byte boundary",[&]{auto r=request;r.requestID=std::string(128,'x');EncodePluginInvocation(r,manifest,false);r.requestID+='x';Reject([&]{EncodePluginInvocation(r,manifest,false);},"invalid_request_id");r.requestID="";Reject([&]{EncodePluginInvocation(r,manifest,false);},"invalid_request_id");});
    test("wrong plugin and action rejected",[&]{auto r=request;r.pluginID="example.other";Reject([&]{EncodePluginInvocation(r,manifest,false);},"wrong_plugin");r=request;r.action="stop";Reject([&]{EncodePluginInvocation(r,manifest,false);},"undeclared_action");});
    test("required and unknown input checked",[&]{auto r=request;r.arguments.clear();Reject([&]{EncodePluginInvocation(r,manifest,false);},"missing_argument");r=request;r.arguments["extra"]="x";Reject([&]{EncodePluginInvocation(r,manifest,false);},"unknown_argument");});
    test("agent policy reused without conflating requiresUI",[&]{auto r=request;r.action="open";r.arguments.clear();EncodePluginInvocation(r,manifest,false);Reject([&]{EncodePluginInvocation(r,manifest,true);},"not_agent_callable");Require(manifest.actions[1].requiresUI);EncodePluginInvocation(request,manifest,true);});
    test("invocation field types and duplicates rejected",[&]{auto json=EncodePluginInvocation(request,manifest,false);Reject([&]{DecodePluginInvocation(Replace(json,"\"protocolVersion\":1","\"protocolVersion\":1,\"protocolVersion\":1"),manifest,false);},"duplicate_key");Reject([&]{DecodePluginInvocation(Replace(json,"\"arguments\":{","\"arguments\":null,\"unused\":{"),manifest,false);},"expected_object");});
    test("invocation unknown fields do not become arguments",[&]{auto json=EncodePluginInvocation(request,manifest,false);json.insert(1,"\"future\":true,");Require(DecodePluginInvocation(json,manifest,false).arguments==request.arguments);});
    test("oversized raw invocation rejected before JSON parse",[&]{Reject([&]{DecodePluginInvocation(std::string(ControlMessageLimit+1,' '),manifest,false);},"oversized");});
    test("result success roundtrip and omitted optionals",[&]{auto json=EncodePluginActionResult(success,manifest,request);Require(json.find("\"code\"")==std::string::npos&&DecodePluginActionResult(json,manifest,request).values==success.values);});
    test("result nullable optionals are accepted",[&]{auto json=EncodePluginActionResult(success,manifest,request);json.insert(1,"\"code\":null,\"message\":null,");auto r=DecodePluginActionResult(json,manifest,request);Require(!r.code&&!r.message);});
    test("result status must agree with code presence",[&]{auto r=success;r.code="";Reject([&]{EncodePluginActionResult(r,manifest,request);},"result_status");r=success;r.ok=false;Reject([&]{EncodePluginActionResult(r,manifest,request);},"result_status");r.code="";Require(!DecodePluginActionResult(EncodePluginActionResult(r,manifest,request),manifest,request).ok);});
    test("optional success explanation matches Codable initializer",[&]{auto r=success;r.message="说明";Require(DecodePluginActionResult(EncodePluginActionResult(r,manifest,request),manifest,request).message==r.message);});
    for(int field=0;field<3;++field)test("result request correlation "+std::to_string(field),[&,field]{auto r=success;if(field==0)r.requestID="other";if(field==1)r.pluginID="example.other";if(field==2)r.action="open";Reject([&]{EncodePluginActionResult(r,manifest,request);},"result_mismatch");});
    test("result version and boolean are strict",[&]{auto r=success;r.protocolVersion=2;Reject([&]{EncodePluginActionResult(r,manifest,request);},"incompatible_protocol");auto json=EncodePluginActionResult(success,manifest,request);Reject([&]{DecodePluginActionResult(Replace(json,"\"ok\":true","\"ok\":1"),manifest,request);},"expected_boolean");});
    test("unknown output rejected even in failure result",[&]{auto r=success;r.values={{"other","x"}};Reject([&]{EncodePluginActionResult(r,manifest,request);},"undeclared_output");r.ok=false;r.code="failed";Reject([&]{EncodePluginActionResult(r,manifest,request);},"undeclared_output");});
    test("output declaration does not imply required outputs",[&]{auto r=success;r.values.clear();EncodePluginActionResult(r,manifest,request);});
    test("result exact 65536 bytes and one excess byte",[&]{auto r=success;r.values["text"]="";auto overhead=EncodePluginActionResult(r,manifest,request).size();r.values["text"]=std::string(ControlMessageLimit-overhead,'r');auto json=EncodePluginActionResult(r,manifest,request);Require(json.size()==ControlMessageLimit&&DecodePluginActionResult(json,manifest,request).values==r.values);r.values["text"]+='r';Reject([&]{EncodePluginActionResult(r,manifest,request);},"oversized");});
    test("result optional fields enforce UTF8 and encoded budget",[&]{auto r=success;r.message="\xff";Reject([&]{EncodePluginActionResult(r,manifest,request);},"invalid_utf8");r.message=std::string(ControlMessageLimit,'x');Reject([&]{EncodePluginActionResult(r,manifest,request);},"oversized");});
    test("native request mapping uses declared action directly",[&]{auto m=NativeActionMessage(request,manifest,true);Require(m==base&&m.action!="action.invoke");});
    test("native success reply uses pending request identity",[&]{auto reply=base;reply.action="action.completed";auto r=NativeActionReply(reply,manifest,request);Require(r.ok&&r.requestID==request.requestID&&r.values==request.arguments);});
    for(auto action:{"error","cancelled"})test(std::string("native failure mapping ")+action,[&,action]{ControlMessage reply{1,request.requestID,action,{}};auto r=NativeActionReply(reply,manifest,request);Require(!r.ok&&r.code=="action_failed"&&r.message=="轻应用动作未完成。"&&r.values.empty());reply.values={{"code","cancelled"},{"message","保留内容"}};r=NativeActionReply(reply,manifest,request);Require(r.code=="cancelled"&&r.message=="保留内容");});
    test("native wrong reply ID and undeclared values refused",[&]{auto reply=base;reply.id="other";Reject([&]{NativeActionReply(reply,manifest,request);},"result_mismatch");reply=base;reply.values["extra"]="x";Reject([&]{NativeActionReply(reply,manifest,request);},"undeclared_output");});
    test("Web container reuses the action wire",[&]{auto m=manifest;m.runtime="web";Require(NativeActionMessage(request,m,false).action==request.action);Require(NativeActionReply(base,m,request).ok);});
    std::cout<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}
