#pragma once
#include "common.hpp"
#include "io_path.hpp"
#include "yyjson.h"
#include <chrono>
#include <map>
#include <set>
#include <sstream>
#include <string_view>

namespace zbox::websettings {
// Both the host and the WebView process hold this while changing the feed
// cache. Once cacheRevision advances, an earlier request may no longer write.
class NewsCacheLock {
    Handle mutex{CreateMutexW(nullptr,FALSE,L"Local\\zBox-HotNews-Cache")};
public:
    NewsCacheLock(){
        const auto result=mutex?WaitForSingleObject(mutex.get(),3000):WAIT_FAILED;
        if(result!=WAIT_OBJECT_0&&result!=WAIT_ABANDONED)throw std::runtime_error("cache_busy");
    }
    ~NewsCacheLock(){ReleaseMutex(mutex.get());}
};

struct Feed {const char* id;const wchar_t *zh,*en,*domain;bool enabled=true;};
inline constexpr Feed Feeds[]{
    {"weibo",L"微博热搜",L"Weibo",L"s.weibo.com"},
    {"zhihu",L"知乎热榜",L"Zhihu",L"www.zhihu.com"},
    {"baidu",L"百度热搜",L"Baidu",L"top.baidu.com"},
    {"github",L"GitHub 热门仓库",L"GitHub Trending",L"github.com"},
    {"ai",L"AIHOT 热点",L"AIHOT",L"aihot.news"},
    {"douyin",L"抖音热榜",L"Douyin",L"www.douyin.com"},
    {"red",L"小红书热搜",L"Xiaohongshu",L"www.xiaohongshu.com"},
    {"kuaishou",L"快手热榜",L"Kuaishou",L"www.kuaishou.com"},
    {"x",L"X 热议帖",L"X Hot Posts",L"x.com"},
    {"sina",L"新浪新闻热榜",L"Sina News",L"sinanews.sina.cn",false},
    {"hn",L"Hacker News",L"Hacker News",L"news.ycombinator.com",false}
};
inline std::string FeedKey(int index){return std::string("feed.")+Feeds[index].id;}
inline bool FeedEnabled(int index,const std::map<std::string,std::string>& settings){
    auto found=settings.find(FeedKey(index));
    if(found!=settings.end()&&(found->second=="true"||found->second=="false"))return found->second=="true";
    return Feeds[index].enabled;
}
inline std::vector<int> FeedOrder(const std::string& order={}){
    std::vector<int> result;
    auto append=[&](int i){if(std::find(result.begin(),result.end(),i)==result.end())result.push_back(i);};
    std::istringstream input(order);
    for(std::string key;std::getline(input,key,',');)
        for(int i=0;i<static_cast<int>(std::size(Feeds));++i)if(key==Feeds[i].id)append(i);
    for(int i=0;i<static_cast<int>(std::size(Feeds));++i)append(i);
    return result;
}
inline std::string EncodeOrder(const std::vector<int>& order){
    std::string result;
    for(int index:order){
        if(!result.empty())result+=',';
        result+=Feeds[index].id;
    }
    return result;
}
// A search should only reorder the visible slots. Hidden sources keep their positions.
inline std::string MoveFeed(std::vector<int> order,std::vector<int> visible,size_t from,size_t to){
    if(from>=visible.size()||to>=visible.size())throw std::invalid_argument("invalid_feed_position");
    const int moved=visible[from];
    visible.erase(visible.begin()+from);
    visible.insert(visible.begin()+to,moved);
    size_t next=0;
    for(auto& feed:order)if(std::find(visible.begin(),visible.end(),feed)!=visible.end())feed=visible.at(next++);
    return EncodeOrder(order);
}

using Options=std::vector<std::pair<std::string,std::wstring>>;
inline Options TimeZones(bool english){
    Options zones{{"local",english?L"System":L"跟随系统"},{"UTC",L"UTC"},
        {"Asia/Shanghai",english?L"Shanghai":L"上海"},{"Asia/Hong_Kong",english?L"Hong Kong":L"香港"},
        {"Asia/Taipei",english?L"Taipei":L"台北"},{"Asia/Tokyo",english?L"Tokyo":L"东京"},
        {"Asia/Singapore",english?L"Singapore":L"新加坡"},{"America/New_York",english?L"New York":L"纽约"},
        {"America/Los_Angeles",english?L"Los Angeles":L"洛杉矶"},{"Europe/London",english?L"London":L"伦敦"},
        {"Europe/Paris",english?L"Paris":L"巴黎"},{"Australia/Sydney",english?L"Sydney":L"悉尼"}};
    const auto common=zones.size();
    try{
        for(auto& entry:std::chrono::get_tzdb().zones){
            const std::string id(entry.name());
            auto pos=id.rfind('/');
            if(pos==std::string::npos||id.starts_with("Etc/")||
                std::any_of(zones.begin(),zones.begin()+common,[&](const auto& item){return id==item.first;}))continue;
            std::wstring city=Wide(id.substr(pos+1));
            std::replace(city.begin(),city.end(),L'_',L' ');
            zones.emplace_back(id,std::move(city));
        }
        std::sort(zones.begin()+common,zones.end(),[](const auto& a,const auto& b){return a.second<b.second;});
    }catch(const std::runtime_error&){/* Keep common choices if Windows has no time-zone database. */}
    return zones;
}
}
