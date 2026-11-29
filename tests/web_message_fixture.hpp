#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <string_view>

// Isolated synthetic model, not connected to WebView2 or product runtime.
namespace web_message_fixture {
struct Source { bool mainFrame; std::string_view origin; uint64_t generation; };
struct Request { std::string id, method; bool dirty=false; };
class Validator {
    uint64_t generation_=0;
    bool active_=false;
    std::set<std::string> seen_, pending_;
public:
    bool Start(uint64_t generation);
    void Close();
    bool Admit(const Source&,std::string_view json,Request& out);
    bool Finish(uint64_t generation,std::string_view id);
    bool Cancel(uint64_t generation,std::string_view id) {return Finish(generation,id);}
};
}
