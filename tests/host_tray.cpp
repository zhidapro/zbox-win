#include "host_tray.hpp"
#include <iostream>
using namespace zbox;
void Require(bool value){if(!value)throw std::runtime_error("tray menu regression");}
int main(){try{
    auto empty=HostTrayMenu(false,L"Ctrl+Alt+Z",{},false);
    Require(empty.size()==7&&empty[0].text==L"zbox官网"&&empty[1].id==0&&empty[2].text==L"打开zbox\tCtrl+Alt+Z"&&empty[3].id==402&&empty[4].id==403&&empty[6].id==299);
    Require(empty[3].text==L"系统设置");
    std::vector<TrayApp> apps={{9000,L"Capture",L"Ctrl+Alt+A",true,false},{9001,L"Pin",L"",false,false},{9002,L"Capture and pin",L"",false,true}};
    auto menu=HostTrayMenu(true,L"",apps,false);
    Require(menu.size()==11&&menu[0].text==L"zbox Website"&&menu[2].text==L"Open zbox"&&menu[5].id==0&&menu[6].id==9000&&menu[7].id==9001&&menu[8].id==9002);
    Require(menu[3].id==402&&menu[3].text==L"System settings");
    Require(menu[6].enabled&&!menu[7].enabled&&menu[8].enabled&&menu[6].text==L"Capture\tCtrl+Alt+A");
    auto busy=HostTrayMenu(true,L"",apps,true);Require(!busy[6].enabled&&!busy[7].enabled&&busy[8].enabled);
    for(const auto& item:menu)Require(item.plain&&!item.checked);
    std::cout<<"PASS tray order, empty menu, shortcuts, localization, disabled and busy entries\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
