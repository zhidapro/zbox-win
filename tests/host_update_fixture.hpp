#pragma once
#include "velopack_update.hpp"
#include <fstream>
#include <thread>

// The validation host can exercise its normal upgrade lifecycle without replacing an installed copy.
namespace zbox::validation_updates {
inline bool Requested(){return Argument(L"--validation-update-progress")==L"1";}
inline std::optional<vupdates::Release> CheckLatest(const std::string& current,std::atomic<bool>& cancel){
    if(!Requested())return vupdates::CheckLatest(current,cancel);
    vupdates::Release release;release.version="99.0.0";release.msi.emplace();
    return release;
}
inline std::filesystem::path Download(const vupdates::Release& release,const std::filesystem::path& root,
                                      std::atomic<bool>& cancel,std::atomic<unsigned>& progress){
    if(!Requested())return vupdates::Download(release,root,cancel,progress);
    for(const auto percent:{25u,75u}){
        progress=percent;
        auto marker=root/(L"continue-"+std::to_wstring(percent));
        while(!std::filesystem::exists(marker)){
            if(cancel)throw std::runtime_error("update_cancelled");
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
    }
    auto file=root/L"fixture-update.txt";
    std::ofstream(file)<<"downloaded";
    return file;
}
inline void Apply(const std::filesystem::path& file,const vupdates::Release& release,
                  const std::filesystem::path& error,const std::atomic<bool>& background){
    if(!Requested()){vupdates::Apply(file,release,error,background);return;}
    if(!std::filesystem::exists(file))throw std::runtime_error("fixture_download_missing");
    std::ofstream(file.parent_path()/L"applying.txt")<<"applying";
    while(!std::filesystem::exists(file.parent_path()/L"finish-update"))
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    std::ofstream(file.parent_path()/L"update-handoff.txt")<<(background?"background":"foreground");
}
}
