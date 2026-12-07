# agents.md · netease-switch

目标平台为 Nintendo Switch Homebrew。项目以 C++17、libnx、LVGL v9.2.2、FreeType、SDL2 与 FFmpeg 实现 TV 版 1.1.80 接口和交互。`romfs/icons/` 有 29 枚项目自绘 PNG。官方工程资料仅作协议与交互参考，禁止复制 APK 或版权美术、音频资源。

## 工程约束

- 禁止读取、打印、粘贴或提交任何凭证和密钥文件。保持认证请求强制 TLS CA 验证、主机名校验和禁止重定向。`HttpClient::init()` 必须在 RomFS 成功挂载后调用。
- LVGL 和 SDL 纹理只能由主线程操作；封面工作线程只允许在独立内存表面做解码、裁切、缩放、取色和暗角预烘焙（`source/cover_pixels.hpp`），主线程负责缓存注册、视口裁剪请求与控件绑定。动态网络素材一律通过 `LvAssets::bindImage()` 绑定，保留图片 LRU（128 张 / 48 MiB）淘汰前替换占位图和 `LV_EVENT_DELETE` 安全解绑。QR 用专用 `bindQrImage()`。界面文字经 `App::setLabel()` 差量更新。`third_party/lvgl/src/widgets/image/lv_image.c` 包含 `LV_IMAGE_ALIGN_CENTER` 旋转/缩放脏矩形修复（`image_transformed_area`），升级 LVGL 时须保留。焦点描边由 `tv::focusStyle()` 在 `LV_EVENT_DRAW_POST` 内嵌绘制，滚动容器保留 `layout::scroll_padding`。
- 逻辑画布为 1280×720（单绘制缓冲 `1280×720×4`）。共享控件几何集中在 `source/app_layout.hpp`，当前 29 条 `static_assert` 守卫布局。保持焦点、触屏和返回栈行为一致。
- 所有业务网络调用由后台线程执行。`apiWorkerMain` 使用 1 MiB 栈和独立 `HttpClient`，用浏览、播放序号与会话代次验证结果，主线程每帧消费。工作线程之间不共享 curl easy handle。新增列表 API 时保持 JSON 类型检查和 null 安全访问，并传递取消标志。
- 浏览只改 `tracks_`，成功解析起播请求后更新 `play_queue_` 和播放索引。SDL 音频设备由播放线程独占。禁止持有 `Player::mutex_` 调用 `SDL_CloseAudioDevice()` 或等待音频回调。FFmpeg 需保留内存 AVIO 边界和拒绝外部 IO、输出交错立体声 S16。
- 播放样式固定为黑胶、沉浸黑胶、纯歌词、落屏封面，统一纯净模式。沉浸黑胶纯净态的歌名和歌词须避开唱片。前台音质为八档（标准至超清母带），保留设置索引、下次切歌或起播生效、自动回退与提示。
- 息屏须先提交全黑遮罩，再在掌机模式且 `lbl` 可用时关闭背光。Application 模式先启用 HOME 焦点通知。保留主线程 `appletHook` 对焦点、模式切换、恢复和退出的唤醒处理。物理背光关闭失败时保持全黑遮罩，点亮失败时按 250 ms 重试，注销钩子和释放 `lbl` 前再尝试恢复。保留唤醒后的输入释放屏障和息屏盲操。
- `settings.tsv`、`recent.tsv`、`resume.tsv` 和 `search_history.txt` 使用 `source/atomic_file.hpp` 的临时文件写入、关闭和可恢复替换流程。调用方串行化写入，保留 `.prev` 回滚和读取旧格式。
- DSP 参数由主线程发布，在播放线程按 PCM 块更新，每个样本只处理一次。缓存只接收完整媒体响应，原子提交 `.part`，清理使用代次使先前下载失效。数值预设可参考指定资料，工程不引入官方 APK 或版权资源。
- 收尾先恢复背光、注销 Applet 钩子并退出 `lbl`，然后按 API、歌词、封面线程退出 → `tickResumeSave(true)` → `player_.shutdown()` → `http_.shutdown()` → `socketExit()` → 删除 LVGL 视图与浮层 → `assets_.shutdown()` → `lv_port_.shutdown()` → `lv_font_.shutdown()`（释放 `pl`）→ 销毁 SDL renderer/window → `SDL_Quit()` → `romfsExit()` → `logShutdown()`。全局 curl 清理在 `App` 生命周期结束后执行。
- 工作区根目录及 `build/` 不留临时脚本。变更功能、按键、依赖或验证状态时同步 `README.md`、`TODO.md` 和 `handoff.md`。

## 模块

| 文件 | 职责 |
| --- | --- |
| `source/app.cpp` | 初始化、结束、API 工作线程、扫码、播放状态、本地断点和封面工作线程。 |
| `source/app_browse.cpp`、`source/app_logic.hpp` | 浏览请求与响应、会话数据、首页资源路由、搜索、歌手详情、二维详情焦点和设置滚动。 |
| `source/app_home_view.cpp` | 顶栏及推荐、发现、我的和搜索 LVGL 视图（含大网格视口按行创建）。 |
| `source/app_lvgl.cpp`、`source/app_lvgl.hpp` | LVGL 通用工厂、封面卡、视图切换、异步扫码、音质/音效/歌手弹窗、设置、Toast 和音量 HUD。 |
| `source/app_views.cpp`、`source/app_lyrics.cpp`、`source/lyrics.*` | 详情、播放样式、九键播控、队列、歌词跳转、后台歌词与 YRC/LRC 解析。 |
| `source/app_disc.cpp`、`source/app_screen_off.cpp` | 黑胶唱片和唱臂动画、触屏拖盘与切歌，以及息屏遮罩、背光、Applet 钩子和媒体播放状态。 |
| `source/playback_interaction.hpp`、`source/tv_features.hpp` | 平台无关的双击和释放屏障、自动息屏、拖盘判定、PCM 律动、TV 分页和队列辅助逻辑。 |
| `source/app_input.cpp` | 手柄、触屏操作、焦点、快捷键和返回栈。 |
| `source/storage.*`、`source/atomic_file.hpp` | TSV 和搜索历史、旧格式兼容、文件替换及中断恢复。 |
| `source/api.*`、`source/http.*`、`source/api_json.hpp`、`source/artist_albums.hpp` | TV `eapi` 数据层、TLS、取消、响应限长、JSON 安全取值、歌手专辑 TV 游标及经典偏移量协议。 |
| `source/lv_port.*`、`source/lv_font_ft.*`、`source/ui.*`、`source/cover_pixels.hpp` | LVGL Switch 显示与触屏、系统共享字体、后台封面像素处理与资源绑定。 |
| `source/audio.*`、`source/ffmpeg_decoder.*` | 独立播放线程和 MP3/FLAC/M4A/AAC 音频链路。 |
| `source/dsp.*`、`source/audio_cache.*` | 定长实时 EQ/混响处理、SD 歌曲缓存及容量回收。 |
| `source/bg_handoff.*`、`bg/common/` | 前台交接、CA 同步、后台会话通知、队列格式和版本化 IPC。 |
| `bg/sys-netease/`、`bg/overlay/` | 后台本地和在线 MP3、队列及 audout，浮层服务管理与播放控制。浮层使用 C++23。 |
| `tests/playback_interaction_tests.cpp`、`bg/tests/host_tests.cpp` | 前台播放交互、TV 协议和存储测试，以及后台 IPC、认证协议、队列、MP3 和流缓冲测试。 |

## 后台播放

保留 `sys-netease` 的 NPDM 数值优先级范围 **24–63** 与 `svcUnmapTransferMemory (0x52)`。变更配置后重新生成 `exefs.npdm`，校验 ACI0 和 ACID 的 `KAC[0]`、主线程优先级与 SVC 位图。线程和传输内存调用须符合打包后 NPDM 的授权。

1. 阶段 1 由 `sys-netease` 扫描本地 MP3 并经 `audout` 播放，Ultrahand 浮层通过 `ntv:bg` 查询状态和发送控制命令。
2. 阶段 2 由主 NRO 将当前队列窗口写入交接清单，后台可从选中曲目接播缓存 MP3。
3. 阶段 3 将交接扩展到最多 128 首的混合队列。校验通过的缓存 MP3 可离线播放，未缓存或缓存格式为 FLAC、M4A 等的歌曲由后台按 ID 获取在线 MP3。主程序同步 CA，并在会话变更后通过工作线程通知后台。交接保留心动模式及「我喜欢的音乐」歌单 ID，浮层提供四种播放模式、缓冲状态和在线音质切换。

| SD 卡路径 | 内容 |
| --- | --- |
| `sdmc:/switch/netease-switch.nro` | 主程序 |
| `sdmc:/atmosphere/contents/420000000007E5A1/exefs.nsp` | `bg/sys-netease/exefs.nsp` |
| `sdmc:/atmosphere/contents/420000000007E5A1/toolbox.json` | `bg/sys-netease/toolbox.json` |
| `sdmc:/atmosphere/contents/420000000007E5A1/flags/boot2.flag` | 需要随 Atmosphère 开机启动时创建空文件 |
| `sdmc:/switch/.overlays/netease.ovl` | `bg/overlay/netease.ovl` |
| `sdmc:/switch/netease-switch/bg/` | `music/` 放自备 MP3，主程序生成 `cacert.pem` 和 `handoff/queue.bin` 与交接音频 |

`third_party/libultrahand/` 的 GPLv2+ 代码仅由 `bg/overlay` 构建使用，主 NRO 与 sysmodule 通过共享协议和 CMIF IPC 与浮层通信。分发 `netease.ovl` 时须履行 GPLv2+ 义务。

## 构建验证

正式验证在 `devkitpro/devkita64:latest` 上对仓库根目录、`bg/sys-netease` 和 `bg/overlay` 各执行 `make clean` 和 `make -j"$(nproc)"`。检查编译警告、AArch64 ELF、NRO/RomFS、NSP/NPDM、OVL 的 `MOD0`、`LNY2` 和末尾 `ULTR`，以及产物 SHA-256。Docker 本地运行用 `--rm`，结束后用 `docker ps` 检查容器。

严格 C++17 宿主测试前台 21 组、后台 14 组，共 35 组。前台链接 `source/audio_cache.cpp`，后台链接 `bg/sys-netease/source/bg_queue.cpp` 与 OpenSSL `-lcrypto`。两套使用独立空目录。GitHub Actions Build 和 Release 都并行运行两套宿主测试与三目标构建，Release 使用干净构建并在两项作业成功后上传全部附件。 [复跑命令](README.md#构建和测试) · [验证记录](handoff.md) · [真机验收](TODO.md)
