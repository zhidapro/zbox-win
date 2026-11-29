constexpr const char* TranslatorID="official.translator";
void ClearTranslatorDraft(){translatorDraft.stop.request_stop();SecureZeroMemory(translatorDraft.key.data(),translatorDraft.key.size());translatorDraft.key.clear();translatorDraft.active=false;translatorDraft.dirty=false;translatorDraft.generation++;}
bool LeaveTranslatorEditor(){if(!translatorDraft.active)return true;if(translatorDraft.dirty&&!ui::ConfirmReminder(mainWindow,{{L"放弃模型修改？",L"未保存的修改将丢失，已保存的模型配置保持不变。",L"",L"放弃修改",L"继续编辑"},{L"Discard model changes?",L"Unsaved changes will be lost. Saved models remain unchanged.",L"",L"Discard changes",L"Keep editing"}},context))return false;ClearTranslatorDraft();return true;}
void TranslatorSettingsChanged(){Begin([](Result& result){result.app=TranslatorID;if(supervisor->Contains(TranslatorID)&&!CollectSession(TranslatorID))supervisor->UpdateContext(TranslatorID,RuntimeContext(TranslatorID));result.status=L"翻译设置已保存";});}
void TranslatorPoll(){if(!translatorDraft.test.valid()||translatorDraft.test.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;auto message=translatorDraft.test.get();KillTimer(mainWindow,79);if(translatorDraft.active&&translatorDraft.generation==translatorDraft.testGeneration){translatorDraft.feedback=message.empty()?(context.english?L"Connection successful. The sample translation was returned.":L"连接成功，已返回示例译文。"):models::ErrorText(message,context.english);translatorDraft.testStatus=message=="cancelled"?"":message.empty()?"success":"failure";if(message!="cancelled")translatorDraft.model.lastTest=message.empty()?"success":"error";RenderPage();}}
bool TranslatorCommand(int id,int notification,HWND control){
    if(id<24000||id>24120)return false;
    try{
        auto& d=translatorDraft;
        auto changed=[&]{d.dirty=true;++d.generation;d.stop.request_stop();d.feedback.clear();d.testStatus.clear();};
        if(id>=24100&&id<=24106){if(notification!=EN_CHANGE||rendering)return true;auto text=Utf8(ControlText(control));if(id==24100)d.model.name=text;else if(id==24101)d.model.url=text;else if(id==24102)d.model.model=text;else if(id==24103){SecureZeroMemory(d.key.data(),d.key.size());d.key=text;d.removeKey=false;}else{int number=0;auto conversion=std::from_chars(text.data(),text.data()+text.size(),number);if(conversion.ec!=std::errc{}||conversion.ptr!=text.data()+text.size())number=0;if(id==24104)d.model.timeout=number;else d.model.maxTokens=number;}changed();return true;}
        if(id>=24110&&id<=24113){if(notification!=CBN_SELCHANGE)return true;auto index=SendMessageW(control,CB_GETCURSEL,0,0);if(index<0)return true;if(id==24110&&index<std::size(models::Presets)){auto& p=models::Presets[index];d.preset=static_cast<int>(index);if(index){d.model.url=p.url;d.model.authentication=p.authentication;d.model.tokenParameter=p.tokenParameter;}}else if(id==24111)d.model.authentication=index==0?"apiKey":"none";else if(id==24112)d.model.tokenParameter=index==0?"max_tokens":"max_completion_tokens";else if(id==24113)d.model.messageMode=index==0?"separate":"single";changed();RenderPage();return true;}
        if(id==24000||(id>=24040&&id<24048)){if(!LeaveTranslatorEditor())return true;d.model={};d.preset=0;d.advanced=d.reveal=d.removeKey=false;d.feedback.clear();d.testStatus.clear();if(id!=24000){auto list=models::Read(dataRoot,TranslatorID);if(size_t(id-24040)>=list.size())return true;d.model=list[id-24040];}d.originalURL=d.model.url;d.active=true;d.dirty=false;scrollY=0;query.clear();RenderPage();return true;}
        if(id==24001){if(LeaveTranslatorEditor()){scrollY=0;RenderPage();}return true;}
        if(id==24002){d.advanced=!d.advanced;RenderPage();return true;}
        if(id==24005){d.reveal=!d.reveal;auto field=GetDlgItem(settingsPane,24103);if(field){SendMessageW(field,EM_SETPASSWORDCHAR,d.reveal?0:L'●',0);InvalidateRect(field,nullptr,TRUE);}return true;}
        if(id==24006){d.removeKey=true;SecureZeroMemory(d.key.data(),d.key.size());d.key.clear();changed();RenderPage();return true;}
        if(id==24003){models::Save(dataRoot,TranslatorID,d.model,d.key,d.removeKey);ClearTranslatorDraft();try{models::Cleanup(dataRoot,TranslatorID);}catch(...){ }scrollY=0;RenderPage();TranslatorSettingsChanged();return true;}
        if(id==24004){if(d.test.valid()){d.stop.request_stop();return true;}if(!registeredApps.contains(TranslatorID)||!registeredApps.at(TranslatorID).enabled)throw std::runtime_error("unavailable");auto model=d.model;if(model.id.empty())model.id="custom-test";if(d.removeKey||model.url!=d.originalURL)model.credential.clear();models::Validate(model);auto plan=webrequest::ForModel(TranslatorID,model,models::SampleBody(model),d.key);d.stop=std::stop_source{};auto token=d.stop.get_token();d.testGeneration=d.generation;d.test=std::async(std::launch::async,[plan=std::move(plan),token]()mutable{try{webrequest::Client client;auto result=client.Send(std::move(plan),token);models::Translation(result.text,result.status);return std::string{};}catch(const std::exception& e){return std::string(e.what());}});d.feedback=context.english?L"Testing with a fixed sample sentence…":L"正在使用固定示例短句测试…";SetTimer(mainWindow,79,50,nullptr);RenderPage();return true;}
        if(id==24007){models::Cleanup(dataRoot,TranslatorID);RenderPage();return true;}
        if(id>=24060&&id<24068){auto list=models::Read(dataRoot,TranslatorID);if(size_t(id-24060)>=list.size())return true;if(ui::ConfirmReminder(mainWindow,{{L"删除自定义模型？",L"将移除此模型及关联密钥，并从翻译渠道中取消选择。",L"",L"删除模型",L"保留模型"},{L"Delete custom model?",L"Remove this model and its key, and unselect this translation channel.",L"",L"Delete model",L"Keep model"}},context)){models::Delete(dataRoot,TranslatorID,list[id-24060].id);try{models::Cleanup(dataRoot,TranslatorID);}catch(...){}RenderPage();TranslatorSettingsChanged();}return true;}
        auto s=ReadLightAppSettings(dataRoot,TranslatorID);
        if(id==24012)s["readClipboardOnOpen"]=s["readClipboardOnOpen"]=="true"?"false":"true";
        else if(id==24013){if(notification!=CBN_SELCHANGE)return true;auto index=SendMessageW(control,CB_GETCURSEL,0,0);const char* languages[]={"smart","zh","en","ja","ko","fr","de","es","ru"};if(index<0||index>=std::size(languages))return true;s["defaultTarget"]=languages[index];}
        else if(id>=24020&&id<24028){
            auto list=models::Read(dataRoot,TranslatorID);
            if(size_t(id-24020)>=list.size())return true;
            const auto& model=list[id-24020];
            if(!models::HasKey(TranslatorID,model))throw std::runtime_error("credential_missing");
            auto channels=","+s["channels"]+",";
            auto at=channels.find(","+model.id+",");
            if(at==channels.npos)channels+=model.id+",";
            else channels.erase(at+1,model.id.size()+1);
            s["channels"]=channels.substr(1,channels.size()-2);
        }
        else return true;
        SaveLightAppSettings(dataRoot,TranslatorID,s);RenderPage();TranslatorSettingsChanged();
    }catch(const std::exception& e){if(translatorDraft.active){translatorDraft.feedback=models::ErrorText(e.what(),context.english);RenderPage();}else Notice(models::ErrorText(e.what(),context.english).c_str());}
    return true;
}
