void PollPreview(){
    if(busy||rendering||!IsWindowEnabled(mainWindow)||!previewJob.valid()||
       previewJob.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    KillTimer(mainWindow,PreviewTimer);
    try{previewFile=previewJob.get();}catch(const std::exception&){previewFile.clear();}
    if(stopPreview)previewID.clear();
    if(page==Details)AppendDetailPreview();
}
// UI command handlers and the transaction boundary. No new package starts
// business on first install. Stopping a running app always allows it to veto.
void OpenAppSettings(const std::string& id){
    if(!registeredApps.contains(id))return;
    importedID=id;
    Navigate(id=="official.screenshot"?CaptureSettings:id=="official.pin"?PinSettings:
             id=="official.capture-pin"?CapturePinSettings:ImportedSettings);
}
void FinishWelcome(){
    SaveHostState(dataRoot,HostStateFile::Welcome,"done");
    welcomeSelection.clear();
    Navigate(Home);
}
void RefreshMarketView(){
    if(page!=Welcome&&page!=Discover&&page!=Home&&page!=My&&page!=Details)return;
    if(!IsWindowVisible(mainWindow)||IsIconic(mainWindow)||busy||rendering||liveResize||searchComposing){
        pageRefreshPending=true;
        return;
    }
    if(page==Details)LoadDetailManifest();
    Relayout();
}
void CompleteTransfer(const std::wstring& error,bool cancelled){
    const auto id=transfers.front()->id;
    transfers.pop_front();
    ++batchComplete;
    (cancelled||!error.empty()?batchUnfinished:batchInstalled).push_back(id);
    if(cancelled)batchCancelled=true;
    else if(!error.empty()){
        ++batchFailed;
        marketErrors[id]=error;
        marketNotice=UsageName(id)+L" · "+error;
    }else welcomeSelection.erase(id);
    if(!MarketActive()){
        const bool leaving=welcomeBatch&&page==Welcome&&!batchFailed&&!batchCancelled;
        welcomeBatch=false;
        if(!batchFailed){
            marketNotice=batchCancelled?(context.english?L"Cancelled. Installed apps were kept.":L"已取消，已安装的轻应用已保留。"):
                std::wstring{};
        }
        if(page!=Welcome&&batchCount>1){
            auto summary=[](const std::vector<std::string>& items,const wchar_t* zh,const wchar_t* en){
                if(items.empty())return std::wstring{};
                auto line=(context.english?en:zh)+std::to_wstring(items.size())+L" · ";
                for(size_t i=0;i<items.size();++i){
                    if(i)line+=context.english?L", ":L"、";
                    line+=UsageName(items[i]);
                }
                return line;
            };
            marketNotice=summary(batchUnfinished,L"未完成 ",L"Unfinished ");
            if(!batchUnfinished.empty()&&!batchInstalled.empty())marketNotice+=L"\n";
            marketNotice+=summary(batchInstalled,L"已完成 ",L"Completed ");
        }
        KillTimer(mainWindow,MarketTimer);
        if(leaving){FinishWelcome();return;}
    }
}
void QueueMarket(const std::vector<std::string>& ids){
    if(!MarketActive()){
        batchComplete=batchFailed=batchCount=0;
        batchInstalled.clear();batchUnfinished.clear();
        batchCancelled=false;
        welcomeBatch=page==Welcome;
        marketNotice.clear();
    }
    for(const auto& id:ids){
        if(MarketPending(id)||(registeredApps.contains(id)&&!HasMarketUpdate(id)))continue;
        marketErrors.erase(id);
        if(!MarketAvailable(id)){marketNotice=MarketError(id);batchUnfinished.push_back(id);++batchFailed;continue;}
        transfers.push_back(std::make_shared<MarketTransfer>(*MarketRelease(id)));
        ++batchCount;
    }
    if(MarketActive())SetTimer(mainWindow,MarketTimer,60,nullptr);
    RefreshMarketView();
}
void CancelMarket(const std::string& id={}){
    if(!MarketActive())return;
    if(id.empty()||transfers.front()->id==id)transfers.front()->cancel=true;
    for(auto i=std::next(transfers.begin());i!=transfers.end();){
        if(id.empty()||(*i)->id==id){batchUnfinished.push_back((*i)->id);i=transfers.erase(i);++batchComplete;batchCancelled=true;}
        else ++i;
    }
    RefreshMarketView();
}
std::wstring TransferError(std::string_view code){
    const bool en=context.english;
    if(code=="download_failed")return en?L"Download failed. Check the network or mirror.":L"下载失败，请检查网络或本地市场。";
    if(code=="download_size"||code=="package_mismatch")return en?L"Package verification failed.":L"安装包校验失败，请重试。";
    if(code=="catalog_expired"||code=="catalog_stale")return en?L"Refresh the catalog and retry.":L"目录已变更或过期，请刷新后重试。";
    if(code=="close_denied")return en?L"Close cancelled. Your original version was kept.":L"已取消关闭，保留原版本。";
    return (en?L"Install failed · ":L"安装未完成 · ")+Wide(std::string(code));
}
void CommitMarket(const std::shared_ptr<MarketTransfer>& job,std::shared_ptr<PreparedPlugin> package){
    const auto id=job->id;
    auto item=MarketRelease(id);
    if(!item||!MarketAvailable(id)||package->Manifest().id!=id||item->version!=package->Manifest().version||
        job->sha256!=item->sha256||item->sha256!=package->Sha256()||(registeredApps.contains(id)&&!HasMarketUpdate(id)))
        throw std::runtime_error("catalog_stale");
    const bool updating=registeredApps.contains(id);
    job->committing=true;
    Begin([job,package,id,updating](Result& result){
        result.marketCommit=true;
        result.app=id;
        bool stopped=false;
        try{
            if(job->cancel)throw std::runtime_error("cancelled");
            if(updating){if(!CloseSession(id))throw std::runtime_error("close_denied");stopped=true;}
            if(job->cancel)throw std::runtime_error("cancelled");
            if(!marketCatalog.IsCurrent())throw std::runtime_error("catalog_expired");
            // Reinstalling preserves history, but never revives an earlier consent.
            if(!updating&&id==clipboard::ID){
                auto settings=ReadLightAppSettings(dataRoot,id);
                if(settings.erase("collectionEnabled"))SaveLightAppSettings(dataRoot,id,settings);
            }
            result.installationChanged=true;
            PluginInstaller::Install(*package,dataRoot,WindowsHost,updating?InstallIntent::Update:InstallIntent::InstallEnabled);
            result.status=context.english?L"Light app installed.":L"轻应用安装完成。";
        }catch(const std::exception& e){
            result.marketCancelled=job->cancel||std::string_view(e.what())=="cancelled";
            if(!result.marketCancelled)result.marketError=TransferError(e.what());
        }
        if(stopped){
            try{SyncBackgroundApp(id);}catch(const std::exception&){
                result.status=context.english?L"Check background settings.":L"请检查后台运行设置。";
            }
        }
    });
}
void PollMarket(){
    using namespace std::chrono_literals;
    if(busy||rendering||!IsWindowEnabled(mainWindow)||updateRestartRequested)return;
    if(MarketRefreshing()){
        if(marketRefresh.wait_for(0s)!=std::future_status::ready)return;
        bool changed=false;
        try{
            auto previous=marketCatalog.serial;
            marketCatalog=marketRefresh.get();
            marketNotice.clear();
            changed=previous!=marketCatalog.serial;
            if(changed)marketErrors.clear();
            if(page==Welcome&&previous==0)WelcomeDefaults();
        }catch(const std::exception&){
            marketNotice=marketCatalog.IsCurrent()?
                (context.english?L"Offline. Using the last verified catalog.":L"暂时无法刷新，正在使用已验证的本地目录。"):
                (context.english?L"Catalog unavailable. Please retry.":L"暂无有效目录，请重新刷新。");
        }
        if(!MarketActive())KillTimer(mainWindow,MarketTimer);
        if(page==My||page==Discover||page==Welcome||(changed&&(page==Details||page==Home)))RefreshMarketView();
    }
    if(!MarketActive())return;
    const auto job=transfers.front();
    if(job->committing)return;
    try{
        if(!job->download.valid()&&!job->cancel){
            if(!MarketAvailable(job->id)||MarketRelease(job->id)->sha256!=job->sha256)throw std::runtime_error("catalog_stale");
            // The queue owns the job until the future is consumed or joined at shutdown.
            job->download=std::async(std::launch::async,[task=job.get()]{
                return marketStore->Prepare(task->id,staging,task->cancel,[task](unsigned percent){
                    task->progress=std::min(99u,percent);
                });
            });
            return;
        }
        if(job->download.valid()&&job->download.wait_for(0s)!=std::future_status::ready){
            if(job->painted!=job->progress){
                job->painted=job->progress.load();
                if(page==Welcome)RefreshMarketView();
                else for(auto control:controls){
                    const auto index=GetDlgCtrlID(control)-30000;
                    if(index>=0&&index<static_cast<int>(Catalog.size())&&Catalog[index].id==job->id){
                        SetWindowTextW(control,MarketActionLabel(job->id).c_str());
                        InvalidateRect(control,nullptr,FALSE);
                    }
                }
            }
            return;
        }
        if(job->cancel)CompleteTransfer({},true);
        else{
            auto package=std::make_shared<PreparedPlugin>(job->download.get());
            CommitMarket(job,std::move(package));
            return;
        }
    }catch(const std::exception& e){
        if(MarketActive()&&transfers.front()==job)CompleteTransfer(TransferError(e.what()),job->cancel);
        else throw;
    }
    RefreshMarketView();
}
void UninstallApp(std::string id){
    if(!registeredApps.contains(id)||MarketPending(id)||busy)return;
    const auto name=UsageName(id);
    if(!ui::ConfirmReminder(mainWindow,{{L"卸载轻应用",L"确定卸载「"+name+L"」吗？",L"仅移除运行文件，保留设置、快捷键和个人数据。",L"卸载",L"取消"},
        {L"Uninstall light app",L"Uninstall "+name+L"?",L"Settings, shortcuts and personal data will be kept.",L"Uninstall",L"Cancel"}},context))return;
    if(busy||MarketPending(id))return;
    marketErrors.erase(id);
    marketNotice.clear();
    Begin([id](Result& result){
        result.app=id;
        if(!CloseSession(id)){result.status=L"已保留轻应用";return;}
        result.installationChanged=true;
        PluginInstaller::Uninstall(dataRoot,id);
        result.status=context.english?L"Uninstalled. Data kept.":L"轻应用已卸载，数据已保留。";
    });
}
void ImportMarketFile(){
    if(busy)return;
    std::array<wchar_t,32768> file{};
    OPENFILENAMEW picker{sizeof(picker)};
    picker.hwndOwner=mainWindow;
    picker.lpstrFilter=L"ZBox (*.zbox, *.zhplugin)\0*.zbox;*.zhplugin\0\0";
    picker.lpstrFile=file.data();
    picker.nMaxFile=static_cast<DWORD>(file.size());
    picker.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_EXPLORER|OFN_ALLOWMULTISELECT;
    if(!GetOpenFileNameW(&picker))return;
    std::vector<std::filesystem::path> paths;
    const auto first=std::filesystem::path(file.data());
    const auto* next=file.data()+wcslen(file.data())+1;
    if(!*next)paths.push_back(first);
    else for(;*next;next+=wcslen(next)+1)paths.push_back(first/next);
    std::wstring names;
    for(const auto& path:paths){
        if(_wcsicmp(path.extension().c_str(),L".zbox")&&_wcsicmp(path.extension().c_str(),L".zhplugin")){
            Notice(context.english?L"Select .zbox or .zhplugin files.":L"请选择 .zbox 或 .zhplugin 文件。");return;
        }
        if(names.size()<130)names+=(names.empty()?L"":L"、")+path.filename().wstring();
    }
    if(paths.size()>1)names+=context.english?L" ("+std::to_wstring(paths.size())+L" files)":L"（共 "+std::to_wstring(paths.size())+L" 个文件）";
    if(!ui::ConfirmReminder(mainWindow,{{L"导入本地轻应用",names,L"本地轻应用可能运行本机程序，请确认来源可信。",L"导入",L"取消"},
        {L"Import light apps",names,L"Local apps may run native code. Only import from trusted sources.",L"Import",L"Cancel"}},context))return;
    Begin([paths=std::move(paths)](Result& result){
        unsigned imported=0;
        std::wstring failed;
        for(const auto& path:paths){
            try{
                auto package=PreparePluginPackage(path,staging,WindowsHost,PackageSource::LocalImport);
                const auto& app=package.Manifest();
                auto old=PluginInstaller::Read(dataRoot,app.id);
                const bool updating=old&&old->installed;
                if(updating&&ComparePluginVersions(app.version,old->version)<=0)throw std::runtime_error("version_not_newer");
                if(updating&&!CloseSession(app.id))throw std::runtime_error("close_denied");
                // A batch can change multiple registrations, so refresh the full inventory once.
                result.installationChanged=true;
                PluginInstaller::Install(package,dataRoot,WindowsHost,updating?InstallIntent::Update:InstallIntent::InstallEnabled);
                ++imported;
            }catch(const std::exception& error){
                if(!failed.empty())failed+=L"\n";
                failed+=path.filename().wstring()+L" · "+TransferError(error.what());
            }
        }
        result.notice=(context.english?L"Imported ":L"导入成功 ")+std::to_wstring(imported)+L" / "+std::to_wstring(paths.size());
        if(!failed.empty())result.notice+=L"\n"+failed;
    });
}

bool MarketCommand(int command,HWND source){
    if(command<30000||command>=35000)return false;
    if(busy)return true;
    if(command>=31000){
        auto index=static_cast<size_t>(command%1000);
        if(index>=importedApps.size())return true;
        auto id=importedApps[index].id;
        if(id.starts_with("official."))return true;
        if(command<32000)UninstallApp(id);
        else if(command<33000)ToggleLightApp(id);
        else if(command<34000){
            if(registeredApps.at(id).enabled)OpenImported(id);
            else ToggleLightApp(id);
        }else OpenAppSettings(id);
        return true;
    }
    if(command<30500||(command>=30700&&command<30900)){
        const auto index=static_cast<size_t>(command%100);
        if(index>=Catalog.size())return true;
        auto& app=Catalog[index];
        std::string id=app.id;
        switch(command/100){
        case 300:
            if(MarketPending(id))CancelMarket(id);
            else if(!registeredApps.contains(id)||HasMarketUpdate(id))QueueMarket({id});
            else if(!registeredApps.at(id).enabled)ToggleLightApp(id);
            else if(std::string_view(app.homeEntry)=="settings")OpenAppSettings(id);
            else if(id=="official.screenshot")Capture(CaptureMode::Region);
            else if(id=="official.pin")PinSource(Op::Ready);
            else OpenImported(id);
            break;
        case 301:UninstallApp(id);break;
        case 302:if(registeredApps.contains(id)&&!MarketPending(id))ToggleLightApp(id);break;
        case 303:case 307:OpenAppSettings(id);break;
        case 304:
            if(page==Welcome&&!MarketActive()&&!registeredApps.contains(id)&&MarketAvailable(id)){
                if(!welcomeSelection.erase(id))welcomeSelection.insert(id);
                marketErrors.clear();marketNotice.clear();
                Relayout();
            }
            break;
        case 308:ShowMarketMenu(static_cast<int>(index),source);break;
        }
        return true;
    }
    switch(command){
    case 30500:if(page==Welcome&&!MarketActive())FinishWelcome();break;
    case 30501:
        if(page==Welcome&&!MarketActive()&&!welcomeSelection.empty())
            QueueMarket({welcomeSelection.begin(),welcomeSelection.end()});
        break;
    case 30502:marketErrors.clear();marketNotice.clear();welcomeSelection.clear();Relayout();break;
    case 30503:marketErrors.clear();marketNotice.clear();WelcomeDefaults();Relayout();break;
    case 30504:CancelMarket();break;
    case 30505:case 30506:{
        std::vector<std::string> ids;
        for(auto& app:Catalog)if(command==30505?(MarketFailed(app.id)&&(page!=Welcome||welcomeSelection.contains(app.id))):HasMarketUpdate(app.id))ids.emplace_back(app.id);
        if(!ids.empty())QueueMarket(ids);
        break;
    }
    case 30507:RefreshMarket(true);RefreshMarketView();break;
    case 30508:ImportMarketFile();break;
    case 30509:Navigate(Discover);break;
    case 30600:welcomeCategory=welcomeCategory<0?0:-1;scrollY=0;RenderPage();break;
    case 30601:case 30602:case 30603:case 30604:case 30605:
        welcomeCategory=command-30601;scrollY=0;RenderPage();break;
    case 30610:case 30611:case 30612:
        installedFilter=command-30610;scrollY=0;RenderPage();break;
    case 30613:Navigate(My);break;
    case 30620:case 30621:
        ShellExecuteW(mainWindow,L"open",command==30620?L"ms-settings:privacy-microphone":L"ms-settings:privacy-webcam",nullptr,nullptr,SW_SHOWNORMAL);
        break;
    default:return false;
    }
    return true;
}
