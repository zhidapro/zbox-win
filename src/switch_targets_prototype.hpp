#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// Isolated experiment only: caller supplies a trusted test directory and a
// synthetic identity resolver; not a production storage or hotkey API.
namespace zbox::appswitch::prototype {
struct Item {std::string id,path;std::uint16_t shortcut=0;};
using Identity=std::function<std::string(const std::string&)>;
using Commit=std::function<void(const std::vector<Item>&,const std::function<void()>&)>;
class Store {
    std::filesystem::path file_;Identity identity_;std::vector<Item> items_;std::string baseline_;bool existed_=false,uncertain_=false;
    void Save(const std::vector<Item>&,const Commit&);
public:
    Store(std::filesystem::path isolatedFile,Identity identity);
    const std::vector<Item>& Items()const{return items_;}
    void Add(const std::string& path,const Commit& commit);
    void Relink(const std::string& id,const std::string& path,const Commit& commit);
    void Remove(const std::string& id,const Commit& commit);
    void Shortcut(const std::string& id,std::uint16_t key,const Commit& commit);
};
}
