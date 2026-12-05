# netease-switch 交接记录

本轮按 `D:/REA/NMC-TV-Port/00_索引.md` 的 TV 1.1.80 布局、协议和数值预设参考，更新了 Switch 的浏览、播放、音效和存储实现。

## 界面和运行行为

- 冷启动进入推荐页。匿名加载首页和默认热词，保存过会话时后台校验账号，随后同步喜欢、首页及我的数据。登录和退出通过顶栏、我的页或设置操作，扫码页可按 `B` 返回。
- 推荐用满宽四标签、续播大卡和横滑分区。登录态按 `cursor` 和 `next` 分页并展开两层卡片，公共首页作首屏兜底。路由处理日推、歌单、专辑、歌手、播单、排行榜、歌曲、心动与私人 FM。
- 发现的 `X` 在心动和新歌区换批，其余页面播放暂停。心动多轮排除已取歌曲，新歌保留完整的本地列表供轮换。「我的」英雄卡 7 秒轮播，有指示点，操作轮播或触屏期间暂停自动切换。
- 搜索显示服务端热词，提交服务端查询词。三类结果用 50 条分页及 300 条上限处理，区分空结果和网络错误。创建与收藏歌单分别通过专用接口请求；关注歌手已修正 `user/follow/users/mixed/get/v2` 为官方 JSON `page` 字符串（`{"cursor":"","more":true,"size":50,"total":0}`、`scene=1`、`sortType=0`）并增加 `artist/sublist` 回退，同时读取 `records[].artistInfo`。
- 曲目详情增加日推日期徽章。全屏三种样式使用封面氛围色，黑胶/沉浸黑胶唱片与唱臂统一纳入 `view_.disc_stage` 并修复 `third_party/lvgl/src/widgets/image/lv_image.c` 对齐图像变换脏矩形，消除旋转时的矩形撕裂。焦点框改由 `tv::focusStyle()` 通过 `LV_EVENT_DRAW_POST` 内嵌绘制 3px 圆角描边，并给横向/纵向滚动容器增加 `layout::scroll_padding`，消除发现页分类胶囊与队列抽屉顶部白框裁切。
- 音质入口（底栏按钮、`L3`、设置项）改为打开居中选择弹窗，选定后写入 `settings.tsv`（含 `quality_refresh` 标记）并在下次切歌或起播时生效，不打断当前播放。播放模式扩充为四态循环（顺序播放 / 单曲循环 / 随机播放 / 心动模式），心动模式通过 `ApiTaskKind::ExtendHeartbeat` 去重追加推荐曲目。纯歌词页新增右上角「纯净模式」按钮（亦可点击歌词区或在进度条按上进入），隐藏顶栏、底栏与右下角迷你唱片并居中放大歌词，任意按键或触屏恢复。
- 三标签设置增加 EQ、混响和歌曲缓存统计与清理。 [完整按键映射](README.md)

## 线程和数据

`apiWorkerMain` 用 1 MiB 栈，后台自行创建 HTTP 客户端。浏览和取流分别使用 `browse_serial_`、`play_serial_`，会话切换用 `session_generation_`。交互请求优先于可取消的后台预取，主线程逐帧消费已校验结果。封面、歌词、音频各自工作，LVGL 和可见资源绑定留在主线程。

最近播放在音频开始时写入 `recent.tsv`，与账号记录按歌曲 ID 合并。断点写入 `resume.tsv`，每 5 秒及退出前刷新。浏览曲目和播放队列分别由浏览结果和成功取流结果更新。歌词线程解析时间轴，主线程消费行、字、翻译和罗马音。

播放线程将 PCM 整理为交错双声道后，每块应用一次 DSP。关掉 EQ 和混响时跳过处理。本轮重校准 `source/dsp.cpp` 混响早反射与晚尾音增益（移除此前按通道/抽头数重复除以 `comb_count`/`tap_count` 导致的过度衰减）并加入高增益 EQ 软限幅保护。22 EQ / 10 混响索引与四态 `play_mode`、`quality_refresh` 写入 `settings.tsv`。歌曲完整下载并成功解出 PCM 后写入 `.part`，关闭文件后改名为 `cache/<song_id>.bin`。启动回收写入残片及短文件，超限按 mtime 淘汰。从头播放先检查缓存（若用户弹窗切换了新音质，`quality_refresh` 使下次起播优先尝试新音质流并在失败时回退缓存），续播优先取流，失败时读完整缓存。

## 构建验证

```powershell
docker run --rm -v C:/Users/P4rfa1t/Documents/NeteaseTV:/work -w /work devkitpro/devkita64:latest bash -lc 'export DEVKITPRO=/opt/devkitpro; export PATH=/opt/devkitpro/tools/bin:/opt/devkitpro/devkitA64/bin:$PATH; make clean && make -j8'
```

- 本机 UCRT64 g++ C++17 测试以 `-Wall -Wextra -Werror` 编译并运行通过：
  - EQ 48 kHz 实测频响：`关` 0.00 dB 逐位直通；`强劲低音` 62 Hz `+8.32 dB`；`中频` 1 kHz `+5.34 dB`；`柔和高音` 8 kHz `+3.13 dB`；`嘻哈` 62 Hz `+6.87 dB` / 8 kHz `+3.96 dB`。
  - 全部 10 套混响实测脉冲与音符干湿比均在可听范围（音符干湿比 `-0.76` 至 `-8.49 dB`，100 ms 尾音 `-6.18` 至 `-18.46 dBr`，预延迟 25–155 ms）。
  - 23×11 共 253 种组合全部通过满幅软限幅、静音零底噪、旁路、下块实时切换与零浮点异常检测；缓存原子提交/LRU/清除代次、YRC/LRC 解析与 `app_layout.hpp` 13 条静态断言全部通过。临时测试文件已清理。
- 主控端在 `devkitpro/devkita64:latest` 执行 `make clean && make -j8`，退出 `0`。22 个 `source/*.cpp`、`qrcodegen.cpp` 和 193 个 LVGL C 源文件（含修改后的 `lv_image.c`）均在 `-Wall` 下零错误、零警告。主控端确认 `docker ps` 为空。
- 独立复核工作区产物。ELF 为有效的小端 AArch64 ELF64，共 60,128,528 字节，含 3 个可加载段。`liblvgl.a` 为 8,202,988 字节。NRO 的 `NRO0`（24,285,184 字节）和 `ASET` 均有效，启动图标（13,587 字节）和 NACP（16,384 字节）与工作区文件逐字节一致。RomFS（371,448 字节）的 28 枚 PNG 和 `cacert.pem` 均与工作区文件逐字节一致。
- 新 `netease-switch.nro` 为 24,686,659 字节，SHA-256 为 `c57da6ffec46bf259c715941bf573046972f6a2ad3673eddfb335dbf7161da0f`。核验脚本通过标准输入运行，根目录和 `build/` 无临时脚本。

## 真机验收与后续

- 账号与接口待真机验收，包括匿名与登录首页分页、24 个频道的服务端匹配、日推与心动换批、播单取流、扫码取消/过期、收藏权限及换号状态。分类清单按项目可用接口标签配置。
- 在掌机和底座验证焦点、触控持续手势、中文长标题、歌词翻译与罗马音布局、YRC 高亮、沉浸唤醒、队列动画和热点覆盖。
- 真机验证三类音频格式、五档音质与权限、暂停时重取流、错误重试、长期播放与缓存回收、重启后断点恢复。完整清单见 [TODO.md](TODO.md)。
- 真机检查私人 FM 批次、发现本地换批、EQ 与混响切换后听感、SD 卡缓存命中和 LRU、断网续播及设置重启恢复。
- 发布前检查 FFmpeg 实际链接配置与分发要求。
