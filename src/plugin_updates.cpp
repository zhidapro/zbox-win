#include "plugin_updates.hpp"
#include <set>

namespace zbox {
std::vector<InstalledPlugin> InstalledPluginsForHost(const std::filesystem::path& root,
    const std::vector<BundledUpdate>& bundles,std::map<std::string,std::string>& failures){
    auto records=PluginInstaller::InstalledRecords(root,&failures);
    std::set<std::string> bundledIDs;
    for(const auto& bundle:bundles)bundledIDs.insert(bundle.id);
    // Leave other builds' bundles on disk, outside this host's sessions and update checks.
    std::erase_if(records,[&](const InstalledPlugin& app){
        return app.source==PackageSource::Bundled&&!bundledIDs.contains(app.id);
    });
    return records;
}

std::vector<BundledUpdateResult> UpdateInstalledBundles(const std::filesystem::path& root,
    const std::filesystem::path& staging,const HostCompatibility& host,const std::vector<BundledUpdate>& updates,
    const std::function<void(const std::string&)>& beforeReplace){
    std::set<std::string> ids;for(const auto& item:updates)if(!ids.insert(item.id).second)throw std::invalid_argument("duplicate_update_id");
    std::vector<BundledUpdateResult> results;
    for(const auto& item:updates){
        BundledUpdateResult result;result.id=item.id;
        try{
            auto installed=PluginInstaller::Inspect(root,item.id,[&](const InstalledPlugin& state,const std::string& bytes,const std::filesystem::path& current){
                if(state.source==PackageSource::Bundled&&IsPluginPackagePath(item.archive)&&
                   PluginArchiveSha256(item.archive)==state.sha256)
                    result.currentManifest=ReadPluginManifest(bytes,host,state.source,current);
            });
            if(!installed&&item.installIfNew){
                auto payload=PreparePluginPackage(item.archive,staging,host,PackageSource::Bundled);
                if(payload.Manifest().id!=item.id)throw std::invalid_argument("bundle_identity_mismatch");
                result.bundledVersion=payload.Manifest().version;
                PluginInstaller::Install(payload,root,host,InstallIntent::Install);
                PluginInstaller::SetEnabled(root,item.id,true);
                result.status=BundledUpdateStatus::Updated;
            }else if(!installed||!installed->installed)result.status=BundledUpdateStatus::NotInstalled;
            else if(installed->source!=PackageSource::Bundled)result.status=BundledUpdateStatus::ThirdParty;
            else if(result.currentManifest){
                result.verifiedSha256=installed->sha256;
                result.previousVersion=result.bundledVersion=installed->version;
                result.status=BundledUpdateStatus::Current;
            }else{
                result.previousVersion=installed->version;
                auto payload=PreparePluginPackage(item.archive,staging,host,PackageSource::Bundled);
                if(payload.Manifest().id!=item.id)throw std::invalid_argument("bundle_identity_mismatch");
                result.bundledVersion=payload.Manifest().version;
                auto comparison=ComparePluginVersions(result.bundledVersion,installed->version);
                if(comparison<0)result.status=BundledUpdateStatus::NewerInstalled;
                else if(comparison==0){
                    if(payload.Sha256()!=installed->sha256)throw std::invalid_argument("same_version_payload_changed");
                    result.status=BundledUpdateStatus::Current;
                }else{
                    if(beforeReplace)beforeReplace(item.id);
                    PluginInstaller::Install(payload,root,host,InstallIntent::AutomaticUpdate);
                    result.status=BundledUpdateStatus::Updated;
                }
            }
        }catch(const InstallError& e){result.error=e.code;result.status=e.code=="committed_cleanup_pending"?BundledUpdateStatus::CleanupPending:BundledUpdateStatus::Failed;}
        catch(const PackageError& e){result.error=e.code;}
        catch(const ManifestError& e){result.error=e.code;}
        catch(const std::exception& e){result.error=e.what();}
        results.push_back(std::move(result));
    }
    return results;
}
}
