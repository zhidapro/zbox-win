#include "initialization_ui.hpp"

namespace zbox::ui {
bool ConfirmInitialization(HWND owner,const InitializationPlan& plan,const ReminderContext& context){
    for(const auto& app:plan.apps){
        if(app.payload==PayloadReadiness::Compatible)continue;
        const auto detail=Wide(app.id)+L" · "+(context.english?L"Bundled payload is unavailable or incompatible.":L"随包载荷缺失或不兼容。");
        ConfirmReminder(owner,{{L"初始化未完成",L"无法准备随包轻应用，请检查应用文件后重试。",detail,L"",L"退出"},{L"Initialization incomplete",L"Bundled light apps could not be prepared. Check the application files and retry.",detail,L"",L"Exit"}},context);
        return false;
    }
    return ConfirmReminder(owner,{{L"首次使用",L"随包轻应用默认启用，可在发现页打开详情并停用。",L"准备过程不会自动截图、打开贴图或启动后台采集。",L"准备并继续",L"暂不开始"},{L"First use",L"Bundled light apps are enabled by default. You can disable them from their details in Discover.",L"Preparation will not capture the screen, open pins or start background collection.",L"Prepare and continue",L"Not now"}},context);
}
}
