// Market state lives on the UI thread. Transfers are independent of the selected
// page. Only the final commit uses the session worker (as do open/stop/disable).
constexpr UINT_PTR MarketTimer=84;
std::unique_ptr<market::Store> marketStore;
market::Snapshot marketCatalog;
std::future<market::Snapshot> marketRefresh;
std::atomic_bool stopRefresh=false;
std::wstring marketNotice;
std::map<std::string,std::wstring> marketErrors;
std::set<std::string> welcomeSelection;
int detailOrigin=Discover;
std::wstring detailQuery;
int detailScroll=0;
ULONGLONG lastMarketCheck=0;
struct MarketTransfer {
    std::string id,sha256;
    std::atomic_bool cancel=false;
    std::atomic_uint progress=0;
    std::future<PreparedPlugin> download;
    unsigned painted=0;
    bool committing=false;
    explicit MarketTransfer(const market::Release& item):id(item.id),sha256(item.sha256){}
};
std::deque<std::shared_ptr<MarketTransfer>> transfers;
unsigned batchCount=0,batchComplete=0,batchFailed=0;
bool welcomeBatch=false,batchCancelled=false;
std::vector<std::string> batchInstalled,batchUnfinished;

const market::Release* MarketRelease(const std::string& id){
    const auto i=marketCatalog.releases.find(id);
    return i==marketCatalog.releases.end()?nullptr:&i->second;
}
bool MarketAvailable(const std::string& id){
    auto item=MarketRelease(id);
    return item&&item->compatibilityIssue.empty()&&marketCatalog.IsCurrent()&&!unreadableAppRecords.contains(id);
}
bool HasMarketUpdate(const std::string& id){
    const auto old=registeredApps.find(id);
    return old!=registeredApps.end()&&MarketAvailable(id)&&
        ComparePluginVersions(MarketRelease(id)->version,old->second.version)>0;
}
bool MarketActive(){return !transfers.empty();}
bool MarketRefreshing(){return marketRefresh.valid();}
bool MarketFailed(const std::string& id){return marketErrors.contains(id);}
bool MarketPending(const std::string& id){
    return std::any_of(transfers.begin(),transfers.end(),[&](const auto& job){return job->id==id;});
}
std::wstring MarketError(const std::string& id){
    auto error=marketErrors.find(id);
    if(error!=marketErrors.end())return error->second;
    if(unreadableAppRecords.contains(id))return context.english?L"Check installed files":L"请检查已安装的文件";
    if(!MarketRelease(id)||!marketCatalog.IsCurrent())return context.english?L"Refresh the catalog":L"请刷新轻应用目录";
    auto& item=*MarketRelease(id);
    if(item.compatibilityIssue=="host_too_old")return (context.english?L"Requires ZBox ":L"需要 ZBox ")+Wide(item.minimumHostVersion);
    if(item.compatibilityIssue=="host_too_new")return (context.english?L"Supports up to ZBox ":L"最高支持 ZBox ")+Wide(item.maximumHostVersion);
    if(!item.compatibilityIssue.empty())return context.english?L"Incompatible release":L"与当前系统或宿主不兼容";
    return {};
}
std::wstring MarketSize(uint64_t bytes){
    if(!bytes)return L"—";
    wchar_t value[48]{};
    if(bytes<1048576)swprintf_s(value,L"%llu KB",(bytes+1023)/1024);
    else swprintf_s(value,L"%.1f MB",bytes/1048576.);
    return value;
}
unsigned MarketProgress(){
    return batchCount?(batchComplete*100+(MarketActive()?transfers.front()->progress.load():0))/batchCount:0;
}
std::wstring MarketActionLabel(const std::string& id){
    const bool en=context.english;
    if(MarketPending(id)){
        if(id!=transfers.front()->id)return en?L"Cancel":L"取消排队";
        auto& job=*transfers.front();
        if(job.committing)return en?L"Installing":L"安装中";
        if(job.cancel)return en?L"Cancelling":L"取消中";
        return std::to_wstring(job.progress.load())+(en?L"% Cancel":L"% 取消");
    }
    if(MarketFailed(id))return en?L"Retry":L"重试";
    if(HasMarketUpdate(id))return en?L"Update":L"更新";
    auto state=registeredApps.find(id);
    if(state==registeredApps.end()){
        if(!MarketAvailable(id))return en?L"Unavailable":L"不可安装";
        return en?L"Install":L"安装";
    }
    if(!state->second.enabled)return en?L"Enable":L"启用";
    for(auto& app:Catalog)if(app.id==id&&std::string_view(app.homeEntry)=="settings")return en?L"Settings":L"设置";
    return en?L"Open":L"打开";
}
void WelcomeDefaults(){
    welcomeSelection.clear();
    for(const auto& [id,item]:marketCatalog.releases)
        if(item.preselected&&!registeredApps.contains(id)&&MarketAvailable(id))welcomeSelection.insert(id);
}
void LoadMarket(){
    std::filesystem::path mirror;
    if(market::embedded::Development&&std::filesystem::is_regular_file(ExeDirectory()/L"Market"/L"catalog.json"))
        mirror=ExeDirectory()/L"Market";
#ifdef ZBOX_HOST_VALIDATION
    if(auto path=Argument(L"--validation-market");!path.empty())mirror=std::filesystem::absolute(path);
#endif
    marketStore=std::make_unique<market::Store>(dataRoot,WindowsHost,mirror);
    try{marketCatalog=marketStore->Load();}catch(const std::exception&){/* Offline display metadata is built into the host. */}
    if(!marketCatalog.IsCurrent())marketNotice=context.english?L"Please refresh the catalog.":L"请刷新轻应用目录。";
    if(ReadHostState(dataRoot,HostStateFile::Welcome)=="pending"){
        if(registeredApps.empty()){page=Welcome;WelcomeDefaults();}
        else SaveHostState(dataRoot,HostStateFile::Welcome,"done");
    }
}
// Only one details preview is requested at a time. A late response can never
// replace another app's artwork or a newer version of the same release.
constexpr UINT_PTR PreviewTimer=85;
std::future<std::filesystem::path> previewJob;
std::atomic_bool stopPreview=false;
std::string previewID,previewHash;
std::filesystem::path previewFile;
std::filesystem::path MarketPreview(const std::string& id){
    auto release=MarketRelease(id);
    if(!release||release->screenshotSha256.empty()||!marketCatalog.IsCurrent())return {};
    if(previewID==id&&previewHash==release->screenshotSha256)return previewFile;
    if(previewJob.valid()){stopPreview=true;return {};}
    previewID=id;previewHash=release->screenshotSha256;previewFile.clear();stopPreview=false;
    previewJob=std::async(std::launch::async,[id]{return marketStore->Screenshot(id,stopPreview);});
    SetTimer(mainWindow,PreviewTimer,120,nullptr);
    return {};
}
void ShutdownMarket(){
    stopPreview=true;
    KillTimer(mainWindow,PreviewTimer);
    if(previewJob.valid())previewJob.wait();
    KillTimer(mainWindow,MarketTimer);
    stopRefresh=true;
    if(MarketRefreshing())marketRefresh.wait();
    for(auto& item:transfers){
        item->cancel=true;
        if(item->download.valid())item->download.wait();
    }
    transfers.clear();
}
void RefreshMarket(bool force=false){
    if(!marketStore||MarketRefreshing()||MarketActive()||(!force&&lastMarketCheck&&GetTickCount64()-lastMarketCheck<60000))return;
    lastMarketCheck=GetTickCount64();
    marketRefresh=std::async(std::launch::async,[]{return marketStore->Refresh(stopRefresh);});
    SetTimer(mainWindow,MarketTimer,80,nullptr);
}
