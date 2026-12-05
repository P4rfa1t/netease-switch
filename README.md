# netease-switch

网易云音乐的非官方 Nintendo Switch 原生客户端。基于网易云音乐 TV 1.1.80 的接口和交互组织，使用 C++17、libnx、LVGL v9.2.2 和项目自绘资源。项目与网易、任天堂无关联。

## 功能

- **推荐**匿名直进首页。居中四标签、当前歌曲或账号胶囊、音质·音效·模式状态和设置构成满宽顶栏。分块横滑支持 Banner、特色入口、满铺封面卡、整行入队的歌曲卡及续播大卡。登录后加载个性化首页及 `cursor` / `next` 分页，首屏失败时可回退公共六区块接口。
- **发现**提供精选、心动模式、排行榜、新歌速递和 20 个歌单分类。心动通过 `unPlaySongIds` 多轮补足，新歌速递一次获取最多 100 首并在本地轮换。两类均可播放全部和按 `X` 换一批。专辑、歌单、播单和榜单使用封面布局，私人 FM 入口单独获取歌曲。
- **我的**显示圆形头像、昵称、UID、VIP、登录或退出和设置，使用账号画像取色。英雄区按指示点轮播 Banner、续播及日推。最近播放、我喜欢的、我的歌单、关注歌手（兼容 `user/follow/users/mixed/get/v2` 与 `artist/sublist` 回退）、收藏专辑和收藏播单使用双层封面与分类图标。歌单子页分创建和收藏。
- **搜索**使用 Switch 系统键盘和服务端默认热词，支持清空本地搜索历史。单曲、歌手、歌单通过 `cloudsearch/pc` 获取封面和结果，每页 50 条，按总数和 300 条上限翻页。
- **详情与播放**支持歌单、日推、专辑、歌手热门、播单、最近播放和私人 FM。详情每页双列 8 首，含缩略封面、当前曲红标、日推日期徽章和紧凑播控。全屏有黑胶、沉浸黑胶和纯歌词三种样式，支持旋转唱片、滑动进度条及八键播控。音质切换采用居中弹窗选择，确认后于下次切歌或起播生效，不打断当前播放。播放模式支持顺序播放、单曲循环、随机播放与心动模式四态循环，心动模式自动续补推荐曲目。沉浸底栏可在 8 秒后自动隐藏，纯歌词支持 YRC 累进逐字高亮、翻译、罗马音、迷你唱片及「纯净模式」（隐藏顶栏与播控并居中放大歌词，任意按键或触屏恢复）。
- **音效与缓存**支持 22 套十段 EQ（带峰值软限幅）和 10 套 Freeverb 混响，播放中可实时切换，均经频响与混响尾音测试确认生效。设置有三标签、五档默认音质、播放模式与样式、自动隐藏、歌词选项、缓存统计、清理和账号操作。歌曲整文件缓存上限 512 MiB / 400 首，可从头离线播放，取流失败时也可用本地文件恢复断点。
- **账号与本地记录**在顶栏、我的页或「设置 → 关于与账号」打开扫码登录。应用合并本地和账号最近播放并按歌曲 ID 去重，播放中每 5 秒及退出时保存断点。播放不足 3 秒或距已知结尾不足 5 秒会清除断点。

## 安装和使用

1. 构建或下载 `netease-switch.nro`，放到 SD 卡的 `switch/` 目录。
2. 在 hbmenu 中启动，直接浏览推荐、发现和搜索。
3. 需要日推、红心或账号收藏时，选「立即登录」，使用手机网易云音乐 App 扫码确认。无账号时可按 `B` 返回继续浏览。

运行时数据位于 `sdmc:/switch/netease-switch/`。

| 文件 | 用途 |
| --- | --- |
| `settings.tsv` | 音质、模式（含心动模式）、下次切歌音质刷新标记、播放样式、自动隐藏底栏、歌词显示、EQ 和混响。兼容旧 `quality.txt`。 |
| `cache/<song_id>.bin` | 已下载的完整音频。缓存命中时音质入口显示「缓存」，弹窗选定新音质后下次切歌或起播优先按新音质取流（离线时仍回退本地缓存）。 |
| `recent.tsv`、`resume.tsv` | 本地最近播放及最近一首的可续播断点。 |
| `search_history.txt` | 最近 12 条去重搜索词。 |
| `music_u.txt`、`cookie.txt` | 应用保存的会话和可选手动导入文件。退出账号会清除应用保存的会话。手动导入文件仍存在时，下次启动可重新导入。请勿分享登录凭证。 |
| `device_id.txt`、`last.log` | 本地设备标识和运行日志。 |

## 按键

| 输入 | 操作 |
| --- | --- |
| 十字键 / 左摇杆 | 移动焦点。详情左右换列和翻页。播放页按下进入播控，按上回到进度条，左右回退或快进 10 秒；纯歌词页焦点在进度条时按上进入纯净模式。 |
| A / B | 确认、呼出键盘或播放所选歌曲 / 返回上一层、关闭音质弹窗或队列。扫码页按 `A` 刷新二维码。 |
| X / Y | 播放暂停，发现的心动与新歌区换一批 / 打开播放页或切换播放样式。 |
| L / R | 上一首 / 下一首。 |
| ZL / ZR | 降低 / 提高音量。 |
| L3 / R3 | 打开音质选择弹窗（下次切歌生效） / 喜欢或取消喜欢。 |
| + / − | 刷新浏览页或开关播放队列 / 切换顺序、单曲循环、随机或心动模式。 |
| 触屏 | 点按控件和卡片，横滑标签或推荐行，纵滚列表，滑动详情曲目区翻页，点按或拖动进度条；纯歌词页点按「纯净模式」或歌词区进入纯净模式。 |

沉浸黑胶底栏隐藏或纯歌词进入纯净模式后，任意按键或触摸可恢复控制栏。音质弹窗打开时，上下选择，按 `A` 确认（下次切歌生效），`B` 取消。队列打开时，上下选曲，按 `A` 播放，`B` 关闭。

## 构建

Windows PowerShell 干净构建命令如下。

```powershell
docker run --rm -v C:/Users/P4rfa1t/Documents/NeteaseTV:/work -w /work devkitpro/devkita64:latest bash -lc 'export DEVKITPRO=/opt/devkitpro; export PATH=/opt/devkitpro/tools/bin:/opt/devkitpro/devkitA64/bin:$PATH; make clean && make -j8'
```

增量构建只运行 `make -j8`。本地 devkitPro 需要 libnx 和这些 Switch portlibs。

```bash
pacman -S switch-sdl2 switch-sdl2_image switch-freetype switch-harfbuzz switch-curl switch-mbedtls switch-ffmpeg
```

本轮 Windows g++ 单测通过，覆盖 253 种 EQ 与混响组合的频响增益/混响尾音/软限幅、歌曲缓存和 YRC/LRC。Switch Docker 干净构建退出 `0`，`-Wall` 下零错误、零警告。AArch64 ELF、NRO 结构和 RomFS 内容已独立核验。新 `netease-switch.nro` 为 24,686,659 字节，SHA-256 为 `c57da6ffec46bf259c715941bf573046972f6a2ad3673eddfb335dbf7161da0f`。 [验证记录](handoff.md) · [真机验收清单](TODO.md)

## 架构

- API 使用专用 1 MiB 工作线程和独立 HTTP 客户端。主线程逐帧消费结果，浏览、取流和会话各有序号或代次。播放、封面与歌词分别在独立线程处理。
- 认证 `eapi` 请求启用 HTTPS 和 RomFS CA 校验，关闭自动重定向。公共接口支持匿名浏览，歌曲可播性、音质与账号内容由服务端决定。
- LVGL 以 1280×720 逻辑分辨率局部刷新到 SDL2。FreeType 从 Switch 共享字体提供中文字形。动态封面按可见性下载，由 `LvAssets` 管理图片绑定和 LRU。播放队列和在浏览的曲目列表分别保存。
- 音频线程使用 `dr_mp3` / `dr_flac` 和 FFmpeg 解码。交错立体声 S16 在写入 SDL 播放缓冲前经过可旁路的 DSP，处理过程使用定长滤波器和延迟线。缓存完整下载经 `.part` 提交，启动清残片，按最后使用时间淘汰。歌词线程将时间轴解析为行和字，主线程按播放位置更新显示。

## 已知限制

- Switch 端仅播放音频，点击视频卡片会显示提示。
- 最近播放可读取账号记录，应用新增记录和断点保存在本地。清除本地记录后，本次会话隐藏已合并的服务端记录。
- 后台播放、手动文件导出、歌单编辑和跨端进度同步属于后续范围。掌机和底座体验以及各账号权限待真机验证。

## 第三方组件

| 组件 | 用途与许可 |
| --- | --- |
| [libnx](https://github.com/switchbrew/libnx) | Switch Homebrew 系统接口，ISC |
| [LVGL v9.2.2](https://github.com/lvgl/lvgl) | 界面组件、布局和动画，MIT |
| [FreeType](https://freetype.org/) | 字体光栅化，FTL / GPLv2 |
| [SDL2](https://github.com/libsdl-org/SDL)、[SDL2_image](https://github.com/libsdl-org/SDL_image) | 帧呈现、音频输出与图像解码，zlib |
| [curl](https://curl.se/)、[Mozilla CA bundle](https://curl.se/ca/) | 网络、TLS 与 CA 证书，curl / MPL 2.0 |
| [mbedTLS](https://github.com/Mbed-TLS/mbedtls) | 请求加密，遵循所用版本的许可 |
| [FFmpeg](https://ffmpeg.org/) | 容器解析、音频解码和重采样，按实际链接配置适用相应许可 |
| [nlohmann/json](https://github.com/nlohmann/json) | JSON，MIT |
| [dr_libs](https://github.com/mackron/dr_libs) | MP3 与 FLAC，Public Domain / MIT-0 |
| [QR Code generator](https://github.com/nayuki/QR-Code-generator) | 登录二维码，MIT |

项目自有代码使用 [MIT](LICENSE) 许可。分发二进制时须满足实际链接组件的许可要求。
