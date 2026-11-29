void HabitSettingsChanged(){Begin([](Result& result){result.app=habit::ID;auto state=PluginInstaller::Read(dataRoot,result.app);if(state&&state->enabled){auto values=ReadLightAppSettings(dataRoot,result.app);if(habit::Preferences(values).background)EnsureSession(result.app);if(supervisor->Contains(result.app)&&!CollectSession(result.app))RequireResult(supervisor->Call(result.app,"settings",{},false,5000));}result.status=L"";});}
void SaveHabitSettings(const std::map<std::string,std::string>& patch){
    habit::ValidateSettings(patch);
    auto values=ReadLightAppSettings(dataRoot,habit::ID);for(auto&[key,value]:patch)values[key]=value;SaveLightAppSettings(dataRoot,habit::ID,values);
}
void ReceiveSettingsPatch(std::unique_ptr<SettingsPatchRequest> request){
    if(!usageSessions.contains(request->app)||usageSessions.at(request->app)!=request->session)return;
    std::string error;try{if(request->app!=habit::ID)throw std::runtime_error("Unsupported settings owner");SaveHabitSettings(request->values);}catch(const std::exception&e){error=e.what();}
    if(page==ImportedSettings&&importedID==request->app)RenderPage();auto id=request->app;Begin([id,error](Result& result){result.app=id;RequireResult(supervisor->Call(id,"settings.result",{{"error",error}},false,5000));result.status=L"";});
}
