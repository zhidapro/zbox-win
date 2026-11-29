#pragma once
#include "host_preferences.hpp"
#include "yyjson.h"

namespace zbox::models {
std::string Quote(std::string_view);
std::string String(yyjson_val*,const char*,const std::string& fallback="");
struct Model {
    std::string id,name,url,model,authentication="apiKey",credential,tokenParameter="max_tokens",messageMode="separate",lastTest;
    int timeout=60,maxTokens=4096,revision=1;
    bool operator==(const Model&)const=default;
};
struct Preset {const char* name;const char* url;const char* authentication="apiKey";const char* tokenParameter="max_tokens";};
inline constexpr Preset Presets[]={{"自定义接口",""},{"DeepSeek","https://api.deepseek.com/chat/completions"},{"GLM","https://open.bigmodel.cn/api/paas/v4/chat/completions"},{"Kimi","https://api.moonshot.cn/v1/chat/completions"},{"硅基流动","https://api.siliconflow.cn/v1/chat/completions"},{"百炼平台","https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions"},{"OpenAI","https://api.openai.com/v1/chat/completions","apiKey","max_completion_tokens"},{"本机Ollama","http://127.0.0.1:11434/v1/chat/completions","none"}};
void Validate(const Model&);
void ValidateBody(const Model&,const std::string&);
std::string SampleBody(const Model&);
std::string Translation(const std::string&,unsigned long status);
std::string Encode(const Model&,bool page=false);
std::vector<Model> Parse(const std::string&);
std::vector<Model> Read(const std::filesystem::path&,const std::string&);
std::string Settings(const std::filesystem::path&,const std::string&);
bool HasKey(const std::string&,const Model&);
std::string Key(const std::string&,const Model&);
Model Save(const std::filesystem::path&,const std::string&,Model,const std::string& secret,bool removeKey=false);
void Delete(const std::filesystem::path&,const std::string&,const std::string&);
void Cleanup(const std::filesystem::path&,const std::string&);
void Clear(const std::filesystem::path&,const std::string&);
std::wstring ErrorText(const std::string&,bool english);
}
