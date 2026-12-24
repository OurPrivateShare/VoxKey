# 录音、快捷键与结果输出

基线来自 Handy 的 `src-tauri/src/settings.rs`、`shortcut/handler.rs`、`transcription_coordinator.rs`、`audio_toolkit/`、`clipboard.rs`、`paste_tx/`。VoxKey 的对应代码在 `platform/`，不启动 Handy，也不读取 Handy 的设置或历史。

| 操作 | VoxKey 的实现 | 验证范围 |
|---|---|---|
| 开始、停止和取消 | Windows：RegisterHotKey + 专用消息窗口，仅在绑定组合按下时检测该键的释放；X11：XGrabKey 和专用事件连接，不采集任意文本按键。取消键仅在任务进行时截获。绑定冲突报出具体组合。 | 状态机的短按、长按、切换、按住、后处理和取消在隔离测试覆盖。原生主机热键必须在目标桌面人工测试。 |
| 热键默认值 | Windows Ctrl+Space / Ctrl+Shift+Space；Linux Ctrl+Alt+Space / Ctrl+Alt+Shift+Space；Esc 取消。默认短按切换、长按松开结束，300 ms。可改为纯按住或纯切换。 | 与 Handy 的 Windows/Linux 条件编译分支核对。 |
| 麦克风 | 选系统默认或具名设备，按需开流；请求 16kHz 单声道，有差异则流式下混并重采样。识别输入为 PCM16LE WAV；不覆盖同名文件，写入限定可执行文件旁 Data/temp 或 Data/recordings，取消和错误删除本次未完成文件。 | 立体声**数值夹具**验证任意分块与头部字段。未读取真实用户麦克风；断连、权限、长录音和实体设备需实测。 |
| 插入文字 | 未抢焦点。Windows 再核对前台窗口、进程和子控件，支持 Unicode 直接输入以及三种粘贴快捷键。X11 再核对输入焦点，用 XTest 模拟粘贴；选“直接输入”时，还必须明确选择可用的 xdotool（优先可信便携包 libexec/xdotool，否则检查系统 PATH）；使用定向窗口 ID 和标准输入；目标程序可能拒收定向事件。没有可用工具则提示改用粘贴，不静默覆盖剪贴板。脚本必须是用户明确配置的绝对可执行路径，文本是独立参数，不经 shell；超时/取消会终止子进程，不自动提交。 | 延时期间免重复输出、焦点丢失、取消、模拟失败均应保留结果。隔离测试不向真实桌面发送键盘事件。程序不能证明目标应用确实消费了已发送的按键。 |
| 剪贴板 | 默认 Windows Ctrl+V、Linux Shift+Insert；Linux 在可用时同步 PRIMARY。默认快照原 MIME 内容，发送前等待 60ms，发送后 Windows 60ms / Linux 500ms 恢复。写入加随机标记，只还原自己仍持有的结果，不覆盖期间用户新复制的内容；过大快照拒绝自动替换。可改为保留结果或不自动粘贴。 | 离屏 Qt 剪贴板，不读取系统剪贴板。系统专用延迟格式的全部语义仍需要对应应用测试。 |
| Wayland / X11 限制 | Wayland 不假定能检查其他窗口的焦点或模拟按键；可以将桌面快捷键绑定到应用命令，结果复制后手动粘贴。只在真实 X11 会话使用 X11 接口，不把 XWayland 视为完整权限。 | 未把无显式权限的 Wayland 报为成功。真实桌面合成器待测。 |
| 登录启动 | 只在明确启用时加入当前用户 Run 项或 XDG autostart 桌面文件；禁用只删除值/内容与本实例匹配的条目。移动目录前先禁用，移后重新启用。 | 未写入用户真实自启动。 |

## 隔离测试

平台模块可独立构建，也可从项目顶层运行 `ctest -R vox-platform-io --output-on-failure`。测试强制 Qt offscreen、注入虚拟输入目标；不注册系统热键，不开启麦克风，不发送按键，不读写真正的剪贴板。Windows x64、Qt 5.15.2、MSVC 19.44 已运行离屏测试；不能据此承诺 Windows 7/8.1 或所有外部应用兼容。

## 系统接口资料

- [Microsoft RegisterHotKey](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerhotkey)：组合注册、冲突和保留快捷键。
- [Microsoft SendInput](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput)：受 UIPI/目标权限限制；失败时不提升权限、不重试粘贴。
- [Qt 5.15 QAudioInput](https://doc.qt.io/archives/qt-5.15/qaudioinput.html)：设备输入流、格式和状态变化。
- [Xlib 手册](https://www.x.org/releases/current/doc/libX11/libX11/libX11.html)：X11 快捷键独占冲突、焦点及事件处理。

## 音频和隐私细节

- 历史上限为零的普通听写可使用纯内存输入：传空路径时不会打开临时 WAV；按块送出规范化 PCM。停止时发送最后不足一整次重采样的余量，取消时直接丢弃。数值夹具已验证这两条路径从未打开文件。
- 按需录音为默认。显式开启常驻麦克风才会在后台打开输入流；未听写时直接丢弃音频，不存盘、不向识别器发送。延迟关闭模式将输入流保留 30 秒，可选单声道或默认下混。Handy 的合盖备用麦克风检测在 Windows/Linux 原实现均恒为否。
- 默认不播放提示音；启用后走选定的音频输出设备。marimba/pop 四个已有界面提示音及 MIT 许可来自用户指定的本地 Handy 源目录，随 Qt 资源捆绑；自定义起止提示音可放到便携 Data/sounds/custom_start.wav 和 custom_stop.wav。
- 用户启用“录音时静音”后，Windows 通过 Core Audio、Linux 通过可用的 pactl 访问原输出设备；原先已经静音的设备不会被取消静音。正常停止、取消或错误时恢复本次修改。不具备权限将提示而不阻塞录音。强行终止进程/设备丢失时不能保证恢复，需检查系统音量。开发测试未改动本机音量。
- Windows 调试项“可靠粘贴”默认关闭。Qt 的延迟 MIME 读取发生在发送粘贴键之后才算回执；末次读取后等待 200ms，重新查验焦点和剪贴板所有权后才提交。8 秒仍无回执或用户改变剪贴板则不提交。回执代表系统请求了文本，不证明目标应用已插入。隔离测试覆盖多次读取、早读不计和内容被覆盖。若已发出粘贴键后再按取消，立即禁用提交，但不提前恢复旧剪贴板或送出下一段文字，避免慢窗口粘到原先的私密内容。临时剪贴板设置 Windows [排除历史与设备间同步](https://learn.microsoft.com/en-us/windows/win32/dataxchg/clipboard-formats)的提示，不能约束第三方剪贴板管理器。保持原剪贴板模式拒绝展开资源管理器虚拟文件流。
- Linux 可选集成测试：配置 -DVOXKEY_X11_INTEGRATION=ON 后运行 ctest -R vox-private-x11 --output-on-failure。脚本创建独立 Xvfb/私有 HOME 与 XDG 目录，二进制检查虚拟显示服务器的父进程，不接受现有桌面。测试对象是专用的外部 Qt 编辑器，不使用用户文档。Debian 隔离环境尝试启动 Xvfb 时，系统拒绝创建 UNIX 显示套接字（EPERM）；因此未验证真实跨进程输入、焦点和粘贴，不会改连真实用户桌面。

以上为平台库能力。UI 暴露项、完整端到端转写、真实系统与麦克风验收，以主功能对照和实测记录为准。
## 收尾录音与输入工具

- Handy 的 extra_recording_buffer_ms 默认 0；界面范围 0–1500 ms、步长 50 ms（settings.rs、RecordingBuffer.tsx、managers/audio.rs）。用途为用户松开热键或再次按键停录后，明确延长采集几毫秒以免漏掉句尾，不是起始预录，不与 VAD 挂钩，也不会自动添加隐藏录音。VoxKey 的 requestStopRecording() 始终异步事件循环：重复停录不延长定时，计时中继续接收采样、实时 PCM 和电平；取消、输入设备失败、关闭时取消定时，丢弃本次数据而不会迟到触发转录。0 ms 默认直接排队停止。生产定时器离屏测试覆盖异步、重复请求、取消和下一轮可重用；真实麦克风留给目标系统验证。
- Handy typing_tool 枚举：auto、wtype、kwtype、dotool、ydotool、xdotool（settings.rs/clipboard.rs）。其 auto 路径可能按桌面环境遍历外部工具，但 VoxKey 采取更严格的原输入目标校验：
  - Windows：auto 为原生 UTF-16 SendInput。Windows 上不调用 Linux 工具。
  - 真实 X11：auto 为原生 XTest 粘贴组合；自动 Unicode 直输没有原生实现，需用户明确选择 xdotool。只有已安装在 PATH 或可信便携包 libexec 中的 xdotool 才出现在 typingTools() 列表中；不运行未知程序来探测可用性。发送时再验证目标和工具，工具丢失或目标改变会保留识别结果、不切换其他工具。不读取用户当前编辑内容。
  - Wayland、XWayland 或没有桌面权限的会话：不能可靠验证其他应用的焦点，故不使用 wtype/kwtype 的全局输入，也不通过 dotool/ydotool、设备节点、守护进程或提权规避这一限制。通过桌面自己的快捷键绑定、手动复制与粘贴继续工作。即使这些工具已安装也不冒充可对原目标安全自动输入。
- 检查本机 Windows 的 Linux 工具命令无匹配；实际 Windows 平台只提供 auto。项目 Linux 便携包可带已验证 xdotool/依赖，本次 Debian 云端环境禁止真实 Xvfb 套接字创建，故没有宣称实际 X11/Wayland 直输验收成功。
- [Wayland 官方架构说明](https://wayland.freedesktop.org/docs/book/Architecture.html) 与 [xdotool 项目](https://github.com/jordansissel/xdotool) 可查平台限制。VoxKey 不安装这类输入工具、不改系统权限。

## 忙期热键与文件任务优先级

基于 Handy `transcription_coordinator.rs` 的 busy-input、press/release 状态转移：
- 识别、AI 后处理、粘贴延时或写入历史期间，记住第一个新热键，不因忙而静默吞掉。切换/混合短按对应的锁定请求，第二次按同键会取消（两次净为零）；不同绑定不取代第一个请求。按住模式中若在前任务结束前已释放，则放弃这次请求；超过混合阈值的完整长按同理。忙期短按混合仍锁定等待。持续按住跨越前任务结束时，沿用原按下时间进入下一轮。
- 原始按键发生时捕获一份不抢焦点的窗口/子控件/进程快照；等待时不替换尚未完成的上一轮目标。只有上一个操作结束、或者当前文件任务已被控制器标记为安全可抢断时，采用下一次快照。之后实际输出还需验证目标仍是同一个。不会自动切换窗口。Esc 明确取消后清空待输入，旧计时器失效。
- 用户文件解码、识别和后处理可以让位于听写，由控制器取消当前计算、将原文件重新排队；已开始的历史写入短事务不抢断，先等待提交或失败。平台 `setFileMayYield` 默认关闭，必须由控制器对安全阶段显式开启。待热键优先于文件队列。
- 按下防抖 30 ms，按住/混合模式松键延迟 50 ms 以识别 X11 的合成释放/重复按下；不是额外的音频尾缓冲设置。使用松键实际时间判定长短。界面事件循环不中断。

Windows Qt 离屏回归覆盖忙期双按抵消、不同绑定、完整长按放弃、按住跨越结束、短按混合锁定、取消清除、安全文件立即让位、不可抢断队列、以及前一个输出仍延迟时从另一窗口触发新热键（旧发送次数 0，新快照只用于下一轮）。`platform_fixture.h` 仅供 C++ 测试友元构造注入：预先提供数值 PCM 或已许可 WAV 的原始采样写入正式 CaptureSink，复用流式重采样、写入、零历史、尾缓冲；不打开真实麦克风，不枚举真实设备、不静音、不播放提示音。不存在可从正式应用调用的 CLI 或环境变量开关。相关 end-to-end 验收另见项目主测试记录。
