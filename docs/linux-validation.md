# Linux 验收记录

## 实际环境
- 构建及主要测试：Debian 12.15 (bookworm) x86_64 的隔离用户态，云宿主 Debian 13.7 (trixie) x86_64。未启动或更改用户虚拟机。Debian 12、Ubuntu 并非各自内核启动的实机。
- 编译器 GCC 12.2.0；CMake 3.25.1；glibc 2.36-9+deb12u15；QtCore/Widgets 5.15.8+dfsg-11+deb12u3、Qt Multimedia 5.15.8-2。CPU 引擎为静态 transcribe.cpp 0.6.0，非 native 编译；没有实际无 AVX2 硬件或 GPU。
- 第二发行版：验证 Canonical 签名与校验和的 Ubuntu Base 24.04.5 LTS amd64（glibc 2.39），另解包该发行版官方基础桌面 GL/EGL/DRM 运行库，无系统 Qt。未修改宿主系统配置。另在宿主 Debian 13.7 的隔离运行环境执行 CLI。
- 包内二进制的未定义符号最高版本为 GLIBC_2.36 / GLIBCXX_3.4.30（实际包核查）；Ubuntu 22.04、老于 Debian 12 的发行版、ARM 均未验收。

## 已验证（非麦克风采集）

| 项目 | 方法与结果 |
| --- | --- |
| 可移动数据库 | Linux 存储集成 273 项断言通过：启动目录独立、含中文/空格的前后路径、两进程并发、收藏/文件导入保留、0 上限与恢复、清理记录断点、损坏/过新数据库拒绝覆盖与升级备份逐字节相同。 |
| 原生界面 | Qt offscreen 渲染真控件：浅色工作台、路径说明、820 px 紧凑深色高级设置；截图只使用临时示例数据，属于控件级证据，不代表显示服务器或真实托盘。 |
| ASR | Whisper Tiny.en 对公开英文演说命中 country；Moonshine Streaming Tiny 同录音的原生流式和结束结果命中 country；Whisper Tiny 对中文朗读命中“北京”。这些是端到端可用性样例，不是准确率衡量。 |
| 解码 | 小型 FFmpeg 只编入 file、pipe，且不启用网络、GPL 或 nonfree。用同一段现有演说转为 AAC/M4A、Ogg/Vorbis、Ogg/Opus、含独立视频轨的 MP4/MKV，实际解得约 11 秒单声道 16kHz PCM。 |
| 授权与隐私 | 英文夹具为 whisper.cpp 官方 JFK 公有领域演说，中文为 Caq 的 CC BY-SA 4.0 《北京话》18 秒剪辑。用于识别的现成录音、衍生格式夹具和识别权重均不随包；没有访问真实用户账号/录音、使用真实麦克风或前台输入。 |

## 不能声称通过的情况

云运行策略对创建尚未绑定的 AF_UNIX 流式套接字也返回 EPERM。Xvfb 不能创建自己的监听套接字，`vox-private-x11` 的归属检查正确拒绝执行。没有尝试绕开或连接真实桌面。因此不能把控件级 offscreen 测试说成实际 X11/Wayland 窗口、全局热键到前台、托盘、完整语音输入焦点、桌面剪贴板、PulseAudio null-sink 或真实麦克风的验收。需要普通桌面本机复测。运行已打包的 GUI 须允许它建立当前用户的本地 IPC；CLI 并不假装这次限制不存在。

测试音频出处：[whisper.cpp 公开测试样本](https://github.com/ggml-org/whisper.cpp/tree/v1.7.6/samples)，[《北京话》许可与署名](https://commons.wikimedia.org/wiki/File:Zh-%E5%8C%97%E4%BA%AC%E8%AF%9D-part_0.ogg)。[Debian Qt5 源码与补丁](https://packages.debian.org/bookworm/qtbase5-dev)，[Canonical 镜像验签说明](https://ubuntu.com/tutorials/how-to-verify-ubuntu)。

## 最终产物复核

- 源码快照：`VoxKey-source-portable-final.zip`，SHA-256 `f6b43699d5b0d33999e789568d125b2aa282735869f18d3cf506861366c0b3fd`。Debian x86_64 原生 Release，未交叉编译。
- 最终包：`VoxKey-0.1.0-linux-x86_64.tar.xz`，44950808 字节，SHA-256 `b3fb70978fdb6bd22add04d87f41957eb3a57b2eab25535106fc690921ec2116`。不含用户数据库、测试录音或 ASR 识别权重；包含应用原有许可提示音和两个已校验的 MIT VAD 资源。
- CTest：11 项通过；core.single-instance, core.postprocessing 因本地 IPC/回环限制明确跳过；独立 Xvfb 测试因虚拟显示套接字被禁止未通过，不计入通过数。
- 打包程序从中文路径 A 移至另一中文路径后，设置仍在新位置。Ubuntu 只读测试返回便携目录与可读错误而不在 HOME 偷建数据；真实只限 1 MiB 的临时内存盘填满时，应用失败且原数据库 SHA-256 不变，清空测试填充后恢复启动。
- Debian 生产 CLI 的六个完整离线转录：jfk.wav, jfk.m4a, jfk.ogg, jfk.opus, jfk-video.mp4, jfk-video.mkv，均命中 country，输入文件哈希不变。另在 Ubuntu 干净用户态通过中文“北京”样本与 Qt 多媒体插件解码精确 176,000 帧。
- Qt 应用文件队列真实导入两次现有公开 M4A，普通历史设 0，两条主动导入均有文本及保留音频；未调用麦克风/全局输入。
- QEMU-user 隐藏 AVX/AVX2，CPUID 单独实测两者均 0。同一最终引擎对完整 11 秒公开英语离线转录命中 country。验证的是 Linux x64 仿真 CPU 指令覆盖，不是实体旧电脑、Windows 或实时速度。

`final-server.log`：

```text
PASS: FILE then RAM on one model, identical output, no files; one ready/loading
PASS: premature EOF is an error; fresh process completes subsequent job
PASS: cancel between body fragments yields no output
```

`final-scope.log`：

```text
PASS: portable model, outside, parent, VAD, LangID, hardlink; symlinks=2/2; Windows junction=0
```

`final-vad.log`：

```text
PASS silero/live: status=0 previews=5 time=20.27s
PASS earshot/pcm: status=0 previews=0 time=8.52s
PASS earshot/live: status=0 previews=4 time=19.21s
PASS earshot/pcm: status=2 previews=0 time=0.05s
```

`final-ear-oracle.log`：

```text
jfk.wav: frames=687 voice_frames=464 max_abs=2.98e-08 mean_abs=4.33770014e-11 threshold_disagreement=0
beijing.wav: frames=1125 voice_frames=895 max_abs=2.98e-08 mean_abs=2.64888889e-11 threshold_disagreement=0
total_frames=1812 max_abs=2.98e-08
```

**整目录迁移**：

```text
queue_history=2 exit=0
PASS two real imported transcripts+raws/stable IDs/recording hashes, model found, preference persisted after moving whole folder to a different absolute Chinese-space path and changing cwd. Ubuntu without system Qt, no developer PATH.
```

**隔离中文听写链（不连接真实输入设备）**：

```text
real local dictation: priority/once/history0 passed; loopback unavailable
exit=77
```

本版历史详情另以 v1/v2 数据库真实迁移验证：备份逐字节相同、来源不明的旧记录不伪造原文；SQLite 约束错误时最终文本及 AI 详情同时回滚，历史 0、收藏及显式导入保留规则分别测试。

最终版包含 154 个 ELF 文件；Ubuntu 无系统 Qt、开发工具或系统 FFmpeg 的测试副本依赖闭合。九个 Qt 原版中文词典含 zh_CN/zh_TW 索引依赖。无系统 Qt 的 Ubuntu 实际通过 QTranslator 载入标准按钮：简体“关闭”、繁体“關閉”，卸载恢复英文。五张离屏 UI 图（含历史详情与供应商配置）只展示测试夹具。

正式快照的 GUI、平台层、存储、ASR、所有 CMake 源和测试源与 Linux 构建输入按 SHA-256 对照一致；最终验收说明随成品覆盖。未把 Windows-only 工具误列为 Linux 测试。压缩包包含 321 个清单条目与 SHA256SUMS，不附开发测试程序。

同一最终 worker 另外识别了 Caq 原始公开录音的**完整 76.258 秒**（不是把 18 秒剪辑补齐或拼接）。进度从 960,000 到 1,220,123 个采样并精确抵达输入总长度；非空中文结果含“北京”。仅证明真实输入跨过分块边界后走完整段，非逐字准确率保证。
