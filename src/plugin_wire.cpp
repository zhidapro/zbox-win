#include "plugin_wire.hpp"
#include "yyjson.h"
#include <windows.h>
#include <algorithm>
#include <set>

namespace zbox {
WireError::WireError(std::string reason,std::string location)
    :std::runtime_error(reason+": "+location),code(std::move(reason)),field(std::move(location)) {}
namespace {
using Value=yyjson_val;
[[noreturn]] void Fail(const char* code,const char* field="message") { throw WireError(code,field); }
void Utf8(std::string_view text) {
    if(text.size()>ControlMessageLimit) Fail("oversized");
    if(!text.empty()&&!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0)) Fail("invalid_utf8");
}
// Keep the existing reader-only yyjson build; the small writer checks before
// every append, including escape expansion, instead of allocating then measuring.
struct Writer {
    std::string text;
    void Add(std::string_view part) {
        if(part.size()>ControlMessageLimit-text.size()) Fail("oversized");
        text.append(part);
    }
    void String(std::string_view value) {
        Utf8(value); Add("\"");
        const char* hex="0123456789abcdef";
        for(unsigned char c:value) {
            switch(c) {
            case '"': Add("\\\""); break; case '\\': Add("\\\\"); break;
            case '/': Add("\\/"); break; // Compatible with default JSONEncoder escaping.
            case '\b': Add("\\b"); break; case '\f': Add("\\f"); break;
            case '\n': Add("\\n"); break; case '\r': Add("\\r"); break; case '\t': Add("\\t"); break;
            default:
                if(c<32) { char escaped[]={'\\','u','0','0',hex[c>>4],hex[c&15]}; Add(std::string_view(escaped,6)); }
                else { char byte=static_cast<char>(c); Add(std::string_view(&byte,1)); }
            }
        }
        Add("\"");
    }
    void Map(const std::map<std::string,std::string>& values) {
        Add("{"); bool first=true;
        for(const auto& [key,value]:values) { if(!first) Add(","); first=false; String(key); Add(":"); String(value); }
        Add("}");
    }
};
void UniqueKeys(Value* value) {
    size_t i,count; Value *key,*child;
    if(yyjson_is_obj(value)) {
        std::set<std::string> seen;
        yyjson_obj_foreach(value,i,count,key,child) {
            if(!seen.emplace(yyjson_get_str(key),yyjson_get_len(key)).second) Fail("duplicate_key");
            UniqueKeys(child);
        }
    } else if(yyjson_is_arr(value)) { yyjson_arr_foreach(value,i,count,child) UniqueKeys(child); }
}
struct Json {
    yyjson_doc* doc=nullptr;
    explicit Json(std::string_view text) {
        Utf8(text);
        doc=yyjson_read(text.data(),text.size(),0); if(!doc) Fail("invalid_json");
        try { if(!yyjson_is_obj(Root())) Fail("expected_object"); UniqueKeys(Root()); }
        catch(...) { yyjson_doc_free(doc); doc=nullptr; throw; }
    }
    ~Json(){yyjson_doc_free(doc);} Value* Root() const { return yyjson_doc_get_root(doc); }
};
std::string Text(Value* value,const char* field) {
    if(!yyjson_is_str(value)) Fail("expected_string",field);
    return {yyjson_get_str(value),yyjson_get_len(value)};
}
std::string Text(Value* object,const char* key,const char* field) { return Text(yyjson_obj_get(object,key),field); }
void Version(Value* object,const char* field) {
    auto v=yyjson_obj_get(object,field);
    if(!yyjson_is_int(v)||yyjson_get_sint(v)!=1) Fail("incompatible_protocol",field);
}
std::map<std::string,std::string> Map(Value* value,const char* field) {
    if(!yyjson_is_obj(value)) Fail("expected_object",field);
    std::map<std::string,std::string> result; size_t i,count; Value *key,*child;
    yyjson_obj_foreach(value,i,count,key,child) result.emplace(Text(key,field),Text(child,field));
    return result;
}
std::optional<std::string> Optional(Value* object,const char* key) {
    auto value=yyjson_obj_get(object,key); if(!value||yyjson_is_null(value)) return {};
    return Text(value,key);
}
ControlMessage DecodeMessage(std::string_view bytes) {
    Json json(bytes); auto object=json.Root(); Version(object,"version");
    return {1,Text(object,"id","id"),Text(object,"action","action"),Map(yyjson_obj_get(object,"values"),"values")};
}
std::string InvocationJSON(const PluginInvocation& request) {
    if(request.protocolVersion!=1) Fail("incompatible_protocol","protocolVersion");
    Writer w; w.Add("{\"protocolVersion\":1,\"requestID\":");w.String(request.requestID);
    w.Add(",\"pluginID\":");w.String(request.pluginID);w.Add(",\"action\":");w.String(request.action);
    w.Add(",\"arguments\":");w.Map(request.arguments);w.Add("}");
    if(w.text.size()>=InvocationEncodedLimit) Fail("invocation_oversized");return std::move(w.text);
}
void ResultDeclaration(const PluginActionResult& result,const PluginManifest& manifest,const PluginInvocation& request) {
    // Reuse the request declaration rules; authorization and pending-request ownership
    // remain the future runtime's responsibility, not a claim based on self-reported IDs.
    EncodePluginInvocation(request,manifest,false);
    if(result.protocolVersion!=1) Fail("incompatible_protocol","protocolVersion");
    if(result.requestID!=request.requestID||result.pluginID!=request.pluginID||result.action!=request.action) Fail("result_mismatch");
    if(result.ok==result.code.has_value()) Fail("result_status");
    auto action=std::find_if(manifest.actions.begin(),manifest.actions.end(),[&](const auto& a){return a.id==request.action;});
    for(const auto& [key,value]:result.values) { (void)value;if(!action->output.contains(key)) Fail("undeclared_output"); }
}
}
std::string EncodeControlMessage(const ControlMessage& message) {
    if(message.version!=1) Fail("incompatible_protocol","version");
    Writer w;w.Add("{\"version\":1,\"id\":");w.String(message.id);w.Add(",\"action\":");w.String(message.action);
    w.Add(",\"values\":");w.Map(message.values);w.Add("}");
    w.text.push_back('\n');return std::move(w.text); // LF deliberately outside JSON budget.
}
std::vector<ControlMessage> ControlMessageDecoder::Append(std::string_view bytes) {
    if(failed_) Fail("stream_failed");if(finished_) Fail("stream_finished");
    try {
        if(bytes.size()>ControlMessageLimit) Fail("chunk_oversized");
        std::vector<ControlMessage> result;
        while(!bytes.empty()) {
            auto end=bytes.find('\n');auto length=end==std::string_view::npos?bytes.size():end;
            if(length>ControlMessageLimit-pending_.size()) Fail("oversized");
            pending_.append(bytes.substr(0,length));bytes.remove_prefix(length);
            if(end==std::string_view::npos) break;
            // A valid Message uses at least 42 JSON bytes. A 64 KiB chunk plus
            // one pending frame cannot reach this defensive bound.
            if(result.size()>=2048) Fail("too_many_messages");
            result.push_back(DecodeMessage(pending_));pending_.clear();bytes.remove_prefix(1);
        }
        return result;
    } catch(...) { failed_=true;pending_.clear();throw; }
}
void ControlMessageDecoder::Finish() {
    if(failed_) Fail("stream_failed");if(finished_) return;
    if(!pending_.empty()) {failed_=true;pending_.clear();Fail("incomplete_frame");}
    finished_=true;
}
std::string EncodePluginInvocation(const PluginInvocation& request,const PluginManifest& manifest,bool forAgent) {
    // Encode before the existing validator so oversized caller strings cannot
    // trigger wide-string allocations before the encoded budget is enforced.
    auto text=InvocationJSON(request);ValidatePluginInvocation(manifest,request,forAgent);return text;
}
PluginInvocation DecodePluginInvocation(std::string_view bytes,const PluginManifest& manifest,bool forAgent) {
    Json json(bytes);auto object=json.Root();Version(object,"protocolVersion");
    PluginInvocation request{1,Text(object,"requestID","requestID"),Text(object,"pluginID","pluginID"),Text(object,"action","action"),Map(yyjson_obj_get(object,"arguments"),"arguments")};
    EncodePluginInvocation(request,manifest,forAgent);return request;
}
std::string EncodePluginActionResult(const PluginActionResult& result,const PluginManifest& manifest,const PluginInvocation& request) {
    if(result.protocolVersion!=1) Fail("incompatible_protocol","protocolVersion");
    Writer w;w.Add("{\"protocolVersion\":1,\"requestID\":");w.String(result.requestID);
    w.Add(",\"pluginID\":");w.String(result.pluginID);w.Add(",\"action\":");w.String(result.action);
    w.Add(",\"ok\":");w.Add(result.ok?"true":"false");w.Add(",\"values\":");w.Map(result.values);
    if(result.code){w.Add(",\"code\":");w.String(*result.code);}if(result.message){w.Add(",\"message\":");w.String(*result.message);}w.Add("}");
    ResultDeclaration(result,manifest,request);return std::move(w.text);
}
PluginActionResult DecodePluginActionResult(std::string_view bytes,const PluginManifest& manifest,const PluginInvocation& request) {
    Json json(bytes);auto object=json.Root();Version(object,"protocolVersion");
    auto ok=yyjson_obj_get(object,"ok");if(!yyjson_is_bool(ok)) Fail("expected_boolean","ok");
    PluginActionResult result{1,Text(object,"requestID","requestID"),Text(object,"pluginID","pluginID"),Text(object,"action","action"),yyjson_get_bool(ok),Map(yyjson_obj_get(object,"values"),"values"),Optional(object,"code"),Optional(object,"message")};
    EncodePluginActionResult(result,manifest,request);return result;
}
ControlMessage NativeActionMessage(const PluginInvocation& request,const PluginManifest& manifest,bool forAgent) {
    if(manifest.runtime!="native"&&manifest.runtime!="web") Fail("unsupported_runtime");EncodePluginInvocation(request,manifest,forAgent);
    ControlMessage message{1,request.requestID,request.action,request.arguments};EncodeControlMessage(message);return message;
}
PluginActionResult NativeActionReply(const ControlMessage& response,const PluginManifest& manifest,const PluginInvocation& request) {
    if(manifest.runtime!="native"&&manifest.runtime!="web") Fail("unsupported_runtime");EncodeControlMessage(response);
    if(response.id!=request.requestID) Fail("result_mismatch");
    const bool failed=response.action=="error"||response.action=="cancelled";
    PluginActionResult result{1,request.requestID,request.pluginID,request.action,!failed,{},{},{}};
    if(failed) {
        auto code=response.values.find("code"),message=response.values.find("message");
        result.code=code==response.values.end()?"action_failed":code->second;
        result.message=message==response.values.end()?"轻应用动作未完成。":message->second;
    } else result.values=response.values;
    EncodePluginActionResult(result,manifest,request);return result;
}
}
