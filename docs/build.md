# 原生构建与可移植性核验

VoxKey 桌面端和 `VoxKeyEngine` 是独立原生进程。下面把构建环境、包内依赖和运行验收分开记录。**仅能编译、导入表没有发现明显问题，不代表软件已经兼容 Windows 7 或 8.1。** 不将转录模型、开发者配置、历史或录音打包；仅附两项固定摘要、可再分发的 VAD 资源。

## Windows x64

开发机：Windows 10 x64 10.0.19044，Visual Studio 2022 Build Tools，MSVC 19.44.35230，Windows SDK 10.0.26100.0。Qt 选 **5.15.2 的 MSVC 2019 x64 官方二进制 SDK**。不是声称这是最新或仍维护的 Qt 版本；Qt 的维护状态和该历史版本的安全限制与是否能启动是两件事。参考 [Qt 5.15 平台说明](https://doc.qt.io/archives/qt-5.15/supported-platforms.html)。只复用 Widgets、GUI、Core、Network、SQL、Multimedia 及其必要依赖，带简体与台湾繁体 Qt 控件的实际译文及其索引依赖，按 PE 依赖和使用场景选择插件；不分发 WebView2、Chromium、QML 或 Qt WebEngine。

开发者准备 CMake、Ninja、VS C++ x64 Build Tools、Python 3.9+、7-Zip。以下命令在 PowerShell、源码根目录执行。脚本把 SDK 和源码存放在本项目 `.build-tools/` 下，既不安装系统组件也不写全局 PATH。

```powershell
.\tools\fetch-qt5.ps1
.\tools\fetch-qt-sources.ps1
.\tools\build-windows.ps1
```

Qt SDK 三个压缩文件（qtbase、qtmultimedia、qttranslations；qttools 可选）的 SHA-256 钉在脚本中，来源为 [Qt 官方下载目录及 Details](https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt5_5152/qt.qt5.5152.win64_msvc2019_64/)。编译工具不打进运行包。原生推理依赖由 `engine/CMakeLists.txt` 钉定；可用 `-TranscribeSource <经过验证的源码路径>` 离线编译。编译整个引擎时会编译 ggml，旧机器请降低 `-Jobs`。

**复现实际交付的混合工具链候选。** 已准备上述 Qt SDK/源码后，运行 `tools/reproduce-windows.ps1 -Tag <未使用的标签> -MinGWBin <x86_64-MinGW的bin> -TranscribeSource <已核验的 transcribe-cpp-sys 0.6.0 源码>`。它分别以 MSVC 构建 Qt 界面、MinGW 构建 CPU 引擎，执行各自 CTest，再核对 Worker SHA-256、打包、用干净 PATH 检查插件与搬移。开发者需自行准备基础工具；最终用户不需要编译器。该脚本组合了本次逐步执行的构建命令；不同工具链版本生成的 EXE 不保证逐字节相同。

**独立 Worker 方式。** 也可使用 `-DVOXKEY_WITH_ENGINE=OFF` 构建 GUI，再依照 `engine/CMakeLists.txt` 构建 Worker，最终两个 EXE 同目录。二者通过进程协议通信，不跨编译器传递 C++ 对象。不得因启用此选项而发布没有 Worker 的“完整包”。

```powershell
python tools/package_windows.py --gui <VoxKey.exe> --worker <VoxKeyEngine.exe> --worker-sha256 <已验证的Worker SHA256> --qt <Qt-SDK前缀> --vc-crt <x64的Microsoft.VC143.CRT目录> --ucrt <Windows-SDK的ucrt/DLLs/x64目录> --asr-source <transcribe-cpp-sys-0.6.0源码> --mingw-bin <如使用MinGW引擎时的bin目录> --tag <新候选名称>
```

脚本拒绝替换已有包，避免覆盖使用者的 Data。它从指定 SDK、重分发目录和受控构建产物提取依赖，不复制 System32；QQ/浏览器安装目录等第三方程序的 DLL 绝不可作为来源。新包内包含应用 SHA-256、每个 PE 的架构/子系统/常规及延迟导入表、外部系统 DLL 清单、推理与 ggml 许可证、Qt 对应源码及第三方许可。运行时 Qt DLL 为可替换的动态库。发行者应核对 [Qt 5 许可](https://doc.qt.io/archives/qt-5.15/licensing.html)、[微软 VC 重分发和版本要求](https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist)、[微软 UCRT 部署](https://learn.microsoft.com/cpp/windows/universal-crt-deployment)。**当前为开发验证用途，没有对外发布。**

### TLS 与旧 Windows

官方 Qt 5.15.2 MSVC 包的 `qt_lib_network.pri` 禁用了 Schannel、启用动态 OpenSSL 1.1。VoxKey 的 Windows 模型下载与 AI HTTP 层改用 **WinHTTP / 系统 Schannel**；不分发已停止公众维护的 OpenSSL 1.1，不忽略证书错误。仅允许 HTTPS 或显式回环 HTTP；跨站重定向禁止转发 API 密钥、Authorization 和用户 POST 内容，只保留可公开的 GET 请求头（含 Range）。目标端 TLS 版本、受信任根证书、WinHTTP 和媒体组件仍取决于具体系统；不安装证书、不修改注册表。Windows 7 的 TLS 默认值区别见[微软说明](https://learn.microsoft.com/en-us/mem/configmgr/core/plan-design/security/enable-tls-1-2-client)。

`tools/net/test` 是本地回环集成测试；无真实语料、账号或密钥。可单独用 CMake 编译该目录并执行 `voxnet-test.exe`。另有 `--public-head` 可选项，只对 Qt 官方站点发不带凭据的 HEAD，不属于常规离线测试。

### 验收边界

| 项目 | 证据要求 |
|---|---|
| 启动/移动 | 将新候选副本放入中文、含空格的新目录，从不同工作目录启动；只读测试不能回退到用户目录。不要仅测试开发程序的 PATH。 |
| Qt 插件 | 包含 qwindows、qoffscreen（测试）、SQLite、WinMM 及播放服务。官方独立 WASAPI 插件的 PE 静态导入包括 WinRT 的 RoGetActivationFactory 等新 API，候选包主动排除它，以免给 Win7 引入此依赖。仅看到 DLL 文件不等于能识别或能从麦克风录音。 |
| Windows 7 SP1、8.1 | 本机无授权的旧系统测试机。Qt 版本、宏或 subsystem 标记不足以证明旧系统可用；还须核对所有依赖的导入、CPU 特性、TLS、媒体组件以及实际离线识别闭环。 |
| Windows 11、32 位 | 本轮 windows-x64 包不能运行在 32 位 Windows。未验证 Windows 11、原生 x86 和实际老 CPU。 |
| 音频和焦点 | 不读取真实麦克风、个人录音、历史，不向用户正在编辑的窗口发送按键。手工真机验收应由知情使用者在空白编辑器中进行。 |
| 模型 | 首次使用时需下载或从经授权来源放入兼容模型后再断网。模型不随软件重分发。 |

## Linux

Linux 需独立原生编译，不能把 Windows 测试结果当作 Linux 结果。Qt5、SQLite 驱动、音频服务插件及 Qt 平台插件必须配套；X11 与 Wayland 权限和全局快捷键/输入限制分别验收。对特定 Debian 版本构建的 ELF 不代表可以在更老的 Ubuntu/glibc 上运行。最终以已记录的发行版、桌面会话、实测文件、系统库下限及桌面验收结果为准。


## 本轮 Windows 实测证据

- Windows 10 x64（10.0.19044）在只有 System32 和 Windows 目录的进程 PATH、独立用户配置、非程序当前工作目录下运行。主程序和引擎能分别报告版本；设备列表与模型列表输出合法 JSON。使用含空格及中文的两个目录移动副本后，原测试数据库的标记、模型目录和 SQLite 完整性保留；在改向后的测试 profile、temp 及启动工作目录未观察到模型或数据库。这是**同盘**验证，不是全系统文件审计或跨盘认证。
- 对包内原始插件执行加载而不枚举或打开物理麦克风：Qt 5.15.2 的 Windows 与 offscreen 窗口插件、WinMM 录音插件、DirectShow、Windows Media Foundation、SQLite 全部装载；另外实际创建 Widgets 离屏画面、执行内存 SQLite 查询。媒体插件能装载**不代表**每种音视频格式都能完整解码。
- 网络：无凭据的官方下载站 HTTPS HEAD 得到 200；对带合法 SHA 和许可证的固定 Silero 模型、经过 CDN 跳转后的 64 字节 Range 请求得到 206、`bytes 0-63/1241056` 和 GGUF 头。Windows 使用已有 `HTTPS_PROXY` / `HTTP_PROXY` 或系统 WinHTTP 设置，并按 `NO_PROXY` 处理直连；显式环境代理目前仅支持无凭据 HTTP 类型，不支持的设置报错而不会静默绕过。验证了自签证书拒绝、跨站密钥不转发、跨站 POST 拒绝、短响应报错、分段读取及取消。
- 真实离线文件队列：纯系统 PATH，使用经许可的公开 JFK 讲话样本及 Whisper tiny.en Q8_0，将同一段音频加入 Qt Session 两次。两条结果都包含期望单词且源文件哈希未变；整个任务只观察到一个 `--serve` 子进程，无失败回退。该测试不访问用户麦克风，不对用户窗口发送粘贴。可用 `tools/verify_offline_queue.py` 以显式授权的样本复测。
- 静态导入：Qt 官方 WASAPI 插件直接依赖 `RoGetActivationFactory` 与 WinRT 字符串 API，故未放入候选包；实际使用经上述加载验证的 WinMM 插件。Visual Studio 工具链或 EXE 的子系统版本都不能证明 Win7/8.1/旧 CPU 能运行。

- Windows 的旧系统静态导入筛查、可读报告和实机测试顺序，另见[Windows 兼容性核验](windows-compatibility.md)。封包通过不会替代旧机测试。
