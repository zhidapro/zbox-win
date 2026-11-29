#pragma once
#include "host_preferences.hpp"
#include <optional>

namespace zbox::appswitch {
struct Item {
    std::string id,path,name;
    uint16_t shortcut=0;
    std::string identity;
    bool operator==(const Item&)const=default;
};
std::vector<Item> DecodeTargets(const std::string&);
std::string EncodeTargets(const std::vector<Item>&);
std::vector<Item> ReadTargets(const std::filesystem::path& root);
void SaveTargets(const std::filesystem::path& root,const std::vector<Item>& before,const std::vector<Item>& next);
bool RequiresShortcutUpdate(const std::vector<Item>& before,const std::vector<Item>& next,bool enabled);
std::string NewTargetID();
// Resolves EXEs, shell application identities and Windows shortcuts without launching.
Item ResolveSelection(const std::wstring& path);
std::wstring TargetName(const Item&);
HICON TargetIcon(const Item&); // Caller owns the returned icon.
bool SameTarget(const Item&,const Item&);
}
