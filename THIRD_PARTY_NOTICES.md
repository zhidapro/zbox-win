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
