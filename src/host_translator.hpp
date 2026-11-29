#pragma once
struct TranslatorDraft {
    bool active=false,dirty=false,advanced=false,reveal=false,removeKey=false;
    int preset=0;
    models::Model model;
    std::string key,originalURL,testStatus;
    std::wstring feedback;
    uint64_t generation=0,testGeneration=0;
    std::stop_source stop;
    std::future<std::string> test;
} translatorDraft;
bool LeaveTranslatorEditor();
bool TranslatorCommand(int,int,HWND);
void TranslatorPoll();
