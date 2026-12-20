#include "host_web_settings.hpp"
#include "host_prompt_settings.hpp"
#include <fstream>
#include <iostream>

using namespace zbox;
namespace fs=std::filesystem;
namespace {
void Expect(bool condition,const char* reason){if(!condition)throw std::runtime_error(reason);}
template<class F> void Reject(F operation,const char* reason){
    try{operation();}catch(const std::exception&){return;}
    throw std::runtime_error(reason);
}
void Write(const fs::path& path,const std::string& text){
    std::ofstream out(path,std::ios::binary);
    out<<text;
    Expect(bool(out),"write fixture");
}
std::string Read(const fs::path& path){
    std::ifstream in(path,std::ios::binary);
    Expect(bool(in),"read fixture");
    return {std::istreambuf_iterator<char>(in),{}};
}
void TestFeeds(){
    using namespace websettings;
    auto all=FeedOrder();
    Expect(EncodeOrder(all)=="weibo,zhihu,baidu,github,ai,douyin,red,kuaishou,x,sina,hn","default feed order");
    Expect(FeedOrder("weibo,unknown,weibo")==all,"deduplicate and append new feeds");
    Expect(std::count_if(all.begin(),all.end(),[](int index){return FeedEnabled(index,{});})==9,"nine default feeds");
    Expect(!FeedEnabled(0,{{"feed.weibo","false"}})&&FeedEnabled(9,{{"feed.sina","true"}}),"feed switches");
    auto order=FeedOrder(MoveFeed(all,all,3,0));
    Expect(EncodeOrder(order).starts_with("github,weibo,zhihu,baidu,"),"drag");
    order=FeedOrder(MoveFeed(order,order,0,2));
    Expect(EncodeOrder(order).starts_with("weibo,zhihu,github,baidu,"),"down arrow");
    order=FeedOrder(MoveFeed(order,order,2,1));
    Expect(MoveFeed(order,{0,2,6},1,0).starts_with("baidu,github,zhihu,weibo,"),"search keeps hidden slots");
    Reject([&]{MoveFeed(all,{0,1},0,2);},"invalid destination");
    NewsCacheLock lock;
}
void TestZones(){
    for(bool en:{false,true}){
        auto zones=websettings::TimeZones(en);
        Expect(zones.size()>=12&&zones[0].first=="local"&&zones[1].first=="UTC","system and UTC");
        Expect(zones[2].first=="Asia/Shanghai"&&zones[2].second==(en?L"Shanghai":L"上海"),"localized time zones");
        std::set<std::string> ids;
        for(auto& item:zones)Expect(ids.insert(item.first).second,"duplicate time zone");
    }
}
void TestPrompts(const fs::path& root){
    const auto file=promptsettings::Location(root),backup=root/L"export.json";
    auto read=[&]{return promptsettings::Read(root);};
    auto write=[&]{promptsettings::Export(root,backup);};
    Expect(read().count==0,"empty prompt store");
    write();
    Expect(!fs::exists(file)&&Read(backup)==read().bytes,"fresh export does not seed a store");
    fs::create_directories(file.parent_path());
    const std::string prompt=R"({"id":"d54b2e81-a991-4d4d-8d87-001122334455","title":"写作","text":"改写 {{主题}}","tags":["中文"],"source":"https://example.com/","starred":true,"edited":5.25,"copyCount":12})";
    auto library=[](const std::string& prompts){return R"({"version":1,"groups":[],"prompts":[)"+prompts+"]}";};
    const auto good=library(prompt);
    Write(file,good);
    Expect(read().count==1,"saved prompt count");
    write();
    Expect(Read(file)==good&&Read(backup)==good,"export preserves templates");
    Reject([&]{promptsettings::Export(root,file);},"backup cannot replace the library");
    Reject([&]{promptsettings::Export(root,file.parent_path().parent_path()/L"Settings.json");},"settings alias");
    auto alias=root/L"alias.json";
    std::error_code error;
    fs::create_hard_link(file,alias,error);
    if(!error){
        Reject([&]{promptsettings::Export(root,alias);},"library hard link");
        fs::remove(alias);
    }else if(error.value()==ERROR_ACCESS_DENIED||error.value()==ERROR_NOT_SUPPORTED){
        std::cout<<"Hard-link fixture unavailable: "<<error.message()<<'\n';
    }else throw std::system_error(error);
    for(const std::string& bad:std::vector<std::string>{
        "", "{", "{}", R"({"version":2,"groups":[],"prompts":[]})",
        library(prompt+","+prompt),library(prompt.substr(0,prompt.size()-1)+R"(,"groupID":"d54b2e81-a991-4d4d-8d87-001122334455"})"),
        library(std::string(prompt).replace(prompt.find("https:"),6,"file:")),
        library(std::string(prompt).replace(prompt.find("[\"中文\"]"),std::string_view("[\"中文\"]").size(),"[\"X\",\"X\"]"))}){
        Write(file,bad);
        Reject(write,"corrupt library cannot overwrite backup");
        Expect(Read(file)==bad&&Read(backup)==good,"corrupt data and previous backup preserved");
    }
    Write(file,good);
    Handle held(CreateFileW(backup.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    Expect(bool(held),"hold backup");
    Reject(write,"cannot replace a locked backup");
    held.reset();
    Expect(Read(file)==good&&Read(backup)==good,"locked backup preserved");
    write();
}
}
int wmain(int argc,wchar_t** argv){
    try{
        Expect(argc==2,"fixture parent required");
        auto root=fs::absolute(argv[1])/std::to_wstring(GetCurrentProcessId());
        Expect(fs::create_directories(root),"create unique fixture directory");
        TestFeeds();
        TestZones();
        TestPrompts(root);
        fs::remove_all(root);
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
