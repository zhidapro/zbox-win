#pragma once
#include "host_preferences.hpp"
#include "switch_targets.hpp"
#include <msctf.h>

namespace zbox::inputsource {
inline constexpr char ID[]="official.input-source";
struct Source {std::string id;std::wstring name;HKL layout{};LANGID language{};CLSID clsid{};GUID profile{};bool tip=false;};
std::vector<Source> Catalog();
std::string SourceForLayout(HKL,const std::vector<Source>&);
std::string Current(HWND,const std::vector<Source>&,DWORD excludedProcess=0);
enum class SwitchOutcome {Failed,Unchanged,Changed};
// Confirms the actual target thread's identity before returning Changed.
SwitchOutcome Request(HWND,const Source&,DWORD excludedProcess=0);
struct Target {HWND window{};DWORD pid{},thread{};std::string id,path;};
Target Foreground();
std::string AppID(const appswitch::Item&);
struct Rule {std::string appID,appName,appPath,inputSourceID,inputSourceName;bool operator==(const Rule&)const=default;};
std::vector<Rule> DecodeRules(const std::string&);
std::string EncodeRules(const std::vector<Rule>&);
std::vector<Rule> LoadRules(const std::filesystem::path&);
void SaveRules(const std::filesystem::path&,const std::vector<Rule>&);
enum class DecisionKind {Keep,Select,Unavailable};
struct Decision {DecisionKind kind;std::string source;};
Decision Resolve(const std::string&,const std::vector<Rule>&,const std::string&,const std::vector<Source>&);
bool Automatic(const std::map<std::string,std::string>&);
bool IsManualChange(const std::string& initial,const std::string& actual,DWORD inputAtEntry,DWORD latestInput);
}
