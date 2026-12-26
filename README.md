<p align="center">
  <img src="assets/readme/ZBox%20项目标志.jpeg" alt="ZBox 项目标志">
</p>

<h1 align="center">ZBox</h1>

ZBox 是一款专为程序员、设计师、自媒体从业者等办公人士开发的桌面工具箱，具备**功能齐全、入口统一、快捷键优先、开源免费**的特点，包括截图、录屏、剪切板、翻译和图像处理等常用功能，有 Windows 和 macOS 两个版本，可从首页打开轻应用，也可设置全局快捷键。

<p align="center">
  <a href="https://zbox.zhida.pro/">ZBox官方网站</a> .
  <a href="https://zbox.zhida.pro/help.html">ZBox帮助文档</a>
</p>

<p align="center">
  <a href="https://gitee.com/zhidapro/zbox-win">Windows版Gitee仓库</a> ·
  <a href="https://gitee.com/zhidapro/zbox-mac">MacOS版Gitee仓库</a> 
</p>

<p align="center">
  <a href="https://github.com/zhidapro/zbox-win">Windows版Github仓库</a> ·
  <a href="https://github.com/zhidapro/zbox-mac">MacOS版Github仓库</a>
</p>

![ZBox首页](assets/readme/ZBox首页.png)

## 安装与快速上手

1. Windows 版支持 Windows 10 22H2（19045）及以上的 x64 系统。使用[官方安装包](https://zbox.zhida.pro/)时按向导安装，使用便携版时解压到可写的本地 NTFS 目录，打开 `ZBox.exe`。

2. 首次启动时，欢迎页默认勾选屏幕截图、任意录屏和多剪切板。选好需要的工具后点「安装并使用」，也可以点「暂时跳过」。跳过后首页为空，随时可以搜索和安装。

3. 按 `Ctrl+Alt+Space` 唤出 ZBox。在「首页」查找工具、拖动排序，或到「发现」按分类浏览轻应用。安装并启用相应工具后，默认可按 `Ctrl+Alt+A` 截图、`Alt+V` 选择录屏区域。

4. 在「我的」查看已安装、可更新和已停用的轻应用，调整设置和快捷键，或手动更新。「统计」显示本机使用次数和时长。升级宿主会保留已安装的轻应用、启停状态、排序和数据。

本分支的 Windows 轻应用市场需要单独发布。**本地开发版**使用同一次构建生成的 `Market` 文件夹。运行开发版便携 ZIP 时，将该文件夹放到解压后的 `ZBox.exe` 旁。详见[开发指南](docs/development.md)、[市场分发](docs/market-distribution.md)和[便携打包](docs/packaging.md)。

## 轻应用列表

「我的 → 本地导入」只接受 `.zbox` 轻应用包，支持第三方离线 Web 轻应用。使用 [Web 轻应用开发包](SDK/README.md)可以在 Windows 上创建、校验和打包。支持双端的 v3 应用只需分发一个 `.zbox`，Windows x64 和 macOS 都能直接导入原件。两端均需具备 v3 支持的宿主。

Windows 目录提供 24 款按需安装的轻应用，其中 12 款为原生应用，12 款使用 WebView2。宿主零预装。点击下方截图可查看大图。[Windows 使用手册](docs/light-apps.md) · [macOS 版轻应用说明](https://gitee.com/zhidapro/zbox-mac/blob/master/README.md)

|轻应用|功能|使用场景|实际界面|
|---|---|---|---|
|**屏幕截图**|截取区域、窗口或整屏，支持标注、长截图和本机 OCR。|反馈界面问题、制作操作说明或保存长网页。|![Windows 屏幕截图选区和标注工具栏](assets/readme/Windows%20屏幕截图选区和标注工具栏.jpeg)|
|**截屏贴图**|框选屏幕后直接生成可拖动的悬浮贴图。|把一块屏幕内容留在手边，边操作边对照。|![Windows 截屏贴图悬浮窗口](assets/readme/Windows%20截屏贴图悬浮窗口.jpeg)|
|**贴图展示**|将剪切板或本地图片置顶，支持缩放和调节透明度。|制作设计稿或填表时对照参考图。|![Windows 贴图展示和透明度工具栏](assets/readme/Windows%20贴图展示和透明度工具栏.jpeg)|
|**任意录屏**|框选范围录制，可选系统声音、麦克风和摄像头，支持 MP4、MOV 和无声 GIF。|录制教程、功能演示或问题复现过程。|![Windows 任意录屏选区](assets/readme/Windows%20任意录屏选区.jpeg)|
|**录音机**|录制麦克风、系统声音或两者混录，支持暂停续录。|录旁白、口述笔记或保存本机音频片段。|![Windows 录音机](assets/readme/Windows%20录音机.jpeg)|
|**屏幕取色**|放大查看屏幕像素，复制 HEX、RGB 或 HSL 色值。|提取配色或核对设计稿与实际界面的颜色。|![Windows 屏幕取色放大镜和色值](assets/readme/Windows%20屏幕取色放大镜和色值.jpeg)|
|**应用快切**|用快捷键启动或切回应用。多屏下同时置前其他屏幕上被遮挡的同应用窗口。|在编辑器、浏览器和聊天工具之间切换。|![Windows 应用快切设置](assets/readme/Windows%20应用快切设置.jpeg)|
|**桌面排列**|将窗口排列为半屏或四分屏，也能跨显示器移动。|并排审阅文档或整理多屏工作区。|![Windows 桌面排列设置](assets/readme/Windows%20桌面排列设置.jpeg)|
|**多剪切板**|开启采集后，可搜索、预览或回填历史文本、图片及文件引用。|找回之前复制的内容，复用常用素材。|![Windows 多剪切板历史面板](assets/readme/Windows%20多剪切板历史面板.jpeg)|
|**快捷回复**|分组管理常用短语，快捷复制或回填。|回复常见问题或重复填写表单。|![Windows 快捷回复调用窗口和正文预览](assets/readme/Windows%20快捷回复调用窗口和正文预览.jpeg)|
|**习惯提醒**|设置定时和重复提醒，打卡并回顾统计。|安排喝水、运动或阅读。|![Windows 习惯提醒](assets/readme/Windows%20习惯提醒.jpeg)|
|**输入法切换**|按前台应用自动切换输入法。|在写代码和中文沟通之间切换。|![Windows 输入法切换设置](assets/readme/Windows%20输入法切换设置.jpeg)|
|**Unix时间戳**|在秒、毫秒和日期时间之间双向转换，支持选择时区、批量转换和错误定位。|核对日志时间或处理一列时间戳。|—|
|**网络助手**|查看本机和公网地址，检查连通性，对比不同网站看到的 IPv4 和 IPv6 出口。|排查网络连接和分流问题。|—|
|**电脑信息**|查看 Windows 系统、硬件、存储和本机 IP，复制单项参数或配置摘要。|核对电脑配置，分享省略敏感信息的摘要。|![Windows 电脑信息配置概览](assets/readme/Windows%20电脑信息配置概览.jpeg)|
|**SQL助手**|本地美化、压缩、净化 SQL，定位错误，导入或保存 SQL 文件。|整理查询并复核语法。|![Windows SQL助手原文与美化结果](assets/readme/Windows%20SQL助手原文与美化结果.jpeg)|
|**JSON助手**|在本机校验、格式化和压缩 JSON，保留数字精度和键顺序，可提示重复键。|查看接口响应或排查配置格式。|![Windows JSON助手格式化结果](assets/readme/Windows%20JSON助手格式化结果.jpeg)|
|**文本比对**|双栏对照文本，标记行内差异并支持双向合并。|核对两版文案、配置文件或日志。|![Windows 文本比对差异高亮](assets/readme/Windows%20文本比对差异高亮.jpeg)|
|**热点新闻**|按渠道浏览热榜，搜索已加载的标题或帖子，点击查看原文。|跟踪热点、收集选题。|—|
|**提示词库**|按分组和标签整理模板，填写变量、复制成稿，支持导出 JSON 备份。|保存常用提示词，按场景复用。|—|
|**中华日历**|查看公历、农历、节气、放假调休和节日倒计时。|安排假期或查询传统节日。|![Windows 中华日历](assets/readme/Windows%20中华日历.jpeg)|
|**外语翻译**|配置兼容 OpenAI Chat Completions 接口的模型，在线翻译并对照多个模型的结果。|阅读外文资料、翻译邮件或比对术语。|![Windows 外语翻译输入界面](assets/readme/Windows%20外语翻译输入界面.jpeg)|
|**公众号排版**|编辑 Markdown、预览样式、管理文章和图片，复制排版结果。|准备微信公众号文章并复用排版样式。|![Windows 公众号排版编辑与预览](assets/readme/Windows%20公众号排版编辑与预览.jpeg)|
|**图像处理**|在本机压缩、裁剪、加水印、拼图和批量转换图片。|制作文章配图或统一素材尺寸与格式。|![Windows 图像处理工作台](assets/readme/Windows%20图像处理工作台.jpeg)|

## 用 AI 开发和打包

在 Codex 中打开 Windows 源码仓库，按顺序复制下面两段提示词，把示例名称和需求换成自己的。 [轻应用开发 Skill](https://gitee.com/zhidapro/zbox-win/blob/master/.codex/skills/zbox-win-light-app-dev/SKILL.md) · [Windows 宿主打包 Skill](https://gitee.com/zhidapro/zbox-win/blob/master/.codex/skills/zbox-win-package/SKILL.md)

**开发提示词**

> 使用 `$zbox-win-light-app-dev` 开发一个离线「图片处理」轻应用，要求包括图片压缩、图片格式转换功能。接入市场目录，核对安装、启动、更新和卸载后数据保留。

**打包提示词**

> 请使用 `$zbox-win-package` 和本分支的便携打包指南，按当前 VERSION 构建零预装的 Windows 宿主，单独生成并校验开发市场。在隔离目录验证首次启动和按需安装，不上传文件。

## 联系我们

- 微信扫码或搜索公众号「**AI造物说**」，获取 ZBox 更新和使用技巧。

![微信公众号 AI造物说 二维码](assets/readme/微信公众号%20AI造物说%20二维码.jpeg)

- 微信 `zhidapro`

- 邮箱 [380558146@qq\.com](mailto:380558146@qq.com)

## 赞赏与支持

精神支持：点亮右上角 Star 星标 ，关注公众号 **AI造物说**

