# netease-switch 交接记录

## 真机反馈修订

- 普通黑胶和纯歌词固定歌词视口，切换纯净模式时保留高亮位置。沉浸黑胶纯净态的歌名和歌词分别下移至 `y=484` 和 `y=544`。播放页左上角只显示返回键，切换样式时显示短提示。「更多」提供定时关闭、加入歌单、不喜欢和 FM 跳过。旧设置键由读取器安全忽略。
- TV 1.1.80 的 `/tv/search/chart/detail` 无额外业务参数，榜单位于 `data.itemList`，查询词读取 `searchWord`。旧解析器缺少 `itemList`，榜单为空时界面会显示单个默认词。现在依次用 `search/hot/detail`、`v1/search/hot/detail` 和 `search/hot` 补齐稀疏榜单，兼容 `data[].searchWord` 和 `result.hots[].first` 并按顺序去重，最多展示 10 条。冷启动、扫码登录和退出后后台拉取，热词不足时重新进入搜索可重试。默认词用于搜索框提示。
- UCRT64 g++ 使用 `-std=gnu++17 -O2 -Wall -Wextra -Werror -pthread` 编译运行，前台 17 组和后台 14 组通过。前台链接 `source/audio_cache.cpp`，后台链接 `bg/sys-netease/source/bg_queue.cpp` 和 `-lcrypto`。Docker Desktop Linux 引擎管道返回权限不足，Switch 交叉构建与真机复验待完成。 [真机验收](TODO.md)

## TV 1.1.80 Wave B

- API 工作线程接入长歌单 `trackIds` 分批补全、节目与云盘分页、关注歌手游标、收藏专辑与播单偏移量。偏移量根据服务端原始页条目数推进，详情快照保存已加载曲目和分页焦点。新列表加载只改变浏览态。
- 前台使用八档 `level` 取流，成功起播后提示回退。副歌请求关联当前歌曲和播放请求，VIP 权益关联会话代次。打卡按 SDL 实际消费帧计时，登录后在自然播完或播放满 30 秒切歌时后台发送。
- 落屏封面用封面工作线程预处理图像，主线程经 `LvAssets::bindImage()` 绑定。共用纯净模式与歌手入口。首页「正在播放」胶囊保留四根 PCM 律动条和旋转迷你封面。设置分出「存储」页，缓存列表通过本地最近播放、断点和当前队列补全元数据，所选歌曲起播后沿缓存队列播放。单曲删除使此前代次的写入失效。
- UCRT64 g++ 以 `-std=gnu++17 -O2 -Wall -Wextra -Werror -pthread` 编译运行，`tests/playback_interaction_tests.cpp` 16 组、`bg/tests/host_tests.cpp` 14 组通过。前台测试链接 `source/audio_cache.cpp`，后台测试链接 `bg/sys-netease/source/bg_queue.cpp` 和 `-lcrypto`。主控端负责独立代码审查、三目标 Switch 干净构建及 FTP 部署。 [真机验收](TODO.md)

## NPDM 和触屏拖盘热修复

- `sys-netease` 以 `24–63` 编码线程优先级范围，主线程栈为 32 KiB，句柄表为 256，最低内核版本为 `0x0030`。ACID 的程序 ID 范围固定为 `0x420000000007E5A1`，SVC 表补齐线程、同步和传输内存调用。增量构建跟踪 NPDM 配置的更新。
- 两种黑胶扩大舞台触摸热区，支持 45° 拖动、短距离快划、单曲心动续播及动画中接续拖动。普通单曲达到切歌阈值时提示并回中。新增宿主断言已静态核对，编译、NPDM 重新打包及真机复验待完成。

## 批次 2 稳健性修复

- 详情快照保存列表、页码和焦点，回首页或换主标签时清空。每日推荐按请求发起时的本地日期判断缓存有效性。
- 前台缓存首帧解码失败时按代次删除坏文件。播放启动后由独立线程提交整曲，音质刷新取得的新缓存可覆盖旧缓存。歌曲缓存和本地记录共用 `.prev` 替换与恢复逻辑。
- 交接完成后，主线程核对前台播放序号和歌曲 ID，再决定是否暂停。后台只给选中的本地 MP3 应用一次断点，越界或 seek 失败则从头播放。有歌曲 ID 的本地条目失效时转在线。心动满队按需求移动已播前缀及坏曲标记。
- 批次 2 新增播放交互与存储测试及后台队列与 seek 测试。当前工作区工具仅支持文件操作，UCRT64 编译和运行待验收，Switch 三目标干净构建由主控执行。

- 批次 1+2 审查加固。背光点亮失败时保持待恢复状态，界面每隔 250 ms 重试，退出前再次尝试。中途解码错误复用按代次剔除坏缓存的路径。交接后的手动播放操作恢复自动切歌。三处改动已静态核对，待 Switch 构建与真机验证。

## 批次 1 播放页与黑屏听歌

- 首页从 DSP 后 PCM 获取四通道能量，约每 50 ms 更新律动柱和迷你封面。三样式共享纯净模式，右摇杆向左进入、向下息屏。`−` 在普通界面继续切换播放模式。退出纯净或息屏后等待释放按键与触摸。
- 两种黑胶的盘组由主线程维护，切歌序号关联唱臂和滑动。顺序模式从待提交索引继续累积。滑块释放时核对播放序号，歌词手动滚开 3.6 秒后回中。
- 黑屏阶段保留媒体播放状态。提示结束并提交黑帧后停止 LVGL 计时器和渲染调度，继续轮询音频状态、HID 及 Applet 消息。掌机使用 `lbl`，Application 模式在关闭背光前启用 HOME 焦点通知。焦点、底座、恢复和退出事件先点亮背光。 [libnx Applet 接口](https://switchbrew.github.io/libnx/applet_8h.html) · [libnx LBL 接口](https://github.com/switchbrew/libnx/blob/v4.12.0/nx/include/switch/services/lbl.h)
- Windows UCRT64 g++ 16.2.0 以 C++17、`-Wall -Wextra -Werror` 编译并运行 `tests/playback_interaction_tests.cpp`，7 组通过。Docker Desktop Linux 管道返回权限不足，三目标干净构建、AArch64 产物与真机检查待验收。 [验收清单](TODO.md)

## Atmosphère `65100` 与浮层启停

- `bg/common/ams_service.hpp` 统一主 NRO 交接、浮层重连、PSC 和后台网络的服务探测。HOS 12.0.0 起通过 TIPC 发送 `65100`，旧固件走 CMIF。探测保留 `Result` 和服务存在位。 [Atmosphère SM 扩展](https://github.com/Atmosphere-NX/Atmosphere/blob/master/docs/components/modules/sm.md) · [libnx 4.12.0 SM 实现](https://github.com/switchbrew/libnx/blob/v4.12.0/nx/source/services/sm.c)
- `sys-netease` 完成播放线程和事件初始化后注册 `ntv:bg`。SD 挂载后，`bg/last_boot.txt` 只保存最近阶段及十六进制 `Result`。PSC 启动失败时保留 `power_monitor` 阶段，服务仍可提供播放。静态堆为 `0x180000`，链接时剥离 ELF 调试节，2.75 MiB 上限待干净构建核验。
- 浮层直接启动或关闭后台，关闭后探测到端口注销即可在同页重启。「开机自启」创建或删除 `flags/boot2.flag`。`X` 播放或暂停，`L` 上一首，`R` 下一首，`Y` 打开队列。快捷键仅在已连接时响应，音量条获取焦点时暂停快捷键。音量修改按 150 ms 节流，队列页按实际曲目数创建行。
- 本轮 UCRT64 g++ 16.2.0 使用 `-std=gnu++17 -O2 -Wall -Wextra -Werror -pthread` 和 `-lcrypto` 编译，宿主测试 12 组通过。另以模拟 libnx 调用验证新旧固件分流、错误码保留、关闭后同页重连和开机自启标记。三目标 Docker 干净交叉构建、ELF 和容器校验、真机 SM/PM IPC 与浮层输入待验收。 [验收清单](TODO.md)

## 后台播放阶段 3B

1. 阶段 1 由 `sys-netease` 扫描本地 MP3 并经 `audout` 播放，Ultrahand 浮层通过 `ntv:bg` 查询状态和发送控制命令。
2. 阶段 2 由主 NRO 将当前队列窗口写入交接清单，后台可从选中曲目接播缓存 MP3。
3. 阶段 3 将交接扩展到最多 128 首的混合队列。校验通过的缓存 MP3 可离线播放，未缓存或缓存格式为 FLAC、M4A 等的歌曲由后台按 ID 获取在线 MP3。主程序同步 CA，并在会话变更后通过工作线程通知后台。交接保留心动模式及「我喜欢的音乐」歌单 ID，浮层提供四种播放模式、缓冲状态和在线音质切换。

- 在线条目使用 192 KiB 字节环预缓冲，媒体重定向最多三次，URL 过期或断流最多刷新一次。刷新和暂停后在线曲目从曲首开始。心动推荐按歌曲 ID 去重。
- libnx 4.12.0 的 `socketInitialize` 按 HOS 选择 BSD ABI，DNS 请求按次打开 `sfdnsres`。原始 `bsdSocket`、`bsdPoll`、`bsdRecv`、`bsdSend` 和 `bsdClose` 使用同一个已初始化的 BSD 会话池。BSD 传输内存为 `(32 + 64 + 4 + 4) × 2 = 208 KiB`，仍由 1.50 MiB 静态堆提供。`size` 的 text/data/bss 合计为 2,647,803 字节，真机在线 RAM 峰值待测。 [socket 实现](https://github.com/switchbrew/libnx/blob/v4.12.0/nx/source/runtime/devices/socket.c) · [DNS 实现](https://github.com/switchbrew/libnx/blob/v4.12.0/nx/source/services/sfdnsres.c)
- `cacert.pem` 从 RomFS 复制，尺寸相等时跳过，写完 `.part` 再发布。需要先移开旧文件的 SD 替换路径保留 `.prev`，后台可在目标缺失时读取原证书。登录和登出只发送无凭证的 `SetSessionDirty` 通知。

| SD 卡路径 | 内容 |
| --- | --- |
| `sdmc:/switch/netease-switch.nro` | 主程序 |
| `sdmc:/atmosphere/contents/420000000007E5A1/exefs.nsp` | `bg/sys-netease/exefs.nsp` |
| `sdmc:/atmosphere/contents/420000000007E5A1/toolbox.json` | `bg/sys-netease/toolbox.json` |
| `sdmc:/atmosphere/contents/420000000007E5A1/flags/boot2.flag` | 需要随 Atmosphère 开机启动时创建空文件 |
| `sdmc:/switch/.overlays/netease.ovl` | `bg/overlay/netease.ovl` |
| `sdmc:/switch/netease-switch/bg/` | `music/` 放自备 MP3，主程序生成 `cacert.pem` 和 `handoff/queue.bin` 与交接音频 |

`third_party/libultrahand/` 的 GPLv2+ 代码仅由 `bg/overlay` 构建使用，主 NRO 与 sysmodule 通过共享协议和 CMIF IPC 与浮层通信。分发 `netease.ovl` 时须履行 GPLv2+ 义务。

Stage 3B 的 UCRT64 严格宿主测试通过 12 组。Docker 增量交叉构建覆盖主 NRO、sysmodule NSP 与浮层 OVL，三目标干净构建及产物哈希由终审独立复验。真机待测项包括开机启动和手动启动、DNS、TLS、CA 恢复、混合队列接播、登录和登出通知、心动续播、在线音质、弱网及睡眠恢复和在线 RAM 峰值。 宿主测试覆盖协议、混合清单读取和恢复、MP3 格式校验与解码、在线队列、心动、eAPI 和字节环。RomFS、SD、IPC 和真实音频网络行为需要 Switch 验证。 [真机清单](TODO.md)

## 后台播放阶段 1

- Switch 端独立目标为 `bg/sys-netease/exefs.nsp` 与 `bg/overlay/netease.ovl`。本地扫描最多取 128 首常规 MP3，忽略点开头的名字，按文件名排序，歌名取文件名。顺序模式在队尾循环，单曲模式仅在自然结束时重复，随机模式有其他候选时跳过当前曲。手动重扫停止当前播放并选择首曲。
- 非域 CMIF 协议 v1 支持四会话。状态 136 字节，128 字节标题和 80 字节歌手字段随单曲查询返回。查询和直选携带队列代次。阶段 1 用文件名生成歌名，预留歌手字段及交接清单。Overlay 隐藏和退出时关闭 IPC 句柄。
- 音频线程独占 `audout`，使用两个各 8 KiB 的 4 KiB 对齐 S16 缓冲。已释放的缓冲用于计算进度，暂停后从最后确认输出的位置继续。解码使用 16 KiB 文件缓冲和 32 KiB 解码区。无帧数标签时，以已解码帧和读取的音频字节估算总时长。PSC 睡眠通知暂停播放，音频异常与无缓冲释放超时也进入暂停。
- 固定堆 512 KiB，包含播放线程的 48 KiB 栈分配。两份队列约 183 KiB，播放工作区上限 120 KiB，主线程栈 16 KiB。上述合计约 831 KiB，实际段大小和 libnx 开销待目标 `.map` 核验。NPDM 仅注册 `ntv:bg`，申请 SD 卡挂载位及 `fsp-srv`、`audout:u`、`psc:m`、`set:sys`。SM 走系统命名端口。
- 两个 Switch 目标统一通过 `<switch.h>` 声明 libnx 接口，并在编译和链接时使用 `-flto=auto`。Overlay 项目源码启用 `-Wall -Wextra`，Ultrahand 源码启用 `-Wall`。
- UCRT64 g++ 16.2.0 以 `-std=gnu++17 -O2 -Wall -Wextra -Werror` 编译并复跑通过，覆盖 CMIF 字节布局、版本、UTF-8、队列过滤和切歌，以及单／双声道合成 MP3 的分块解码、损坏文件、反复打开关闭和重采样。NPDM 的主线程和播放线程优先级分别为 44 和 46，补齐 libnx 启动重定位和异常返回所需的 SVC。主机 `npdmtool` 成功生成 1000 字节 NPDM。阶段 1 验收记录保留于此，当前构建与待测状态见本页的阶段 3B。

从仓库根目录用以下 PowerShell 命令运行两套主机单测，每套使用独立空目录。

```powershell
$scratch = Join-Path $env:TEMP ('netease-switch-host-' + [Guid]::NewGuid().ToString('N'))
$fixtures = Join-Path $scratch 'fixtures'
$testExe = Join-Path $scratch 'host_tests.exe'
$playbackFixtures = Join-Path $scratch 'playback-fixtures'
$playbackExe = Join-Path $scratch 'playback_interaction_tests.exe'
$hostTestPath = $env:Path
try {
    $env:Path = 'C:\msys64\ucrt64\bin;' + $hostTestPath
    New-Item -ItemType Directory -Force $fixtures, $playbackFixtures -ErrorAction Stop | Out-Null
    & C:/msys64/ucrt64/bin/g++.exe -std=gnu++17 -O2 -Wall -Wextra -Werror -pthread -isystem third_party tests/playback_interaction_tests.cpp source/audio_cache.cpp -o $playbackExe
    if ($LASTEXITCODE -ne 0) { throw "g++ exited with $LASTEXITCODE" }
    & $playbackExe $playbackFixtures
    if ($LASTEXITCODE -ne 0) { throw "playback_interaction_tests exited with $LASTEXITCODE" }
    & C:/msys64/ucrt64/bin/g++.exe -std=gnu++17 -O2 -Wall -Wextra -Werror -pthread -Ibg/common -Ibg/sys-netease/source -isystem third_party bg/tests/host_tests.cpp bg/sys-netease/source/bg_queue.cpp -lcrypto -o $testExe
    if ($LASTEXITCODE -ne 0) { throw "g++ exited with $LASTEXITCODE" }
    & $testExe $fixtures
    if ($LASTEXITCODE -ne 0) { throw "host_tests exited with $LASTEXITCODE" }
} finally {
    $env:Path = $hostTestPath
    if (Test-Path -LiteralPath $scratch) { Remove-Item -LiteralPath $scratch -Recurse -Force }
}
```

本轮按 `D:/REA/NMC-TV-Port/00_索引.md` 的 TV 1.1.80 布局、协议和数值预设参考，更新了 Switch 的浏览、播放、音效和存储实现。

## 推荐卡片和播控界面调整

- 推荐页「继续播放」使用 376×124 卡片和 100×100 封面。日推横栏使用 376×136 卡片和 112×112 封面，右侧显示眉标、标题和说明。本地日期用于日推眉标。
- 顶栏、播放底栏、黑胶胶囊、音质弹窗和设置使用标准、较高、极高、无损或高解析度无损的对应名称。未登录时缩小状态胶囊字体，以完整显示音质、音效和模式。
- 新增自绘 64×64 RGBA 均衡器滑杆图标，共 29 枚 RomFS 图标。全屏和详情底栏的音效入口均位于播放样式和队列之间。启用音效时保留高亮和完整的焦点提示。
- 本机 UCRT64 g++ 以 C++17 和 `-Wall -Wextra -Werror` 编译 19 个 C++ 单元。仓库 LVGL 与本机 SDL2/SDL_image、FreeType 的主机测试退出 `0`，覆盖实际加载 29 枚 PNG、图标 alpha 与描边、两种推荐卡几何及封面原尺寸裁切、登录态与匿名态状态胶囊中文字宽、五档音质和两种播控的焦点、触屏及音效弹窗。16 条布局断言全部通过。
- 已采用用户选定的新现代红图标（方案 A，256×256 基线 JPEG `icon.jpg`，12,111 字节）并完成本轮 Switch Docker 干净构建与产物核验。

## 综合搜索、播放控制与滚动更新

- 搜索默认显示「综合」。工作线程分别取最多 4 位歌手和 24 首单曲，检查中间取消，单类成功仍可展示。手柄在双列区之间记住目标列，分类页保留分页。
- 「我的」日推轮播卡使用 134×134 封面及右侧标题和曲数，异步到达时更新原卡。黑胶和纯歌词的歌词短点按可 seek，拖动滚动、纯净模式唤醒和歌词点击分别处理。
- 全屏及详情底栏增加「音效」，黑胶胶囊也可打开。EQ 和混响各有「关」，即时发布到播放线程，可在弹窗内连续试听，支持 X 重置和焦点恢复。
- 心动请求携带当前曲目和我喜欢的歌单，按可用性回退 TV 心动和相似歌曲。开启及外部起播会保留已播放前缀和当前曲目，并按 ID 去重替换后续。队尾续补只追加新曲，失败和空结果会反馈。
- 播放页三种样式均支持从歌手名跳转歌手热门页：`Song` 保留 `ar` / `artists` 去重歌手 ID 列表（`recent.tsv` / `resume.tsv` 向后兼容可选歌手列）；单歌手直接 `openArtistAsync`，多歌手弹出居中「选择歌手」弹窗，缺失歌手 ID 时后台查询 `v3/song/detail` 回填；黑胶/沉浸从进度条按上聚焦歌手入口，纯歌词保留按上进纯净模式并支持右摇杆上聚焦迷你唱片卡；按 `B` 返回播放页并恢复歌手入口焦点。
- 封面工作线程使用独立 HTTP 客户端和 SDL 内存表面，输出匹配槽位的原尺寸图像。主线程仅注册与绑定。按真实滚动视口预取，丢弃离开视口的排队请求，LRU 淘汰时先绑定占位。滚动内容使用不透明底色、单绘制缓冲及一级或必要的两级即时焦点滚动。发现、收藏和分类搜索按行创建与回收卡片，触屏拖动期间保留按下对象。

上一轮主机用 `C:/msys64/ucrt64/bin/g++.exe`，C++17 和 `-Wall -Wextra -Werror` 严格编译 19 个 C++ 单元。主机测试链接仓库 LVGL 与本机 SDL2/SDL_image，使用模拟 Switch 输入、网络响应和 FFmpeg 平台适配。覆盖搜索部分成功与取消、日推异步、歌词点击与滚动、纯净模式、EQ/混响实际 PCM 输出、671 首队列替换与自动续补、单/多歌手跳转与 `v3/song/detail` 兜底及 TSV 兼容、推荐页十字键连续滚动、120 项网格、视口裁切、PNG/JPEG 缩放、封面工作线程、每帧注册限额、像素边界和 LRU 所有权。`app_layout.hpp` 16 条静态断言全部通过。

## 界面和运行行为

- 冷启动进入推荐页。加载首页、热搜榜和搜索框默认提示，保存过会话时后台校验账号，随后同步喜欢、首页及我的数据。登录和退出通过顶栏、我的页或设置操作，扫码页可按 `B` 返回。
- 推荐用满宽四标签、续播大卡和横滑分区。登录态按 `cursor` 和 `next` 分页并展开两层卡片，公共首页作首屏兜底。路由处理日推、歌单、专辑、歌手、播单、排行榜、歌曲、心动与私人 FM。
- 发现的 `X` 在心动和新歌区换批，其余页面播放暂停。心动多轮排除已取歌曲，新歌保留完整的本地列表供轮换。「我的」英雄卡 7 秒轮播，有指示点，操作轮播或触屏期间暂停自动切换。
- 空白搜索页最多显示 10 个热搜芯片，按 A 或触屏点按即可提交查询。单曲、歌手、歌单各用 50 条分页及 300 条上限处理，区分空结果和网络错误。创建与收藏歌单分别通过专用接口请求；关注歌手已修正 `user/follow/users/mixed/get/v2` 为官方 JSON `page` 字符串（`{"cursor":"","more":true,"size":50,"total":0}`、`scene=1`、`sortType=0`）并增加 `artist/sublist` 回退，同时读取 `records[].artistInfo`。
- 曲目详情增加日推日期徽章。全屏三种样式使用封面氛围色，黑胶/沉浸黑胶唱片与唱臂统一纳入 `view_.disc_stage` 并修复 `third_party/lvgl/src/widgets/image/lv_image.c` 对齐图像变换脏矩形，消除旋转时的矩形撕裂。焦点框改由 `tv::focusStyle()` 通过 `LV_EVENT_DRAW_POST` 内嵌绘制 3px 圆角描边，并给横向/纵向滚动容器增加 `layout::scroll_padding`，消除发现页分类胶囊与队列抽屉顶部白框裁切。
- 音质入口（底栏按钮、`L3`、设置项）改为打开居中选择弹窗，选定后写入 `settings.tsv`（含 `quality_refresh` 标记）并在下次切歌或起播时生效，不打断当前播放。播放模式扩充为四态循环（顺序播放 / 单曲循环 / 随机播放 / 心动模式），心动模式通过 `ApiTaskKind::ExtendHeartbeat` 替换后续曲目并在队尾去重续补。纯歌词页新增右上角「纯净模式」按钮（亦可点击空白区域或在进度条按上进入），隐藏顶栏、底栏与右下角迷你唱片并居中放大歌词，任意按键或触屏恢复。
- 三标签设置增加 EQ、混响和歌曲缓存统计与清理。 [完整按键映射](README.md)

## 线程和数据

`apiWorkerMain` 用 1 MiB 栈，后台自行创建 HTTP 客户端。浏览和取流分别使用 `browse_serial_`、`play_serial_`，会话切换用 `session_generation_`。交互请求优先于可取消的后台预取，主线程逐帧消费已校验结果。封面、歌词、音频各自工作，LVGL 和可见资源绑定留在主线程。

最近播放在音频开始时写入 `recent.tsv`，与账号记录按歌曲 ID 合并。断点写入 `resume.tsv`，每 5 秒及退出前刷新。浏览曲目和播放队列分别由浏览结果和成功取流结果更新。歌词线程解析时间轴，主线程消费行、字、翻译和罗马音。

播放线程将 PCM 整理为交错双声道后，每块应用一次 DSP。关掉 EQ 和混响时跳过处理。本轮重校准 `source/dsp.cpp` 混响早反射与晚尾音增益（移除此前按通道/抽头数重复除以 `comb_count`/`tap_count` 导致的过度衰减）并加入高增益 EQ 软限幅保护。22 EQ / 10 混响索引与四态 `play_mode`、`quality_refresh` 写入 `settings.tsv`。歌曲完整下载并成功解出 PCM 后写入 `.part`，关闭文件后改名为 `cache/<song_id>.bin`。启动回收写入残片及短文件，超限按 mtime 淘汰。从头播放先检查缓存（若用户弹窗切换了新音质，`quality_refresh` 使下次起播优先尝试新音质流并在失败时回退缓存），续播优先取流，失败时读完整缓存。

## 上一轮主 NRO 干净构建验证

```powershell
docker run --rm -v C:/Users/P4rfa1t/Documents/NeteaseTV:/work -w /work devkitpro/devkita64:latest bash -lc 'export DEVKITPRO=/opt/devkitpro; export PATH=/opt/devkitpro/tools/bin:/opt/devkitpro/devkitA64/bin:$PATH; make clean && make -j8'
```

- 本机 UCRT64 g++ C++17 测试以 `-Wall -Wextra -Werror` 编译 19 个 C++ 单元并运行通过（覆盖 29 枚 PNG、两种推荐卡片、五档官方音质名、右下角音效图标顺序、EQ/混响、综合搜索、歌词跳转、心动队列替换与续补、播放页单/多歌手跳转、120 项虚拟网格与 16 条布局断言）。临时测试文件已清理。
- 主控端在 `devkitpro/devkita64:latest` 执行 `make clean && make -j8`，退出 `0`。全部 22 个 `source/*.cpp`、`qrcodegen.cpp` 和 193 个 LVGL C 源文件（含修改后的 `lv_image.c`）均在 `-Wall` 下零错误、零警告。主控端确认 `docker ps` 为空。
- 独立复核工作区产物。ELF 为有效的小端 AArch64 ELF64，共 62,633,216 字节，含 3 个可加载段。`liblvgl.a` 为 8,202,988 字节。NRO 的 `NRO0`（24,350,720 字节）和 `ASET` 均有效，启动图标（方案 A 新 `icon.jpg`，12,111 字节）和 NACP（16,384 字节）与工作区文件逐字节一致。RomFS（372,636 字节）的 29 枚 PNG（含 `effect.png`）和 `cacert.pem` 均与工作区文件逐字节一致。
- 该轮 `netease-switch.nro` 为 24,751,907 字节，SHA-256 为 `4fe35bbd4d3f08e790d9eb259b004b084797bb957a1c57373ab4ed403bab7c27`。核验脚本通过标准输入运行，根目录和 `build/` 无临时脚本。

## 真机验收与后续

- 账号与接口待真机验收，包括匿名与登录首页分页、24 个频道的服务端匹配、日推与心动换批、播单取流、扫码取消/过期、收藏权限及换号状态。分类清单按项目可用接口标签配置。
- 在掌机和底座验证焦点、触控持续手势、中文长标题、歌词翻译与罗马音布局、YRC 高亮、沉浸唤醒、队列动画和热点覆盖。
- 真机验证三类音频格式、五档音质与权限、暂停时重取流、错误重试、长期播放与缓存回收、重启后断点恢复。完整清单见 [TODO.md](TODO.md)。
- 真机检查私人 FM 批次、发现本地换批、EQ 与混响切换后听感、SD 卡缓存命中和 LRU、断网续播及设置重启恢复。
- 发布前检查 FFmpeg 实际链接配置与分发要求。
