#include "web_roundtrip_fixture.hpp"
#include <atomic>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
using namespace web_message_fixture;
#define CHECK(x) do{if(!(x)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#x<<'\n';return 1;}}while(false)
struct Result {
    Ticket ticket;
    std::atomic<int>* destroyed;
    ~Result(){++*destroyed;}
};
int main(){
    Roundtrip fixture;Source source{true,"zbox-test://package",1};Ticket ticket;
    const auto input=R"({"id":"1","method":"lifecycle.setDirty","value":true})";
    CHECK(fixture.Navigate(1));CHECK(fixture.Submit(source,input,ticket));
    std::promise<void> workerReady,release;auto ready=workerReady.get_future();auto gate=release.get_future();
    std::promise<std::unique_ptr<Result>> posted;auto receive=posted.get_future();std::atomic<int> destroyed{0};
    std::thread worker([&]{workerReady.set_value();gate.wait();posted.set_value(std::make_unique<Result>(Result{ticket,&destroyed}));});
    ready.wait();CHECK(fixture.Navigate(2));release.set_value();auto response=receive.get();worker.join();
    CHECK(!fixture.Complete(response->ticket));response.reset();
    // Temporary Result used during construction is also destroyed.
    CHECK(destroyed==2);
    source.generation=2;CHECK(fixture.Submit(source,input,ticket));
    std::promise<void> workerReady2,release2;auto ready2=workerReady2.get_future();auto gate2=release2.get_future();
    std::promise<std::unique_ptr<Result>> posted2;auto receive2=posted2.get_future();
    std::thread worker2([&]{workerReady2.set_value();gate2.wait();posted2.set_value(std::make_unique<Result>(Result{ticket,&destroyed}));});
    ready2.wait();fixture.Exit();release2.set_value();auto response2=receive2.get();worker2.join();
    CHECK(!fixture.Complete(response2->ticket));response2.reset();CHECK(destroyed==4);
    CHECK(fixture.Navigate(3));source.generation=3;CHECK(fixture.Submit(source,input,ticket));
    CHECK(!StartOrCancel(fixture,ticket,[]{throw std::runtime_error("simulated worker creation failure");}));
    CHECK(!fixture.Complete(ticket));
    std::cout<<"PASS deterministic threaded navigation, exit and result ownership\n";return 0;
}
