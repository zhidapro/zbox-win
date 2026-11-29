#include "../src/capture_result.hpp"
#include <iostream>
#include <stdexcept>

using namespace zbox;
void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){try{
    for(auto base:{"copied","saved","cancelled"}){
        auto empty=CaptureResultStatus(base,false),retained=CaptureResultStatus(base,true);
        Require(empty==base&&!CaptureResultRetainsPins(empty),"empty terminal result must close");
        Require(retained==std::string(base)+"-with-pins"&&CaptureResultRetainsPins(retained),"retained terminal result must keep original pins");
        Require(CaptureResultBase(retained)==base&&CaptureResultBase(empty)==base,"display preserves outcome semantics");
    }
    for(bool hasPins:{false,true}){
        Require(CaptureResultStatus("pinned",hasPins)=="pinned"&&CaptureResultRetainsPins("pinned"),"new pin remains open");
        Require(CaptureResultStatus("image",hasPins)=="image"&&!CaptureResultRetainsPins("image"),"screenshot image handoff unchanged");
    }
    Require(!CaptureResultRetainsPins("unknown-with-pins"),"unknown outcome is not an authorization to retain pins");
    std::cout<<"PASS empty/retained copy save cancel, pinned, image and display semantics\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}}
