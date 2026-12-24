# Windows 7/8.1 静态兼容检查

**状态区别：** Win10 x64 已真实构建/运行；旧 Windows 的导入扫描只是一道门槛，不是 Windows 7 SP1 或 8.1 的运行认证。此候选为 x64，不适用于 32 位 Windows。

## 已定位的两处旧系统风险

1. Qt 官方历史 SDK 的 `qtaudio_wasapi.dll` 直接导入 WinRT 的 `RoGetActivationFactory`、`WindowsCreateStringReference` 等；不可在 Windows 7 装载。正式包排除该插件，改带同 SDK 的 WinMM 插件 `qtaudio_windows.dll`。Win10 离屏与独立私有 Win32 桌面都实际加载了 WinMM（未触碰物理麦克风）。见[微软 WinRT API 的系统要求](https://learn.microsoft.com/windows/win32/api/winstring/nf-winstring-windowscreatestringreference)。
2. 开发阶段的 ggml CPU Worker 默认工具链宏向较新的 Windows 定标，造成 `KERNEL32!SetThreadInformation` **静态导入**。这会使整只 Worker 在 Windows 7 启动时失败，哪怕当前没有用到相关线程电源调节功能。[微软文档](https://learn.microsoft.com/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadinformation)明确标出最低为 Windows 8。最终打包脚本会拒绝仍带该导入的 Worker；以最终包内 `win7-static-audit.json` 为准，而非用较早开发版的 SHA 代替。

## 自行复核

在开发机针对解压后的**完整目录**检查，包括 DLL、Qt 插件与媒体子程序，不要只扫描 VoxKey.exe：

```powershell
python tools/pe_audit.py <解压目录> --output pe-imports.json
python tools/windows7_audit.py pe-imports.json --output win7-static-audit.json
```

报告区分常规强导入、延迟导入与包内 DLL 的导出转发链；同时记录架构、PE 子系统版本、仍需系统提供的 DLL、UCRT API set、需要下层系统更新的常见入口。新媒体助手也纳入扫描；它只依赖 Windows 系统库及 UCRT，包内为嵌套媒体 EXE 单独放置相应的 app-local UCRT，以便独立进程加载。

**边界：** `known_blocking_static: []` 意为“未命中当前已知阻断项清单”，不是对所有 Win7 各补丁级别系统导出的穷举对照，也不证明运行时动态加载的能力都可用。64 位支持、用户可写目录、正常的音频驱动、Media Foundation/DirectShow 系统组件与网络 TLS/根证书状态等仍需真机分别核对。N 版系统可能缺少 Windows 媒体组件，勿从不明站点单独下载系统 DLL。

## 旧系统实际验收顺序

1. 在真正的 Windows 7 SP1 或 8.1 x64 中解压到可写目录，从该目录外启动 `VoxKey.exe --version`、`VoxKeyEngine.exe --version`、`VoxKey.exe --list-devices --json`、`VoxKey.exe --list-models --json`。
2. 在程序旁的 Data/models 放入匹配目录清单的公开、已核验转录模型，用已授权 WAV 验证 `--transcribe-file` 的真实 CPU 结果，然后验证模型卸载与搬移。
3. 最后用空白文本编辑器、实际麦克风及全局快捷键核对焦点、只输出一次与取消后不输入。若失败，请记录系统完整版本、CPU 型号、哪个 EXE 和系统原始错误；不需发送个人录音或数据库。

本次不更改旧系统补丁/注册表，不启动用户的虚拟机，不把 Win10 的兼容模式或虚拟桌面当作一台 Windows 7。
