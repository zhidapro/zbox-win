#include "web_message_fixture.hpp"
#include "yyjson.h"
#include <memory>

namespace web_message_fixture {
namespace {
using Doc=std::unique_ptr<yyjson_doc,decltype(&yyjson_doc_free)>;
std::string_view Text(yyjson_val* v) {return yyjson_is_str(v)?std::string_view(yyjson_get_str(v),yyjson_get_len(v)):std::string_view{};}
bool Id(std::string_view id) {
    if(id.empty()||id.size()>128)return false;
    for(unsigned char c:id)if(c<'0'||c>'9')return false;
    return true;
}
}
bool Validator::Start(uint64_t generation) {
    if(!generation || generation<=generation_)return false;
    generation_=generation;active_=true;seen_.clear();pending_.clear();return true;
}
void Validator::Close(){active_=false;pending_.clear();}
bool Validator::Admit(const Source& source,std::string_view json,Request& out) {
    if(!active_||!source.mainFrame||source.origin!="zbox-test://package"||source.generation!=generation_||json.empty()||json.size()>8192||pending_.size()>=32||seen_.size()>=256)return false;
    Doc doc(yyjson_read(json.data(),json.size(),0),yyjson_doc_free);
    auto* root=doc?yyjson_doc_get_root(doc.get()):nullptr;
    if(!yyjson_is_obj(root)||yyjson_obj_size(root)!=3)return false;
    yyjson_val *key,*value,*id=nullptr,*method=nullptr,*argument=nullptr;
    size_t i,count;
    yyjson_obj_foreach(root,i,count,key,value) {
        const auto name=Text(key);
        if(name=="id"&&!id)id=value;
        else if(name=="method"&&!method)method=value;
        else if(name=="value"&&!argument)argument=value;
        else return false;
    }
    if(!yyjson_is_str(id)||!yyjson_is_str(method))return false;
    auto idText=Text(id),methodText=Text(method);
    if(!Id(idText)||seen_.count(std::string(idText)))return false;
    Request candidate{std::string(idText),std::string(methodText),false};
    if(methodText=="lifecycle.setDirty") {
        if(!yyjson_is_bool(argument))return false;
        candidate.dirty=yyjson_get_bool(argument);
    } else if(methodText=="clipboard.writeText") {
        // Fixture only checks shape; caller must always reject this operation.
        if(!yyjson_is_str(argument)||yyjson_get_len(argument)>4096)return false;
    } else return false;
    seen_.insert(candidate.id);pending_.insert(candidate.id);out=std::move(candidate);return true;
}
bool Validator::Finish(uint64_t generation,std::string_view id){
    return active_&&generation==generation_&&pending_.erase(std::string(id))==1;
}
}
