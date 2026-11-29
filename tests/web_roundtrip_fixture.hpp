#pragma once
#include "web_message_fixture.hpp"
#include <vector>
namespace web_message_fixture {
// Test-only stand-in, not a NativeEndpoint or a real clipboard service.
struct Ticket { uint64_t generation; std::string id; bool ok; };
class Roundtrip {
    Validator validator_;
public:
    bool Navigate(uint64_t generation){return validator_.Start(generation);}
    void Exit(){validator_.Close();}
    bool Submit(Source source,std::string_view message,Ticket& ticket){
        Request request;
        if(!validator_.Admit(source,message,request))return false;
        ticket={source.generation,request.id,request.method=="lifecycle.setDirty"};
        return true;
    }
    bool Cancel(const Ticket& ticket){return validator_.Cancel(ticket.generation,ticket.id);}
    bool Complete(const Ticket& ticket){return validator_.Finish(ticket.generation,ticket.id);}
};
template<class Start> bool StartOrCancel(Roundtrip& roundtrip,const Ticket& ticket,Start start){
    try{start();return true;}catch(...){roundtrip.Cancel(ticket);return false;}
}
}
