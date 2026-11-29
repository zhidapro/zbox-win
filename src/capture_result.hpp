#pragma once
#include <string>
#include <string_view>

namespace zbox {
inline std::string CaptureResultStatus(std::string_view status,bool hasPins){
    std::string result(status);
    if(hasPins&&(status=="copied"||status=="saved"||status=="cancelled"))result+="-with-pins";
    return result;
}
inline std::string_view CaptureResultBase(std::string_view status){
    if(status=="copied-with-pins")return "copied";
    if(status=="saved-with-pins")return "saved";
    if(status=="cancelled-with-pins")return "cancelled";
    return status;
}
inline bool CaptureResultRetainsPins(std::string_view status){return status=="pinned"||CaptureResultBase(status)!=status;}
}
