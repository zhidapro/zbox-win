#include "web_source_filter.hpp"
#include <iostream>
#include <stdexcept>

void Require(bool value){if(!value)throw std::runtime_error("source filter test failed");}
int main(){try{
    int calls=0;auto result=RequireSourceFilter([]{return E_NOINTERFACE;},[&]{++calls;return S_OK;});
    Require(result==E_NOINTERFACE&&calls==0);
    result=RequireSourceFilter([]{return S_OK;},[&]{++calls;return E_FAIL;});Require(result==E_FAIL&&calls==1);
    result=RequireSourceFilter([]{return S_OK;},[&]{++calls;return S_OK;});Require(result==S_OK&&calls==2);
    std::cout<<"source filter negotiation checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
