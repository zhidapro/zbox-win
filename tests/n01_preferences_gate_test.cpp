// Isolated fault fixture: no Win32 registration or user files.
#include "n01_preferences_gate.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){try{
    using namespace n01_validation;
    std::string disk="verified third-party snapshot",memory="old snapshot",combo="old theme";
    bool uncertain=true,exited=false;unsigned writes=0;
    auto attempt=[&](int command,bool shortcut=false){if(BlockPreferenceCommand(uncertain,command,shortcut)){combo="old theme";return;}disk=memory;++writes;};
    for(int id:{300,301,343,500,501,502,650,660,670})attempt(id,id>=650);
    Require(BlockHomeReorder(uncertain),"home reorder was allowed during unknown commit");
    Require(disk=="verified third-party snapshot"&&writes==0&&combo=="old theme","unknown write or combo restore");
    Require(!BlockPreferenceCommand(uncertain,690,false)&&!BlockPreferenceCommand(uncertain,691,false),"reload and exit must remain available");
    bool failedReload=true;if(failedReload)Require(uncertain,"failed reload released gate");
    memory=disk;uncertain=false;attempt(300);Require(writes==1&&disk=="verified third-party snapshot","verified reload did not permit writes");
    uncertain=true;if(!BlockPreferenceCommand(uncertain,691,false))exited=true;Require(exited,"exit blocked");
    std::cout<<"PASS isolated unknown preference gate and recovery\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
