#include "web_request.hpp"
#include <future>
#include <iostream>
using namespace zbox;
int main(int argc,char** argv){try{
    if(argc!=2)throw std::runtime_error("loopback fixture URL required");webrequest::Client client;models::Model m;m.id="custom-test";m.name="Transport fixture";m.model="fixture";m.url=argv[1];m.authentication="none";
    auto plan=webrequest::ForModel("dev.transport-test",m,models::SampleBody(m));auto result=client.Send(plan);if(models::Translation(result.text,result.status)!="fixture translation")throw std::runtime_error("unexpected fixture response");
    auto limited=plan;limited.responseLimit=8;bool denied=false;try{client.Send(limited);}catch(const std::exception& e){denied=std::string(e.what())=="output_too_large";}if(!denied)throw std::runtime_error("response bound");
    auto redirect=plan;redirect.url+="/redirect";denied=false;try{client.Send(redirect);}catch(const std::exception& e){denied=std::string(e.what())=="redirect_denied";}if(!denied)throw std::runtime_error("redirect bound");
    for(auto host:{"198.18.0.1","198.19.255.254","192.168.1.1"}){
        auto restricted=plan;restricted.url=std::string("https://")+host+"/v1/chat/completions";
        denied=false;
        try{client.Send(restricted);}catch(const std::exception& e){denied=std::string(e.what())=="address_denied";}
        if(!denied)throw std::runtime_error("custom endpoint must reject non-public DNS addresses");
    }
    auto slow=plan;slow.url+="/slow";std::stop_source stop;auto token=stop.get_token();auto pending=std::async(std::launch::async,[&]{try{client.Send(slow,token);return false;}catch(const std::exception& e){return std::string(e.what())=="cancelled";}});std::this_thread::sleep_for(std::chrono::milliseconds(150));stop.request_stop();if(pending.wait_for(std::chrono::seconds(2))!=std::future_status::ready||!pending.get())throw std::runtime_error("request cancellation");
    std::cout<<"PASS loopback HTTP, response bound, redirect and non-public address rejection, and in-flight cancellation\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
