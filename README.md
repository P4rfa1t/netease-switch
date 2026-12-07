# netease-switch

面向 Nintendo Switch Homebrew 的非官方网易云音乐原生客户端。`v1.0.0` 参考网易云音乐 TV 1.1.80 的交互与接口，使用 C++17、libnx、LVGL v9.2.2、FreeType、SDL2 和 FFmpeg，界面图标由项目自绘。项目与网易、任天堂无关联。

## 功能

- **四种播放样式**支持黑胶、沉浸黑胶、纯歌词和落屏封面，共用进度条、九键播控和纯净模式。沉浸黑胶可在闲置 8 秒后自动进入纯净模式，歌名和歌词下移，为唱片留出间距。普通黑胶和纯歌词切换纯净模式时保持歌词视口和高亮位置。两种黑胶有唱臂抬落、切歌过渡和触屏拖盘，落屏封面也支持左右划切歌。音乐播放时，首页左上角显示由 PCM 驱动的四根实时律动条和旋转迷你封面。
- **黑屏听歌（息屏模式）**可在播放页点「息屏」或向下推右摇杆。提示淡出后提交全黑遮罩并暂停界面刷新，掌机和 OLED 在 `lbl` 可用时关闭物理背光，底座保留全黑画面。双击或按 `A/B/+/-` 点亮，息屏时可用 `L/R` 切歌、`X` 播放或暂停、`ZL/ZR` 调音量。HOME 焦点切换、插拔底座、休眠恢复和退出时会自动恢复背光。「设置 → 播放 → 自动息屏」可选关闭、1 分钟、3 分钟或 5 分钟。
- **TV 1.1.80 核心浏览**支持匿名推荐、登录后个性化首页和按游标续页。发现含排行榜、新歌速递、心动和「氛围漫游」。我的页含日推、最近播放、我喜欢的、创建及收藏歌单、关注歌手、收藏专辑与播单、音乐云盘和 VIP 权益摘要。搜索使用 Switch 系统键盘，提供最多 10 条热搜、搜索联想词、综合结果和分类分页，也可清空本地搜索历史。
- **详情和账号操作**支持从播放页选择歌手，查看简介和「热门歌曲」「专辑」双标签。长歌单按服务端曲目 ID 分批补全，歌手专辑、播单、云盘、关注和收藏列表按接口分页。双列详情可用十字键跨行、跨列及翻页，按 `B` 返回时恢复上一级页码和焦点。网易云音乐 App 扫码登录，换号时隔离各账号的会话和请求结果。支持收藏或取消收藏歌单、创建歌单、增删自建歌单歌曲、红心和标记不喜欢。
- **播放和音效**支持私人 FM 批次自动续补、跳过和移入垃圾桶，以及顺序、单曲循环、随机和心动四种模式。前台有八档音质，由标准、较高、极高、无损、高解析度无损、高清臻音、沉浸环绕声到超清母带，按服务端可用音质自动回退并提示。支持 22 套十段 EQ、10 套实时混响、进度条副歌高潮区间、定时关闭、YRC 逐字歌词及翻译和罗马音。登录后自然播完或实际播放满 30 秒切歌时后台上报听歌打卡。
- **离线缓存和续播**缓存完整音频，上限 512 MiB / 400 首，可在「设置 → 存储」查看缓存大小、离线播放和删除单曲。解码失败的缓存会移除，音质刷新后可替换旧缓存。本地最近播放按歌曲去重，断点在播放时每 5 秒及退出前保存。设置、最近播放、断点和搜索记录支持中断恢复。
- **后台边玩边听**通过 `sys-netease` 播放本地 MP3 或最多 128 首的交接混合队列，通过 Ultrahand 浮层 `netease.ovl` 启停服务、设置开机自启或控制播放。 [后台安装和使用](#后台播放)

## 安装和使用

1. 从 GitHub Releases 下载 `netease-switch.nro`，或自行构建，再放到 SD 卡的 `switch/` 目录。使用后台功能时，可直接将 `netease-switch-v1.0.0-sd.zip` 解压到 SD 卡根目录。 [GitHub Releases](https://github.com/P4rfa1t/netease-switch/releases)
2. 在 hbmenu 中启动，直接浏览推荐、发现和搜索。
3. 需要日推、红心或账号收藏时，选「立即登录」，使用手机网易云音乐 App 扫码确认。无账号时可按 `B` 返回继续浏览。

设置页提供「播放」「按键说明」「关于与账号」「存储」四个标签。「按键说明」支持手柄逐行导航和触屏纵向滚动。

运行时数据位于 `sdmc:/switch/netease-switch/`。

| 文件 | 用途 |
| --- | --- |
| `settings.tsv` | 音质、播放模式和样式、音质刷新标记、自动纯净、自动息屏、歌词显示、EQ 和混响。兼容旧 `quality.txt`。 |
| `cache/<song_id>.bin` | 已下载的完整音频。缓存命中时音质入口显示「缓存」，弹窗选定新音质后下次切歌或起播优先按新音质取流（离线时仍回退本地缓存）。 |
| `recent.tsv`、`resume.tsv` | 本地最近播放及最近一首的可续播断点。 |
| `search_history.txt` | 最近 12 条去重搜索词。 |
| `music_u.txt`、`cookie.txt` | 应用保存的会话和可选手动导入文件。退出账号会清除应用保存的会话。手动导入文件仍存在时，下次启动可重新导入。请勿分享登录凭证。 |
| `device_id.txt`、`last.log` | 本地设备标识和运行日志。 |

## 按键

| 输入 | 操作 |
| --- | --- |
| 十字键 / 左摇杆 | 移动焦点。详情左右换列和翻页。播放页按下进入播控，按上回到进度条，左右回退或快进 10 秒；黑胶、沉浸黑胶和落屏封面在进度条焦点时按上聚焦歌手入口，纯歌词页按上进入纯净模式（右摇杆向上聚焦迷你唱片卡歌手入口）。 |
| A / B | 确认、呼出键盘或播放所选歌曲 / 返回上一层、关闭弹窗或队列。扫码页按 `A` 刷新二维码。 |
| X / Y | 播放暂停，发现的心动与新歌区换一批，缓存管理中删除所选歌曲，自建歌单中移出所选歌曲 / 打开播放页或切换播放样式。 |
| L / R | 上一首 / 下一首。 |
| ZL / ZR | 降低 / 提高音量。 |
| L3 / R3 | 打开音质选择弹窗（下次切歌生效） / 喜欢或取消喜欢。 |
| 右摇杆方向 | 播放页向左进入纯净模式，向下息屏，向上聚焦歌手入口。 |
| + / − | 刷新浏览页或开关播放队列 / 切换顺序、单曲循环、随机或心动模式。 |
| 触屏 | 点按控件和卡片，横滑标签或推荐行，纵滚列表，滑动详情曲目区翻页。播放页支持进度条拖动、歌词行跳转和顶栏「纯净模式」「息屏」。两种黑胶的唱片舞台与落屏封面的内容区可向左滑到下一首、向右滑到上一首。松手时横移至少 60 像素，或在 0.24 秒内横移至少 36 像素即可切歌。心动队列只有一首时也可左滑续播。 |
| 息屏点亮 | 按 `A`、`B`、`+`、`−` 或在同一区域双击屏幕。息屏中 `L/R` 切歌，`X` 播放或暂停，`ZL/ZR` 调节音量。 |

纯净模式下按任意键或轻点屏幕可恢复控制栏。黑胶区域和落屏封面的横向拖动仍可切歌，普通黑胶右侧歌词仍可滚动。音质弹窗打开时，上下选择，按 `A` 确认（下次切歌生效），`B` 取消。音效弹窗中左右或 `L/R` 切换 EQ 和混响，上下选项，按 `A` 应用，`X` 关闭全部音效，`B` 或点遮罩退出。多歌手弹窗中上下或触屏选择歌手进入歌手详情，`B` 返回。队列或缓存管理打开时，上下选曲，按 `A` 播放，`B` 关闭。详情末页向右或向下可聚焦「加载更多」，我的分页网格末行向下可聚焦该入口。

## 构建和测试

从仓库根目录用 PowerShell 在 Docker 中干净构建主 NRO、后台 sysmodule 和 Ultrahand 浮层。

```powershell
docker run --rm -v "${PWD}:/work" -w /work devkitpro/devkita64:latest bash -lc 'export DEVKITPRO=/opt/devkitpro; export PATH="$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$PATH"; make clean && make -j"$(nproc)" && make -C bg/sys-netease clean && make -C bg/sys-netease -j"$(nproc)" && make -C bg/overlay clean && make -C bg/overlay -j"$(nproc)"'
```

增量构建可省略三个 `clean`。在本地 devkitPro 构建需安装 libnx 和 Switch portlibs，浮层构建还使用 `minizip` 和支持 C++23 的 devkitA64。

两套 C++17 主机单元测试共 **35 组**，前台 21 组、后台 14 组。Ubuntu 需安装 g++、`libssl-dev`、`libsdl2-dev` 和 `libcurl4-openssl-dev`。在仓库根目录运行以下命令。

```bash
set -e
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
mkdir "$scratch/frontend" "$scratch/background"
flags=(-std=gnu++17 -O2 -Wall -Wextra -Werror -pthread)
g++ "${flags[@]}" -I. -Isource -isystem third_party \
  tests/playback_interaction_tests.cpp source/audio_cache.cpp -o "$scratch/frontend-tests"
"$scratch/frontend-tests" "$scratch/frontend"
g++ "${flags[@]}" -Ibg/common -Ibg/sys-netease/source -isystem third_party \
  bg/tests/host_tests.cpp bg/sys-netease/source/bg_queue.cpp -lcrypto -o "$scratch/background-tests"
"$scratch/background-tests" "$scratch/background"
```

GitHub Actions 的 Build 在 `main`、PR 和手动触发时运行两套测试并构建、打包三目标。Release 在推送 `v*` 标签或手动选择已有标签时干净构建同三目标。两项作业通过后发布 SD 卡压缩包、四个单文件和 `SHA256SUMS.txt`。 [构建验证](handoff.md) · [真机验收](TODO.md)

## 架构

- API 使用专用 1 MiB 工作线程和独立 HTTP 客户端。主线程逐帧消费结果，浏览、取流和会话各有序号或代次。播放、封面与歌词分别在独立线程处理。
- 认证 `eapi` 请求启用 HTTPS 和 RomFS CA 校验，关闭自动重定向。公共接口支持匿名浏览，歌曲可播性、音质与账号内容由服务端决定。
- LVGL 使用单个 1280×720 ARGB8888 绘制缓冲，保留 SDL2 局部上传。FreeType 从 Switch 共享字体提供中文字形。封面工作线程按槽位裁切、预缩放、取色及预烘焙暗角。主线程只请求视口及邻近封面，每帧注册至多两张并按键绑定，LRU 上限为 128 张 / 48 MiB。发现、收藏和分类搜索网格按可见及邻近行创建卡片。播放队列和在浏览的曲目列表分别保存。
- 音频线程使用 `dr_mp3` / `dr_flac` 和 FFmpeg 解码。交错立体声 S16 在写入 SDL 播放缓冲前经过可旁路的 DSP，处理过程使用定长滤波器和延迟线。缓存完整下载经 `.part` 提交，启动清残片，按最后使用时间淘汰。歌词线程将时间轴解析为行和字，主线程按播放位置更新显示。

## 后台播放

前台单独使用时只需 NRO。后台播放需要 Atmosphère 和 Ultrahand Overlay。安装后在浮层选择「启动后台服务」，回到游戏即可用浮层操控音乐。关停后可在同页重启，「开机自启」控制下次 Atmosphère 启动时是否加载。

### 三种使用方式

1. **本地 MP3。** 将自备 MP3 放到 `sdmc:/switch/netease-switch/bg/music/`，在浮层切到「本地 MP3」，可重扫目录并直接播放。
2. **离线交接。** 先在主程序缓存歌曲，从「设置 → 播放」或播放队列发送当前队列，在浮层切到「交接队列」或选择「重载交接队列」。校验通过的缓存 MP3 可离线播放，选中的本地 MP3 尝试从交接断点续播。
3. **在线混合交接。** 同一队列最多 128 首，可混播缓存 MP3 和在线曲目。未缓存、缓存损坏或缓存为 FLAC、M4A 等格式的条目按 ID 取得在线 MP3，以 mbedTLS 直连流式播放。心动队列到尾部会去重续补，满队时滑动移出已播前缀。

浮层连接后可用 `X` 播放或暂停、`L/R` 切歌、`Y` 打开队列。菜单提供音量滑条、顺序／单曲循环／随机／心动模式、在线音质和「停止并释放音频」。在线音质 320K／128K 从下一首在线曲生效。主程序同步 CA，并在登录或登出后通知后台更新会话。浮层连接失败时可显示最近的启动阶段和十六进制 `Result`。

### SD 卡安装路径

| SD 卡路径 | 内容 |
| --- | --- |
| `sdmc:/switch/netease-switch.nro` | 主程序 |
| `sdmc:/atmosphere/contents/420000000007E5A1/exefs.nsp` | `sys-netease` 系统模块 |
| `sdmc:/atmosphere/contents/420000000007E5A1/toolbox.json` | 系统模块描述 |
| `sdmc:/switch/.overlays/netease.ovl` | Ultrahand 浮层 |
| `sdmc:/atmosphere/contents/420000000007E5A1/flags/boot2.flag` | 由浮层的「开机自启」开关创建或删除 |
| `sdmc:/switch/netease-switch/bg/` | `music/` 存放自备 MP3。主程序生成 `cacert.pem`、`handoff/queue.bin` 和交接音频，后台写入 `last_boot.txt`。 |

浮层使用 `third_party/libultrahand/` 的 GPLv2+ 代码。SD 卡压缩包内附 `THIRD_PARTY_LICENSES/libultrahand-GPLv2.txt`。分发浮层时须遵守 GPLv2+，并按相应许可提供对应源码及构建文件。 [浮层源码](bg/overlay) · [第三方许可](third_party/libultrahand/README.md#license)

## 已知限制

- Switch 端仅播放音频，点击视频卡片会显示提示。
- 最近播放可读取账号记录，应用新增记录和断点保存在本地。清除本地记录后，本次会话隐藏已合并的服务端记录。
- 手动音频文件导出、歌单元数据编辑和跨端进度同步属于后续范围。后台在线播放、账号权限及掌机和底座的边界场景见真机验收清单。 [真机验收](TODO.md)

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

主 NRO 与 sysmodule 通过共享协议和 CMIF IPC 与浮层通信。浮层所用 libultrahand 及其子库的许可随各自源码提供。 [libultrahand 许可](third_party/libultrahand/README.md#license)

项目自有代码使用 [MIT](LICENSE) 许可。分发二进制时须满足实际链接组件的许可要求。
