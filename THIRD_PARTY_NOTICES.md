# Third-party notices

The root MIT license applies to zbox-owned material. Third-party components retain their original license terms and copyright notices.

The source repository buttons use Gitee and GitHub artwork from [Simple Icons](https://simpleicons.org/). The marks belong to their respective owners.

| Component | License | Included notice or build source |
| --- | --- | --- |
| yyjson 0.13.0 | MIT | [LICENSE](third_party/yyjson/LICENSE), [source revision](third_party/yyjson/README.md) |
| miniz 3.1.2 | MIT | [LICENSE](third_party/miniz/LICENSE), [source revision](third_party/miniz/README.md) |
| Velopack 1.2.161 | MIT | [LICENSE](third_party/Velopack-LICENSE.txt), [SDK lock](third_party/velopack-sdk.json) |
| Microsoft WebView2 SDK 1.0.2903.40 | BSD-3-Clause | [LICENSE](third_party/WebView2-SDK-LICENSE.txt), [NOTICE](third_party/WebView2-SDK-NOTICE.txt), [SDK restore](scripts/restore-dependencies.ps1) |
| sqlparser-rs 0.61.1 (WASM bindings and Apache DataFusion SQL Parser) | Apache-2.0 | [LICENSE](resources/web/sql/vendor/sqlparser-LICENSE.txt) |
| markdown-it 14.0.0 | MIT | [LICENSE](resources/web/wechat-editor/vendor/markdown-it-LICENSE.txt) |
| Turndown 7.2.0 | MIT | [LICENSE](resources/web/wechat-editor/vendor/turndown-LICENSE.txt), including upstream notices retained in [turndown.js](resources/web/wechat-editor/vendor/turndown.js) |
| highlight.js 11.9.0 | BSD-3-Clause | [LICENSE](resources/web/wechat-editor/vendor/highlight-LICENSE.txt) |
| huasheng_editor article styles | MIT | [LICENSE](resources/web/wechat-editor/vendor/huasheng-LICENSE.txt), [adaptation details](resources/web/wechat-editor/THIRD-PARTY.md) |
| lunar-javascript 1.7.7 | MIT | [LICENSE](resources/web/calendar/vendor/lunar-LICENSE.txt), [source lock](resources/web/calendar/vendor/SOURCE.json) |
| holiday-cn 2024–2026 data | MIT | [LICENSE](resources/calendar-data/holiday-cn-LICENSE.txt), [source and local changes](resources/web/calendar/SOURCES.md) |
| @jsquash/webp 1.5.0 | Apache-2.0 | [LICENSE](resources/web/image-workbench/vendor/J-SQUASH-LICENSE.txt), [adaptation details](resources/web/image-workbench/vendor/README.md) |
| libwebp in the WebP encoder | BSD-3-Clause | [LICENSE](resources/web/image-workbench/vendor/LIBWEBP-LICENSE.txt), [patent grant](resources/web/image-workbench/vendor/LIBWEBP-PATENTS.txt) |
| FFmpeg d7643a0fe3 (recording build output) | LGPL-3.0-or-later | [Exact upstream source archive](https://codeload.github.com/FFmpeg/FFmpeg/tar.gz/d7643a0fe3), [checksum](scripts/prepare-recording-media.ps1), [build recipe](scripts/build-recording-media.sh) |
| MSYS2 libwinpthread (recording build output) | MIT-style | License copied from the installed MSYS2 package into `recording-media/winpthreads-LICENSE.txt` |
| GCC runtime linked by the FFmpeg build (libgcc) | GPL-3.0 with GCC Runtime Library Exception | `recording-media/libgcc-COPYING3.txt` and `recording-media/libgcc-COPYING.RUNTIME.txt` from MSYS2 |

Builds copy the MIT license, this inventory, and the native dependency notices into `licenses/`. Web light apps retain the license files alongside their vendored resources. The recording light app carries the FFmpeg license texts, the build recipe, a source manifest with the exact archive hash, and the libwinpthread and libgcc notices. FFmpeg runs as a separate process with shared libraries.

Anyone distributing the recording binaries must fulfill the applicable LGPL source and notice obligations for the binaries they distribute. Preserve the exact corresponding source and the associated source offer or download location. See the [FFmpeg legal checklist](https://www.ffmpeg.org/legal.html).

The [Microsoft WebView2 Runtime](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/distribution) is a separately installed runtime. Fixed Version redistribution, if added by a downstream packager, follows Microsoft Runtime terms.

## Prompt Library

The [marketplace icons](resources/web/prompt-library/markets) identify [AiShort](https://www.aishort.top/), [prompts.chat](https://prompts.chat/), [PromptBase](https://promptbase.com/), [PromptHero](https://prompthero.com/), [Prompt Engineering Guide](https://www.promptingguide.ai/zh/prompts) and [FlowGPT](https://flowgpt.com/). The icons come from the sites themselves. All marks belong to their respective owners. The directory opens sites in the user's browser and does not bundle their prompt collections.

## Trending News

The [source icons](resources/web/hot-news/icons) identify the respective services. They use site icons from Weibo, Zhihu, GitHub, AIHOT, Kuaishou and Sina News and shapes from [Simple Icons](https://github.com/simple-icons/simple-icons) (CC0). All marks belong to their respective owners.

The reader requests public rankings from Weibo, [Zhihu](https://www.zhihu.com/hot), Baidu, [GitHub Trending](https://github.com/trending?since=daily), [AIHOT](https://aihot.news/terms), Douyin, [XTikAPI](https://xtikapi.com/zh/trends/xiaohongshu) for Xiaohongshu, [Kuaishou](https://www.kuaishou.com/brilliant), [SoPilot](https://sopilot.net/zh/rank/tweets?range=24h) for X, Sina News and Hacker News. GitHub entries include repository descriptions and daily star counts. The reader combines SoPilot’s 24-hour rankings with its [English category](https://sopilot.net/rank/tweets?range=24h&category=English), deduplicates Chinese and English posts and orders them by reply count. This ranking covers [accounts tracked by SoPilot](https://sopilot.net/data-methodology). The app keeps X posts in memory and opens their original links on X.

If Weibo is unavailable, the reader tries [搜搜热](https://soso.re/weibo), [solarhell's hot-search-crawler](https://solarhell.github.io/hot-search-crawler/latest.json) and [60s](https://60s.viki.moe/v2/weibo) in order. It also uses 搜搜热 as a fallback for [Zhihu](https://soso.re/zhihu) and [Kuaishou](https://soso.re/kuaishou).

The project license does not grant rights to third-party content or services. Check each provider's terms before distribution. AIHOT requires prior written authorization for external commercial use.
