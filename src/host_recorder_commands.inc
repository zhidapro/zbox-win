            if (page == ImportedSettings && importedID == recorder::ID && (id == 26014 || (id >= 26100 && id <= 26106))) {
                if (busy) return 0;
                if (id == 26100 && HIWORD(wp) == BN_CLICKED) { OpenImported(recorder::ID); return 0; }
                if (id == 26105 && HIWORD(wp) == BN_CLICKED) {
                    ShellExecuteW(hwnd, L"open", L"ms-settings:privacy-microphone", nullptr, nullptr, SW_SHOWNORMAL);
                    return 0;
                }
                auto values = ReadLightAppSettings(dataRoot, recorder::ID);
                if (id == 26014 && HIWORD(wp) == BN_CLICKED) {
                    values["confirmBeforeClosing"] = recorder::Preferences(values).confirm ? "false" : "true";
                } else if (id == 26106 && HIWORD(wp) == BN_CLICKED) {
                    auto directory = recorder::ChooseFolder(hwnd, recorder::Preferences(values).directory);
                    if (!directory) return 0;
                    values["saveDirectory"] = Utf8(directory->wstring());
                } else if (id >= 26101 && id <= 26104 && HIWORD(wp) == CBN_SELCHANGE) {
                    auto selection = SendMessageW(reinterpret_cast<HWND>(lp), CB_GETCURSEL, 0, 0);
                    const auto& items = recordingChoices.at(id);
                    if (selection < 0 || size_t(selection) >= items.size()) return 0;
                    constexpr const char* keys[] = {"source", "microphone", "format", "afterSave"};
                    values[keys[id - 26101]] = items[size_t(selection)].first;
                } else return 0;
                SaveLightAppSettings(dataRoot, recorder::ID, values);
                RenderPage();
                if (supervisor->Contains(recorder::ID)) Begin([](Result& result) {
                    result.app = recorder::ID;
                    if (!CollectSession(recorder::ID)) supervisor->UpdateContext(recorder::ID, RuntimeContext(recorder::ID));
                    result.status = context.english ? L"Recorder settings saved." : L"录音机设置已保存。";
                });
                return 0;
            }
