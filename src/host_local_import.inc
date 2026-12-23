// Keep at most one extracted package alive. Offline web apps always get
// their own review, even after the user trusts the source of a batch.
void ShowLocalDetails(std::string id,std::wstring receipt={}){
    localDetailID=std::move(id);
    localReceipt=std::move(receipt);
    Navigate(LocalDetails);
}
std::wstring LocalExtensionError(){
    return SettingsText(L"仅支持 .zbox 文件。请重新选择，未导入任何文件。",L"Only .zbox files are supported. No files were imported. Select the packages again.");
}
std::wstring LocalFailure(const std::exception& error){
    auto manifest=dynamic_cast<const ManifestError*>(&error);
    auto install=dynamic_cast<const InstallError*>(&error);
    const std::string code=manifest?manifest->code:install?install->code:error.what();
    const auto t=SettingsText;
    if(code=="invalid_package_extension")return LocalExtensionError();
    if(code=="incompatible_platform")return t(L"此文件不支持当前平台。请选择支持 Windows x64 的轻应用包。",L"Choose a package that supports Windows x64.");
    if(code=="reserved_or_unqualified_id")return t(L"轻应用 ID 无效。官方和开发保留 ID 不能用于本地导入。",L"Invalid ID. Reserved official and dev IDs cannot be imported.");
    if(code=="host_too_old")return t(L"此包需要更高版本的 ZBox，请先更新宿主。",L"Update ZBox before importing this package.");
    if(code=="host_too_new"||code=="incompatible_host"||code=="incompatible_protocol"||code=="incompatible_bridge"||code=="unsupported_schema")
        return t(L"此包与当前 ZBox 版本不兼容，请向开发者索取兼容的文件。",L"This package is incompatible with ZBox. Ask the developer for a compatible file.");
    if(code=="repair_unavailable"||code=="tree_changed")return t(L"安装文件已发生变化。请选择当初导入的同一份原包进行修复。",L"Installed files changed. Select the original archive to repair the app.");
    if(code=="wrong_app")return t(L"所选文件的轻应用 ID 与当前应用不符。",L"The selected package has a different light app ID.");
    if(code=="same_package")return t(L"此版本已经安装，无需重复导入。",L"This version is already installed.");
    if(code=="version_conflict")return t(L"相同版本的文件内容不同，无法覆盖。请向开发者索取新版。",L"Different files have the same version. Ask the developer for a newer release.");
    if(code=="version_not_newer")return t(L"本地已有更高版本。请在版本管理中恢复上一版本。",L"A newer version is installed. Use version recovery to restore a previous one.");
    if(code=="incompatible_data_version")return t(L"数据版本不一致，无法安全替换。已保留原版本与数据。",L"The data formats differ. Your original version and data were kept.");
    if(code=="rollback_unavailable")return t(L"没有可用的上一版本，或备份已损坏。",L"The previous version is unavailable or damaged.");
    if(code=="close_denied")return t(L"已取消关闭。原版本和未保存的内容已保留。",L"Closing was cancelled. Your previous version and unsaved work were kept.");
    if(code=="data_changed")return t(L"本地数据状态已变化，请重新选择安装包并确认。",L"Local data changed. Select the package again to review it.");
    if(code=="source_mismatch")return t(L"此包与已安装轻应用的来源或运行方式不同，无法替换。",L"The source or runtime differs from the installed app.");
    if(code=="unsupported_capability")return t(L"轻应用申请了当前离线模式不支持的权限。",L"This app requires a permission that is unavailable offline.");
    if(manifest)return t(L"请让开发者检查清单字段 ",L"Ask the developer to check the manifest field ")+Wide(manifest->field)+L" · "+Wide(code);
    return t(L"请检查文件是否完整、是否为有效的轻应用包。",L"Check that the package is complete and valid. ")+L"  "+Wide(code);
}
void ReviewNext(const std::shared_ptr<LocalReview>& review);
void AdvanceLocal(const std::shared_ptr<LocalReview>& review,const std::string& installed={}){
    if(localReview!=review)return;
    review->package.reset();
    review->reinstall=false;
    const bool repaired=review->repair;
    review->repair=false;
    review->repairGrants.clear();
    review->icon={};
    review->error.clear();
    review->paths.pop_front();
    if(!installed.empty())++review->installed;
    if(!review->paths.empty()){
        // Drop the old header and buttons before the worker takes the next snapshot.
        if(page==LocalPreview)RenderPage();
        ReviewNext(review);
        return;
    }
    localReview.reset();
    installedFilter=0;
    if(review->total==1&&!installed.empty()&&LocalManifest(installed)){
        const auto& state=registeredApps.at(installed);
        const auto prefix=repaired?SettingsText(L"已修复 ",L"Repaired "):review->rollback?SettingsText(L"已恢复 ",L"Restored "):SettingsText(L"已安装 ",L"Installed ");
        const auto suffix=state.enabled?SettingsText(L"。点击「打开」开始使用。",L". Click Open to start."):
            SettingsText(L"。已保留停用状态。",L". The app remains disabled.");
        ShowLocalDetails(installed,prefix+UsageName(installed)+L" "+Wide(state.version)+suffix);
        return;
    }
    if(!review->expectedID.empty()&&LocalManifest(review->expectedID)){
        ShowLocalDetails(review->expectedID);
        return;
    }
    Navigate(My);
    if(review->installed||review->total>1){
        marketNotice=SettingsText(L"导入成功 ",L"Imported ")+std::to_wstring(review->installed)+L" / "+std::to_wstring(review->total);
        RenderPage();
    }
}
bool RetainedLocalData(const std::string& id,const std::optional<InstalledPlugin>& state){
    return state?!state->installed:std::filesystem::exists(IoPath(dataRoot/L"business"/Wide(id)));
}
void CommitLocal(const std::shared_ptr<LocalReview>& review){
    if(busy||!review||!review->package||!review->error.empty())return;
    const auto package=review->package;
    const auto& app=package->Manifest();
    const bool updating=AppInstalled(app.id);
    const auto oldSHA=review->repair?package->Sha256():updating?registeredApps.at(app.id).sha256:std::string{};
    const auto intent=review->repair?InstallIntent::Repair:review->rollback?InstallIntent::Rollback:
        updating?InstallIntent::Update:InstallIntent::InstallEnabled;
    Begin([review,package,oldSHA,intent](Result& result){
        const auto id=package->Manifest().id;
        try{
            const auto current=PluginInstaller::ReviewLocal(dataRoot,*package,review->rollback);
            if((current&&current->needsRepair)!=review->repair||
               (review->repair&&current->grants!=review->repairGrants))throw std::runtime_error("data_changed");
            if((current&&current->installed?current->sha256:std::string{})!=oldSHA)throw std::runtime_error("source_mismatch");
            if(intent==InstallIntent::InstallEnabled&&localApp::Offline(package->Manifest())&&
               RetainedLocalData(id,current)!=review->reinstall)throw std::runtime_error("data_changed");
            if(!oldSHA.empty()&&!CloseSession(id))throw std::runtime_error("close_denied");
            result.app=id;
            result.installationChanged=true;
            PluginInstaller::Install(*package,dataRoot,WindowsHost,intent);
            result.completed=[review,id]{AdvanceLocal(review,id);};
        }catch(const std::exception& error){
            const auto text=LocalFailure(error);
            result.completed=[review,text]{
                if(localReview!=review)return;
                review->error=text;
                review->package.reset();
                scrollY=0;
                Navigate(LocalPreview);
            };
        }
    });
}
void ConfirmLocalReview(){
    auto review=localReview;
    if(!review||!review->package||busy||!review->error.empty())return;
    const auto& app=review->package->Manifest();
    if(!localApp::Offline(app))return;
    const bool update=AppInstalled(app.id);
    const auto name=Wide(localApp::Name(app,context.english));
    const auto detail=Wide(app.id);
    const std::wstring zh=review->repair?L"修复":review->rollback?L"恢复":update?L"更新":review->reinstall?L"重装并沿用":L"导入";
    const std::wstring en=review->repair?L"Repair":review->rollback?L"Restore":update?L"Update":review->reinstall?L"Reinstall":L"Import";
    const auto message=review->repair?
        SettingsText(L"将用原始安装包替换受损文件，保留已有数据、设置、授权和启停状态。",L"Restore damaged files from the original package and keep data, settings, permissions and enabled state."):
        review->rollback?
        SettingsText(L"恢复上一版本会关闭当前窗口。保留现有数据、设置和启停状态。",L"Restoring closes the app. Your data, settings and enabled state are kept."):
        update?SettingsText(L"无法确认此包来自原作者。更新会关闭当前窗口，请先保存工作并核对来源。",L"The publisher is unverified. Updating closes the app. Save your work and verify the source."):
        review->reinstall?SettingsText(L"开发者身份未经验证。重装后，此轻应用可以沿用本机保留的设置和数据。请确认文件来源可信。",L"The publisher is unverified. Reinstalling gives this app access to its retained settings and data. Verify the source before continuing."):
        SettingsText(L"开发者身份未经验证。仅导入可信来源的文件。安装后不会自动运行。",L"The publisher is unverified. Import only trusted files. This app will not start automatically.");
    if(ui::ConfirmReminder(mainWindow,{{zh+L"「"+name+L"」？",message,detail,zh,L"取消"},
            {en+L" "+name+L"?",message,detail,en,L"Cancel"}},context)&&localReview==review)
        CommitLocal(review);
}
void ShowLocalReview(const std::shared_ptr<LocalReview>& review,std::shared_ptr<PreparedPlugin> package,std::wstring error){
    if(localReview!=review)return;
    review->package=std::move(package);
    review->error=std::move(error);
    scrollY=0;
    if(review->package&&review->error.empty()){
        if(!localApp::Offline(review->package->Manifest())){
            if(!review->sourceConfirmed){
                std::wstring names;
                for(const auto& file:review->paths){
                    if(names.size()>130){names+=L"…";break;}
                    names+=(names.empty()?L"":L"、")+file.filename().wstring();
                }
                review->sourceConfirmed=ui::ConfirmReminder(mainWindow,
                    {{L"导入本地轻应用",names,L"轻应用可能运行本机程序。请确认所有文件来源可信。离线 Web 轻应用将逐一预览。",L"导入",L"取消"},
                     {L"Import light apps",names,L"Light apps may run native code. Only import files from trusted sources. Offline web apps will be reviewed individually.",L"Import",L"Cancel"}},context);
            }
            if(localReview!=review)return;
            if(review->sourceConfirmed)CommitLocal(review);
            else{localReview.reset();Navigate(My);}
            return;
        }
        try{review->icon=LocalPreviewIcon(review->package->IconBytes());}catch(const PackageError&){review->icon={};}
    }
    Navigate(LocalPreview);
}
void ReviewNext(const std::shared_ptr<LocalReview>& review){
    Begin([review](Result& result){
        std::shared_ptr<PreparedPlugin> package;
        std::wstring failure;
        bool reinstall=false,repair=false;
        std::vector<std::string> repairGrants;
        try{
            package=std::make_shared<PreparedPlugin>(review->rollback?
                PluginInstaller::PrepareRollback(dataRoot,review->expectedID,staging,WindowsHost):
                PreparePluginPackage(review->paths.front(),staging,WindowsHost,PackageSource::LocalImport));
            const auto& app=package->Manifest();
            if(!review->expectedID.empty()&&app.id!=review->expectedID)throw std::runtime_error("wrong_app");
            const auto old=PluginInstaller::ReviewLocal(dataRoot,*package,review->rollback);
            reinstall=localApp::Offline(app)&&RetainedLocalData(app.id,old);
            repair=old&&old->needsRepair;
            if(repair)repairGrants=old->grants;
        }catch(const std::exception& error){
            failure=LocalFailure(error);
            package.reset();
        }
        result.completed=[review,package,failure,reinstall,repair,repairGrants]{
            review->reinstall=reinstall;
            review->repair=repair;
            review->repairGrants=repairGrants;
            ShowLocalReview(review,package,failure);
        };
    });
}
void ImportMarketFile(std::string target={},bool rollback=false){
    if(busy)return;
    auto review=std::make_shared<LocalReview>();
    review->expectedID=std::move(target);
    review->rollback=rollback;
    if(rollback)review->paths.emplace_back();
    else{
        std::array<wchar_t,32768> file{};
        OPENFILENAMEW picker{};picker.lStructSize=sizeof(picker);
        picker.hwndOwner=mainWindow;
        picker.lpstrFilter=L"ZBox (*.zbox)\0*.zbox\0\0";
        picker.lpstrFile=file.data();
        picker.nMaxFile=static_cast<DWORD>(file.size());
        picker.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_EXPLORER;
        if(review->expectedID.empty())picker.Flags|=OFN_ALLOWMULTISELECT;
        if(!GetOpenFileNameW(&picker))return;
        const auto first=std::filesystem::path(file.data());
        const auto* next=file.data()+wcslen(file.data())+1;
        if(!*next)review->paths.push_back(first);
        else for(;*next;next+=wcslen(next)+1)review->paths.push_back(first/next);
        // Typed paths can bypass the file filter. Reject the entire selection
        // before preparing or confirming the first package.
        for(const auto& path:review->paths)
            if(!IsPluginPackagePath(path)){Notice(LocalExtensionError().c_str());return;}
    }
    review->total=review->paths.size();
    localReview=review;
    ReviewNext(review);
}
