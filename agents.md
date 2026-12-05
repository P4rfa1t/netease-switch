# AGENTS.md · netease-switch

目标平台为 Nintendo Switch Homebrew。项目以 C++17、libnx、LVGL v9.2.2、FreeType、SDL2 与 FFmpeg 实现 TV 版 1.1.80 接口和交互。`romfs/icons/` 有 28 枚项目自绘 PNG。官方工程资料仅作协议与交互参考，禁止复制 APK 或版权美术、音频资源。

## 工程约束

- 禁止读取、打印、粘贴或提交任何凭证和密钥文件。保持认证请求强制 TLS CA 验证、主机名校验和禁止重定向。`HttpClient::init()` 必须在 RomFS 成功挂载后调用。
- LVGL 和 SDL 纹理只能由主线程操作。动态网络素材一律通过 `LvAssets::bindImage()` 绑定，保留图片 LRU 淘汰前替换占位图和 `LV_EVENT_DELETE` 安全解绑。QR 用专用 `bindQrImage()`。界面文字经 `App::setLabel()` 差量更新。`third_party/lvgl/src/widgets/image/lv_image.c` 包含 `LV_IMAGE_ALIGN_CENTER` 旋转/缩放脏矩形修复（`image_transformed_area`），升级 LVGL 时须保留。焦点描边由 `tv::focusStyle()` 在 `LV_EVENT_DRAW_POST` 内嵌绘制，滚动容器保留 `layout::scroll_padding`。
- 逻辑画布为 1280×720。共享控件几何集中在 `source/app_layout.hpp`，当前 13 条 `static_assert` 守卫布局。保持焦点、触屏和返回栈行为一致。
- 所有业务网络调用由后台线程执行。`apiWorkerMain` 使用 1 MiB 栈和独立 `HttpClient`，用浏览、播放序号与会话代次验证结果，主线程每帧消费。工作线程之间不共享 curl easy handle。新增列表 API 时保持 JSON 类型检查和 null 安全访问，并传递取消标志。
- 浏览只改 `tracks_`，成功解析起播请求后更新 `play_queue_` 和播放索引。SDL 音频设备由播放线程独占。禁止持有 `Player::mutex_` 调用 `SDL_CloseAudioDevice()` 或等待音频回调。FFmpeg 需保留内存 AVIO 边界和拒绝外部 IO、输出交错立体声 S16。
- DSP 参数由主线程发布，在播放线程按 PCM 块更新，每个样本只处理一次。缓存只接收完整媒体响应，原子提交 `.part`，清理使用代次使先前下载失效。数值预设可参考指定资料，工程不引入官方 APK 或版权资源。
- 收尾按 API、歌词、封面线程退出 → `tickResumeSave(true)` → `player_.shutdown()` → `http_.shutdown()` → `socketExit()` → 删除 LVGL 视图与浮层 → `assets_.shutdown()` → `lv_port_.shutdown()` → `lv_font_.shutdown()`（释放 `pl`）→ 销毁 SDL renderer/window → `SDL_Quit()` → `romfsExit()` → `logShutdown()`。全局 curl 清理在 `App` 生命周期结束后执行。
- 工作区根目录及 `build/` 不留临时脚本。变更功能、按键、依赖或验证状态时同步 `README.md`、`TODO.md` 和 `handoff.md`。

## 模块

| 文件 | 职责 |
| --- | --- |
| `source/app.cpp` | 初始化、结束、API 工作线程、扫码、播放状态、本地断点和封面工作线程。 |
| `source/app_browse.cpp` | 浏览请求与响应、会话数据、首页资源路由、搜索和详情。 |
| `source/app_home_view.cpp` | 顶栏及推荐、发现、我的和搜索 LVGL 视图。 |
| `source/app_lvgl.cpp`、`source/app_lvgl.hpp` | LVGL 通用工厂、封面卡、视图切换、异步扫码界面、设置、Toast 和音量 HUD。 |
| `source/app_views.cpp`、`source/app_lyrics.cpp`、`source/lyrics.*` | 详情、八键播控、黑胶、队列、后台歌词与平台无关的 YRC/LRC 解析。 |
| `source/app_input.cpp` | 手柄、触屏操作、焦点、快捷键和返回栈。 |
| `source/storage.*` | `settings.tsv`、`recent.tsv`、`resume.tsv`、`search_history.txt`。 |
| `source/api.*`、`source/http.*` | TV `eapi` 数据层、TLS、取消和响应容量限制。 |
| `source/lv_port.*`、`source/lv_font_ft.*`、`source/ui.*` | LVGL Switch 显示与触屏、系统共享字体、动态封面和资源绑定。 |
| `source/audio.*`、`source/ffmpeg_decoder.*` | 独立播放线程和 MP3/FLAC/M4A/AAC 音频链路。 |
| `source/dsp.*`、`source/audio_cache.*` | 定长实时 EQ/混响处理、SD 歌曲缓存及容量回收。 |

## 构建验证

```powershell
docker run --rm -v C:/Users/P4rfa1t/Documents/NeteaseTV:/work -w /work devkitpro/devkita64:latest bash -lc 'export DEVKITPRO=/opt/devkitpro; export PATH=/opt/devkitpro/tools/bin:/opt/devkitpro/devkitA64/bin:$PATH; make clean && make -j8'
```

增量构建用 `make -j8`。正式验证须干净构建，检查所有源文件的 `-Wall` 输出、AArch64 ELF、NRO 和 RomFS，并用 `docker ps` 检查构建容器。本轮主机单测和 Switch 干净构建验收均已通过。新 `netease-switch.nro` 为 24,686,659 字节，SHA-256 为 `c57da6ffec46bf259c715941bf573046972f6a2ad3673eddfb335dbf7161da0f`。 [真机与接口状态](TODO.md) · [验证记录](handoff.md)
