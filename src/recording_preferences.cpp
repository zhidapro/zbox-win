#include "recording_core.hpp"
#include <shlobj.h>
#include <cmath>
#include <sstream>
#include <iomanip>
namespace zbox::recording {
Preferences::Preferences(const std::map<std::string,std::string>& v){
    auto get=[&](const char* k,const char* fallback){auto i=v.find(k);return i==v.end()?std::string(fallback):i->second;};
    auto flag=[&](const char* k,bool d){return get(k,d?"true":"false")=="true";};
    quality=get("quality","high");if(quality!="standard"&&quality!="high"&&quality!="ultra")quality="high";
    format=get("format","mp4");if(format!="mp4"&&format!="mov"&&format!="gif")format="mp4";
    try{int f=std::stoi(get("fps","25"));if(f>=5&&f<=60&&f%5==0)fps=f;}catch(...){}
    try{countdown=std::stoi(get("countdown","3"));}catch(...){}if(countdown!=0&&countdown!=3&&countdown!=5&&countdown!=10)countdown=3;
    try{auto s=get("durationMinutes","0");size_t n{};double d=std::stod(s,&n);if(n==s.size()&&std::isfinite(d)&&d>=0&&d<=1440)durationMinutes=d;}catch(...){}
    microphone=get("microphone","");camera=get("camera","");systemAudio=flag("systemAudio",false);clicks=flag("clicks",true);cursor=flag("cursor",true);keys=flag("keys",false);closeReminder=flag("confirmBeforeClosing",false);
    PWSTR home{}; // Known folder avoids locale-dependent user directory names.
    std::filesystem::path base;if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile,0,nullptr,&home))){base=home;CoTaskMemFree(home);}else throw std::runtime_error("User folder unavailable");
    videoDirectory=Wide(get("saveDirectory",Utf8((base/L"zBox"/L"video").wstring()).c_str()));imageDirectory=Wide(get("saveDirectory",Utf8((base/L"zBox"/L"image").wstring()).c_str()));
    if(microphone=="none")microphone.clear();if(camera=="none")camera.clear();if(format=="gif"){systemAudio=false;microphone.clear();}
}
SIZE OutputSize(int w,int h,const std::string& quality){if(w<2||h<2)throw std::runtime_error("Empty recording region");int limit=quality=="standard"?1280:quality=="ultra"?3840:1920;double ratio=std::min(1.,double(limit)/std::max(w,h));return {std::max(2,int(w*ratio)/2*2),std::max(2,int(h*ratio)/2*2)};}
std::filesystem::path OutputPath(const Preferences& p){SYSTEMTIME t{};GetLocalTime(&t);GUID id{};Check(SUCCEEDED(CoCreateGuid(&id)),"Output name");std::wostringstream s;s<<L"录屏-"<<std::setfill(L'0')<<std::setw(4)<<t.wYear<<L'-'<<std::setw(2)<<t.wMonth<<L'-'<<std::setw(2)<<t.wDay<<L'_'<<std::setw(2)<<t.wHour<<L'-'<<std::setw(2)<<t.wMinute<<L'-'<<std::setw(2)<<t.wSecond<<L'-'<<std::hex<<std::setw(8)<<id.Data1<<L'.'<<Wide(p.format);return (p.format=="gif"?p.imageDirectory:p.videoDirectory)/s.str();}
std::wstring Quote(const std::wstring& value){std::wstring out=L"\"";size_t slashes=0;for(auto c:value){if(c==L'\\'){++slashes;continue;}if(c==L'\"')out.append(slashes*2+1,L'\\');else out.append(slashes,L'\\');slashes=0;out+=c;}out.append(slashes*2,L'\\');return out+L'\"';}
}
