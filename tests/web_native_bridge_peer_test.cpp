#include "../src/plugin_channel.hpp"
#include "web_native_bridge_fixture.hpp"
#include <iostream>
using namespace zbox;
void Require(bool value,const char* error){if(!value)throw std::runtime_error(error);}
int wmain(){
    try{
        auto path=ExeDirectory()/L"web-native-bridge-peer.exe";
        auto session=NativeSession::Start(WebBridgeFixtureManifest(),path,{{"language","zh-CN"}},5000);
        auto dirty=session->Call("dirty",{{"value","true"}},false,8000);Require(dirty.result.ok&&dirty.result.values.at("status")=="accepted","dirty");
        auto clipboard=session->Call("clipboard",{},false,8000);Require(!clipboard.result.ok&&clipboard.result.code=="fixture_clipboard_disabled","clipboard");
        auto result=session->Stop();Require(!result.forced&&result.exitCode==0,"stop");
        std::cout<<"PASS real synthetic NativeEndpoint calls and stop\n";return 0;
    }catch(const std::exception& error){std::cerr<<"FAIL "<<error.what()<<'\n';return 1;}
}
