#pragma once
#include "host_prompt_settings.hpp"
#include <string_view>

namespace zbox::webtools {
inline bool BuiltIn(std::string_view app){
    return app=="official.hot-news"||app=="official.prompt-library"||
           app=="official.network-assistant"||app=="official.computer-info"||app=="official.timestamp";
}
inline bool SettingAllowed(std::string_view app,std::string_view key){
    if(app=="official.hot-news")return key=="feedOrder"||key=="cacheRevision"||key.starts_with("feed.");
    if(app=="official.network-assistant")return key=="autoCheck"||key=="timeout"||key=="hideIP";
    if(app=="official.computer-info")return key=="hideSensitive";
    if(app=="official.prompt-library")return key=="start";
    if(app=="official.timestamp")return key=="unit"||key=="timeZone";
    return false;
}

// Source links are opened by the system browser only after a click. External
// feed data is less trusted than a URL typed into the local prompt editor.
inline bool AllowsLink(std::string_view app,const std::string& address){
    if(address.empty()||address.size()>8192||address.find('"')!=address.npos||
       address.find('\0')!=address.npos||!promptsettings::ValidSource(address))return false;
    if(app=="official.prompt-library")return true;
    if(app!="official.hot-news")return false;
    auto uri=Wide(address);
    for(auto& ch:uri)ch=static_cast<wchar_t>(towlower(ch));
    if(!uri.starts_with(L"https://"))return false;
    auto host=uri.substr(8,uri.find_first_of(L"/?#",8)-8);
    if(host.ends_with(L":443"))host.resize(host.size()-4);
    return host.find(L'.')!=host.npos&&!host.ends_with(L".local")&&!host.ends_with(L".localhost")&&
        host.find_first_of(L"%:[]")==host.npos&&iswalpha(host.back());
}
}
