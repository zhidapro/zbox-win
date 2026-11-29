# 控制协议固定样本

手工依照当前仓库 Mac `ToolboxCore/Protocol.swift`、`PluginActions.swift` 与 `ZboxHost/Runtime.swift::invokeAction` 的字段和原生映射编写。不是 Mac 程序实际导出的捕获，不声称已通过 Swift Codable 或双端互通测试。

Windows `zbox-wire-tests` 实际消费全部样本，验证中文/emoji/转义、控制消息、请求、成功/失败结果、重复键和声明外输出。测试用 `example.wire` 的 `echo` 动作声明必填 text 输入、可选 mode 输入及 text 输出；没有业务载荷、交付版本或产品注册。

`messages.jsonl` 是六个 LF 分隔的控制帧；JSON 文档末尾 LF 属于文件排版。测试按语义比对，不要求 JSON 对象属性顺序或斜杠转义逐字节等同 Swift 输出。边界、畸形 UTF-8、NUL、各拆分点和精确长度由 C++ 确定性构造，避免把不可见坏字节藏在文本文件里。

Mac 待回归：用真实 MessageDecoder/JSONEncoder/JSONDecoder 消费/生成这些字段样本，对照空帧、尾部 EOF、重复键、浮点形式的整数 1、未知字段、编码长度和结果输出声明差异。当前没有 Mac 消费端接入，因此未新建 shared/contracts 或修改 Mac 测试。
