# Windows 清单准入夹具

`native.json` 是 schema 2 合规声明，`legacy.json` 固定 schema 1、无版本范围/图标/动作时的兼容行为。`rejected.json` 在 native 夹具上替换指定片段，固定拒绝字段；测试要求替换命中，错误不能被任意异常冒充。它们不是可安装或可发布的轻应用。

测试在自己创建的临时目录生成文本占位 `bin/tool.exe`，复制现有品牌 PNG；从不执行占位载荷，不读写用户业务目录。重解析点测试真实创建指向测试目录内 sibling 的 NTFS junction，验证入口、图标和根路径拒绝，移除 junction 后再清理测试目录。未跳过该检查。

源码中的测试另覆盖实际 Windows 原型 JSON 拒绝、宿主上下限、整型溢出、重复/转义 JSON 键、严格 UTF-8、32 层解析预算、64 KiB 清单预算、动作/参数/图标数量边界和调用参数语义。名称/标题使用 Windows UTF-16 单元数作保守上限；不能用夹具通过宣称已经验证 PE 可执行性、PNG 解码、安全解压或正式通信。

运行：`zbox-manifest-tests.exe <本目录绝对路径>`，或执行现有 `scripts/build.ps1`；CTest 登记为 `manifest`。
