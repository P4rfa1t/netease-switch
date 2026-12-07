# netease-switch 交接记录

## v1.0.0 功能与真机状态

- 真机反馈已确认 `sys-netease` 成功启动。当前系统模块提供本地 MP3 和最多 128 首的混合交接队列。有效的本地 MP3 可尝试断点续播，坏缓存或其他格式条目可转在线 MP3。满队时心动续补会移出已播前缀。浮层负责服务启停、开机自启和播放控制，后台通过 `last_boot.txt` 报告最近启动阶段。剩余真机矩阵见 [TODO.md](TODO.md)。
- 歌手详情显示简介和「热门歌曲」「专辑」双标签。专辑优先请求 TV `tv-artist-page/albumlist`，用 `artistId` 和嵌套 `page` 请求现有游标，从 `albumids.page` 解析分页信息，兼容对象或 JSON 字符串，按专辑 ID 去重。TV 首批不可用时回退 `artist/albums/<id>` 的 `limit`／`offset`。TV 游标已建立时，后续失败可在当前页重试并保留已加载列表，重复或缺失的续页游标会触发失败处理。
- 详情页十字键分别按行和列移动，可在顶部操作、双列曲目、专辑格、分页和底部播控之间切换。列表重建、分页和返回时恢复有效焦点。设置页现有「播放」「按键说明」「关于与账号」「存储」四个标签。「按键说明」支持手柄移动至最后一行并返回标签，触屏可纵向滚动。
- TV 1.1.80 的高价值功能已接入。包括真实分页、多个热词及搜索联想、氛围漫游、音乐云盘、VIP 权益、FM 续批与垃圾桶、歌单收藏及曲目维护、八档音质回退、副歌标尺和听歌打卡。热榜优先读取 `tv/search/chart/detail` 的 `data.itemList`／`searchWord`，以兼容接口补齐稀疏榜单，最多 10 条。前台播放有四种样式、统一纯净模式、黑屏听歌和离线单曲管理。 [功能与按键](README.md)

## 构建与产物核验

- 本轮 Windows UCRT64 g++ 严格复跑前台 **21 组**、后台 **14 组**，共 **35 组通过**。两套均以 `-std=gnu++17 -O2 -Wall -Wextra -Werror -pthread` 编译，后台另链接 `-lcrypto`。前台覆盖 TV 专辑游标及回退、二维焦点、设置说明滚动、FM 批次、热词、息屏及原子写入。后台覆盖 IPC、混合队列、心动滑动窗口、断点、MP3、eAPI 和流缓冲。 [复跑命令](README.md#构建和测试)
- 复验了工作区现有的三目标交叉构建产物。三个 ELF 为小端 AArch64 ELF64。主程序的 `NRO0`、`ASET`、图标、NACP 和 RomFS 区段通过检查。NSP 的 `main.npdm` 与独立文件一致，ACI0 和 ACID 均为数值优先级 **24–63** 并允许 `svcUnmapTransferMemory (0x52)`。后台 ELF 的已分配段合计 2,652,923 字节，低于 2.75 MiB。浮层含 `MOD0`、`LNY2`，尾部为 `ULTR`。
- GitHub Actions 的 `build-switch` 用时 1 分 21 秒通过三目标干净构建、NPDM/OVL 校验和 SD ZIP 打包。音频缓存改用函数对象释放句柄后，`audio_cache.cpp` 已通过 Ubuntu GCC 的 `-Werror` 编译。两条工作流的 `host-tests` 现在检查 `libssl-dev`、`libsdl2-dev` 和 `libcurl4-openssl-dev`，覆盖 OpenSSL、SDL2 和 curl 的头文件依赖，完整 Ubuntu 主机测试待复跑。
- 下表是本地保留的构建产物校验值。主 NRO 的 NACP 显示 `0.1.0`，正式发布构建由 tag 覆盖版本号。

| 工作区产物 | 字节 | SHA-256 |
| --- | ---: | --- |
| `netease-switch.nro` | 24,948,515 | `692ea1a38505f664096f7cda9d6f39a84f188228b5f12fd23b71fa60dbc5b6a8` |
| `bg/sys-netease/exefs.nsp` | 415,568 | `e42c70c9c45b4c0ec4ab6edc83d907f7d86d28ad2f16d886fda6eae9cc5be672` |
| `bg/sys-netease/exefs.npdm` | 1,072 | `35bf8cedbbb182eb267fa5901b0bd2e52bd5b641d3e067a86961445d1059620e` |
| `bg/overlay/netease.ovl` | 585,788 | `bed887274aa1980191b470739535b5a214d9efede481be2fc241abfb79c87f05` |

## 发布准备

- Build 在 `main` 推送、PR 和手动触发时并行执行主机测试与三目标构建，产出 `netease-switch-dist`。Release 在 `v*` 标签推送或手动触发时干净构建三目标，两项作业成功后在独立的 Ubuntu 作业发布正式版本。手动运行可填已有标签，省略时使用所选引用名，并按标签取源码。标签用于版本化压缩包及主程序、浮层的 NACP 版本。
- `netease-switch-v1.0.0-sd.zip` 对应 SD 卡根目录布局，内含主 NRO、NSP、模块描述、OVL 和 libultrahand GPLv2 文本。Release 同时上传四个单文件和 `SHA256SUMS.txt`，后者列出压缩包和单文件的散列。 [安装路径](README.md#sd-卡安装路径)
- 两份工作流通过 YAML 解析和作业配置检查。用现有产物实跑了两份内联打包脚本，核对 ZIP 内五个文件的路径和内容以及五条 SHA-256。篡改优先级范围、移除 SVC 权限或去掉 `ULTR` 后，脚本均在打包前失败。
- 带浮层分发时，保留 libultrahand 的 GPLv2+ 对应源码及构建文件。FFmpeg 按实际 portlib 构建配置核对许可与对应源码分发要求。 [浮层依赖许可](third_party/libultrahand/README.md#license) · [FFmpeg 分发说明](https://www.ffmpeg.org/legal.html)

## 运行与回归要点

- API 线程用独立客户端和 1 MiB 栈，主线程用浏览、播放及会话代次校验结果。长歌单批量补全和视口加载只更新浏览数据。扫码、换号与退出取消过期任务，后台收到会话变更通知后自行重读会话。
- 前台由音频线程独占 SDL 设备，DSP 处理过的交错 S16 PCM 向首页提供律动数据。歌曲缓存用 `.part` 提交，设置、最近播放、断点和搜索历史原子替换并保留失败回滚。缓存删除用代次使旧下载失效。
- 黑屏提示结束并提交全黑帧后暂停 LVGL 刷新，继续轮询音频、HID 和 Applet 消息。Application 模式关闭背光前启用 HOME 焦点通知。焦点、底座、恢复或退出事件会恢复背光，失败时每 250 ms 重试。唤醒后等待输入释放。
- 后台通过 `ntv:bg` 与前台和浮层通信，播放线程就绪后才注册服务。Atmosphère `HasService (65100)` 在 HOS 12.0.0 起使用 TIPC，旧固件使用 CMIF。在线 MP3 通过 mbedTLS 直连并使用 192 KiB 字节环，暂停后恢复在线曲目或刷新失效 URL 时从曲首开始。 [Atmosphère SM 扩展](https://github.com/Atmosphere-NX/Atmosphere/blob/master/docs/components/modules/sm.md)
