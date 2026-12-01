    if (page == ImportedSettings && importedID == recorder::ID) {
        const auto state = registeredApps.find(importedID);
        const bool installed = state != registeredApps.end(), enabled = installed && state->second.enabled;
        const recorder::Preferences p(ReadLightAppSettings(dataRoot, recorder::ID));
        auto choice = [&](int id, int x, int y, std::vector<std::pair<std::string, std::wstring>> items, const std::string& value) {
            recordingChoices[id] = std::move(items);
            Choice(id, x, y, recordingChoices.at(id), value);
        };
        group(L"基础设置", L"Basic settings", L"管理录音机的启用状态与使用偏好。", L"Manage Voice Recorder and its preferences.");
        row(L"启用轻应用", L"Enable light app", L"停用后释放快捷键，保留录音与设置。", L"Disabling releases shortcuts and keeps recordings and settings.",
            40, toggle(350,enabled, L"启用轻应用", L"Enable light app"));
        row(L"使用方式", L"Usage", L"打开窗口后开始录音。支持麦克风、电脑内部声音和混录。混录建议使用耳机。",
            L"Open the window to start. Record microphone, system audio, or both. Headphones are recommended for mixing.",
            160, action(26100, L"打开录音机", L"Open recorder", enabled));
        row(L"默认来源", L"Default source", L"下次录音生效。", L"Applies to the next recording.", 160, [&](int x, int y) {
            choice(26101, x, y, {{"mic", SettingsText(L"麦克风", L"Microphone")},
                                {"system", SettingsText(L"电脑内部声音", L"System audio")},
                                {"both", SettingsText(L"两者混录", L"Both")}}, p.source);
        });
        row(L"麦克风设备", L"Microphone", L"指定设备断开时停止录音，不自动替换。", L"Stops if the selected device disconnects. Never switches automatically.", 160, [&](int x, int y) {
            std::vector<std::pair<std::string, std::wstring>> items{{"default", SettingsText(L"跟随系统默认", L"System default")}};
            try { for (const auto& device : recording::Microphones()) items.push_back({device.id, device.name}); } catch (...) {}
            if (std::none_of(items.begin(), items.end(), [&](const auto& item) { return item.first == p.microphone; }))
                items.push_back({p.microphone, SettingsText(L"设备未连接", L"Device disconnected")});
            choice(26102, x, y, std::move(items), p.microphone);
        });
        row(L"录音格式", L"Recording format", L"M4A 较小；WAV 无压缩。48 kHz 立体声，下次录音生效。",
            L"M4A is smaller. WAV is uncompressed. 48 kHz stereo, applies next time.", 160, [&](int x, int y) {
            choice(26103, x, y, {{"m4a", L"M4A · AAC"}, {"wav", L"WAV · PCM"}}, p.format);
        });
        if(installed){
            sub(L"版本与兼容性", L"Version & compatibility");
            auto version = Wide(state->second.version) + L" · ZBox ≥ 0.1.0";
            row(L"轻应用版本", L"App version", version.c_str(), version.c_str(), 70, badge(L"原生", L"Native"));
        }
        group(L"应用提醒", L"App reminders");
        row(L"关闭前提醒", L"Confirm before closing", L"关闭提醒后，关闭窗口会自动停止并保存。",
            L"When off, closing automatically stops and saves.", 40, toggle(26014,p.confirm, L"关闭前提醒", L"Confirm before closing"));
        row(L"保存录音后的动作", L"After saving a recording", L"停止录音或恢复录音并保存成功后执行。退出应用时不弹出提醒。",
            L"Runs after stopping or recovering a recording and saving successfully. No reminder on exit.", 160, [&](int x, int y) {
            choice(26104, x, y, {{"none", SettingsText(L"不做任何动作", L"Do nothing")},
                                {"finder", SettingsText(L"在文件资源管理器中显示", L"Show in File Explorer")},
                                {"reminder", SettingsText(L"弹框提醒已保存", L"Show saved reminder")}}, p.afterSave);
        });
        group(L"系统权限", L"System permissions");
        row(L"麦克风", L"Microphone", L"录制麦克风需要允许桌面应用访问。", L"Allow desktop apps to access the microphone to record.",
            160, action(26105, L"打开系统设置", L"System Settings"));
        group(L"应用数据", L"App data");
        row(L"保存路径", L"Save location", p.directory.c_str(), p.directory.c_str(), 160, action(26106, L"选择文件夹…", L"Choose folder…"));
        shortcutGroup();
        shortcut(26, recorder::ShortcutIDs[0], L"开始录音", L"Start recording");
        shortcut(27, recorder::ShortcutIDs[1], L"暂停 / 继续", L"Pause / resume");
        shortcut(28, recorder::ShortcutIDs[2], L"停止并保存", L"Stop & save");
        closePanel();
    } else
