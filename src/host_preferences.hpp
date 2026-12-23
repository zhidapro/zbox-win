#pragma once
#include "common.hpp"
#include <commctrl.h>
#include <map>

namespace zbox {
struct HostPreferences {
    bool background=true,menuBar=true;
    std::string theme="system",skin="clear-sky",language="auto";
    bool showHomeShortcuts=true;
    std::vector<std::string> order;
    std::map<std::string,uint16_t> windowsShortcuts{
        {"official.daily-reminder",MAKEWORD('L',HOTKEYF_ALT)},
        {"official.calendar",MAKEWORD('Z',HOTKEYF_ALT)},
        {"official.wechat-editor",MAKEWORD('W',HOTKEYF_ALT)},
        {"official.screenshot",MAKEWORD('A',HOTKEYF_CONTROL|HOTKEYF_ALT)},
        {"official.image-workbench",MAKEWORD('P',HOTKEYF_ALT)},
        {"official.recording",MAKEWORD('V',HOTKEYF_ALT)},
        {"official.translator",MAKEWORD('T',HOTKEYF_ALT)},
        {"official.capture-pin",MAKEWORD('S',HOTKEYF_ALT)},
        {"official.colorpicker",MAKEWORD('C',HOTKEYF_ALT)},
        {"official.clipboard",MAKEWORD('X',HOTKEYF_ALT)},
        {"official.diff",MAKEWORD('D',HOTKEYF_ALT)},
        {"official.json",MAKEWORD('J',HOTKEYF_ALT)},
        {"official.reply",MAKEWORD('K',HOTKEYF_ALT)},
        {"official.pin:clipboard",MAKEWORD('P',HOTKEYF_CONTROL|HOTKEYF_ALT)},
        {"official.pin:toggle",MAKEWORD('H',HOTKEYF_CONTROL|HOTKEYF_ALT)},
        {"host",MAKEWORD(VK_SPACE,HOTKEYF_CONTROL|HOTKEYF_ALT)}
    };
};
HostPreferences ParseHostPreferences(const std::string&);
std::string EncodeHostPreferences(const HostPreferences&);
HostPreferences ReadHostPreferences(const std::filesystem::path& root);
// Atomic replacement under the host's single-instance ownership. Refuses missing,
// redirected, hardlinked or open-for-write settings; never falls back to defaults.
void SaveHostPreferences(const std::filesystem::path& root,const HostPreferences&);
enum class HostStateFile { Window, UpdateSessions, Welcome };
std::string ReadHostState(const std::filesystem::path& root,HostStateFile file);
void SaveHostState(const std::filesystem::path& root,HostStateFile file,const std::string& bytes);
struct LightAppData {bool closeReminder=false;uint64_t opens=0,visibleMilliseconds=0;};
LightAppData ReadLightAppData(const std::filesystem::path& root,const std::string& id);
void SaveLightAppData(const std::filesystem::path& root,const std::string& id,const LightAppData&);
std::map<std::string,std::string> ReadLightAppSettings(const std::filesystem::path& root,const std::string& id);
void SaveLightAppSettings(const std::filesystem::path& root,const std::string& id,const std::map<std::string,std::string>&);
void ClearLightAppManagedFiles(const std::filesystem::path& root,const std::string& id,const std::vector<std::string>& paths);
// Bounded business documents use the same protected directory and atomic writer.
std::string ReadLightAppDocument(const std::filesystem::path& root,const std::string& id,const std::string& filename,size_t limit=65536);
void SaveLightAppDocument(const std::filesystem::path& root,const std::string& id,const std::string& filename,const std::string& bytes,size_t limit=65536);
}
