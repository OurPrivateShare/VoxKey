# VoxKey 本地识别引擎

独立的 C++ 进程直接链接 Handy 同版本的 **transcribe.cpp 0.6.0**、ggml 及静态 CPU 后端。它不启动 Handy，不发网络请求，不需要 Qt、WebView、Python、Rust 或系统级模型缓存。运行时读取调用方明确传入的本地模型和输入。上游原始代码通过 `transcribe-cpp-sys` 的源包取得；不是 Whisper 专用实现。支持的模型架构和变体由该版本本地加载器决定；不要把普通 GGUF 语言模型、任意 ONNX 模型或所有 BIN 都当作 ASR 模型。

## 构建

使用 CMake 3.18+、C/C++17 编译器。若走在线构建，建议 3.24+。官方源包按 Cargo.lock 内 SHA-256 固定校验；断网时用 `-DVOXKEY_TRANSCRIBE_SOURCE=<已解包的 transcribe-cpp-sys-0.6.0 目录>`。同一模块可独立构建或作为 GUI 的子目录：

```sh
cmake -S engine -B engine/.work -DCMAKE_BUILD_TYPE=Release
cmake --build engine/.work --config Release --target VoxKeyEngine
ctest --test-dir engine/.work -C Release --output-on-failure
cmake --install engine/.work --config Release --prefix ./portable
```

CPU 基线使用 `TRANSCRIBE_X86_CONSERVATIVE`，关闭 native/AVX/AVX2/FMA/F16C 等强制开关；无 OpenMP 依赖。CPU 是否真的可在某台旧机运行，仍取决于打包工具链、运行库、进口函数和真实测试。默认不编入显卡后端，不会因为没有 GPU 而无法 CPU 推理。构建时显式选择可选后端需安装该后端的开发工具，部署时另行校验其依赖。许可证随 `cmake --install` 写入 `licenses/`。不默认附送识别模型或启用 Hugging Face 缓存；随包仅提供有独立 MIT 授权的小型 VAD。

## 进程约定

- `--version`：输出实际链接的版本。`--devices --json`：输出设备列表及当前进程索引，勿在不同运行中单独持久化索引，宜由名称和种类重新匹配。
- `--probe --model ABS --json`：只读元数据，返回 `family / variant / roles / asr / languages / languageDetect / translate / vocabulary / streaming`。辅助模型的 `asr=false`；扩展名不是类别判断依据。
- `--model ABS --input ABS --language auto --backend cpu --json`：从规范化的 **16000 Hz 单声道 16 位带符号 PCM RIFF/WAV** 离线识别，返回一行 UTF-8 JSON `{"text":"…","language":"…","backend":"…"}`。应用先转换其他音频格式。显式语言传短码，如 `zh`；语种识别不受支持且模型只含一种语言则自动选它。
- `--threads N`（1–64）、`--device N`（进程内枚举）、`--backend auto|cpu|gpu`、`--translate`（英语）、可重复 `--word WORD`（原生词表）。不支持的词表、翻译、指定 GPU 等显式报错；不伪装成功。
- `--live` 替代 `--input`：从标准输入收 PCM16LE 原始帧（无 WAV 头），流式模型通过原生 begin/feed/finalize 生成预览；关闭 stdin 正常结束，向父进程输出最终结果。非流式模型拒绝。取消时终止本次子进程，不要把不完整结果粘贴出去。
- stderr 为 JSON 行。离线仅阶段和进度（样本数），错误行含 `phase,error`，非零退出；`preview.text` 包含私人听写，只交给浮窗，不能写日志。流式中间结果不能当最终结果。
- 长文件独立分段，尽量在近秒最低能量边界切分，保留每个采样；检查会话支持的时长，每段内输入受限以约束内存。该分段不是 Silero 声音活动检测。部分失败不拼接伪成功结果。

## 可复现真语音验收

`engine/verify.py` 只接受显式参数，不读取麦克风。用给定、已获许可的文件喂给实际本地 worker，在不同工作目录和中文空格路径验证结果；同时验证坏 WAV、缺失模型、错误线程、无 GPU 和不支持流式的错误路径。

```sh
python engine/verify.py PATH_TO_ENGINE ABS_MODEL ABS_WAV --language en --contains country
```

本工程的开发测试素材（**不随便携包发布**）：

* 英语：whisper.cpp v1.7.6 的 [JFK 11 秒演说片段](https://github.com/ggml-org/whisper.cpp/blob/v1.7.6/samples/jfk.wav)，[原录音公有领域说明](https://commons.wikimedia.org/wiki/File:JFK_inaugural_address.ogg)。测试模型：[Handy 发布的 Whisper tiny.en GGUF](https://huggingface.co/handy-computer/whisper-tiny.en-gguf)。Q8_0 SHA-256: `e8c9b73c06344307d8b346e07fbe93dd88d894627854bcff31523f1ce44394fa`。
* 中文：Caq（2016-06-21），[有声条目《北京话》](https://commons.wikimedia.org/wiki/File:Zh-%E5%8C%97%E4%BA%AC%E8%AF%9D-part_0.ogg)，[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/)。开发测试将原素材转成 16 kHz 单声道 PCM，截取开头 18 秒；若分发该改编录音须保留相同许可证和署名。本地验证使用 [Handy Whisper tiny 多语 GGUF](https://huggingface.co/handy-computer/whisper-tiny-gguf)，按 Handy catalog 内 Q8_0 的长度和 SHA-256 校验。
* [引擎仓库](https://github.com/handy-computer/transcribe.cpp)；[精确版本源码](https://crates.io/crates/transcribe-cpp-sys/0.6.0)；src 包 SHA-256 `7f20aca77f01e07a7080ee850286b03518e65514b7478348287d2c7a7c69473e`。

## 纯内存、辅助模型与驻留服务

- `--pcm-stdin` 替代 `--input`：所有 ASR 家族可直接读取 stdin 的 PCM16LE（无 WAV 头）。与 `--live` 互斥。历史上限为 0 时，父进程可完全不写临时 WAV。
- `--hint-word` 是宽容词表：模型支持原生 vocabulary 时应用；不支持时不妨碍转录。与明确要求原生词表、用错即报错的 `--word` 不同。
- `--vad-model ABS` 指定本地 VAD：使用 Silero 的原生概率与语音区间，在限定窗口内去掉过长静音；完全无声区间不送识别、不生成内容。没有此参数时不做 Silero 检测。`--vad-backend auto|none|silero|earshot` 选择算法：auto 且有 --vad-model 时按 Silero 处理，none 不启用。默认随附 `Data/models/silero-vad-v6.2-F32.gguf` 和 `Data/models/earshot-v1.2.2.weights`；二者都只是语音活动检测，不是 ASR。Earshot 使用 16 ms 帧和模型内实测概率；权重必须在外部 Data/models，既不编进程序，也不读取用户原有 Handy 数据。
- `--langid-model ABS` 与 `--language auto` 搭配，可重复传 `--allow-language zh`，在允许语种、辅助模型标签和识别模型语言的交集内选择。VAD 支持离线和实时；Silero 实时使用原生逐帧概率序列，Earshot 使用与原版逐帧比对的概率（均通过抖动抑制和语音前后留白）。VoxLingua 辅助语种识别限离线，默认分析前 5 秒语音，用 --langid-seconds 2..30 可调。带 --langid-when-needed 时，若 ASR 原生支持语言检测则跳过辅助语言模型。可选 GPU 构建为 `-DTRANSCRIBE_VULKAN=ON`，未随 CPU 便携候选验证或分发。
- `--serve --model ABS --json`：只在调用方要求模型驻留时使用。第一次收到 stderr 的 `{"phase":"ready"}` 后，在 stdin 按字节提交 `FILE <数字id> <标准Base64编码的绝对UTF8路径>\n` 或 `PCM <数字id> <偶数字节数>\n` 后紧跟完整的 16k 单声道 PCM16LE。数字 ID 长 1–20；RAM 帧 2 至 4294967294 字节，实际只按模型窗口读入，不照声明长度分配。每次只提交一件任务，在 stdout 收到含 id 的最终 JSON 后再发下一件。**只复用权重，不复用 session**，避免把上一段语音状态带入下一段。输入截断、识别错误都不生成伪成功；父进程应丢弃已失败进程，重新加载以继续排队任务。`QUIT\n` 或空闲时 EOF 释放全部权重；中途取消直接终止该次子进程。任务 id、后端/模型/语言/词表变更键与空闲计时由父程序管理。实时 `--live` 独立于此批处理驻留协议。

## Windows 实测记录（2026-12-24）

Windows 10 19044 x64、i7-9750H、MinGW-w64 GCC 16.2.0 UCRT POSIX、CMake 4.4.3；专用 CPU 构建，GGML_NATIVE/AVX/AVX2/SSE42/F16C/FMA 关闭。不是 Windows 7 SP1、Windows 8.1 或无 AVX 实体机器认证。临时开发机同时存在其他编译工作，下述耗时用于量级参考，不是速度承诺。

| 测试 | 观察到的行为 |
| --- | --- |
| 英语，11s 公有领域 JFK 录音 | Whisper tiny.en Q8_0（文件、纯内存）都识别出两句询问；代表运行 10.35s / 6.25s。 |
| 中文，18s 现有授权朗读 | Whisper tiny 多语 Q8_0、固定 zh 输出包含“北京”（7.61s）。小模型会把“北京话”误作“北京化”，不据此宣称逐字准确。 |
| 中文，纯内存 + Silero + VoxLingua107 | 限定中文/英语，辅助模型实际选 zh，ASR 输出包含“北京”；多模型冷启动 38.62s。 |
| 非 Whisper 的识别与流式 | Moonshine Streaming Tiny Q8_0 离线得到完整英文（5.62s）。自适应 1–4 秒的原生流式预览同一录音，17.55s、5 次修订，最终文字与离线一致；较早按 200ms 固定喂入是 80.83s、20 次修订。此 CPU 上不能保证等速实时。 |
| 能力与错误 | 用 ASR 权重当 VAD、坏 WAV、奇数 PCM 字节、缺失模型、CPU 包要求 GPU、无词表模型接强制词表、非流式模型要求原生流均明确失败；宽容提示词不会阻塞不具备原生词表的模型。|
| 路径、安装 | 同一真实录音与模型同时复制到包含中文/空格的路径，从其他 CWD 成功运行；对测试目录的已存在模型执行安装后原文件哈希不变。两个 CTest 基础检查通过。|

`verify_fixtures.py` 使用 `verify.py` 的公开录音与模型，还需 [Moonshine Streaming Tiny（MIT）](https://huggingface.co/handy-computer/moonshine-streaming-tiny-gguf/tree/85ddff612fa3a2cf40b2f745abcfa90ef82f293b) 和 [VoxLingua107 ECAPA（Apache-2.0）](https://huggingface.co/handy-computer/lang-id-voxlingua107-ecapa-gguf/tree/41cf26039e317c6b8883bf0a61b0785dc663fc26) 的默认 Q8_0。只保留用于测试的公开素材于开发目录，不包含在安装包或源码归档。

**驻留扩展后的复测**：同一进程先处理中文路径 FILE，再处理纯内存 PCM，输出对应请求 ID，文本相同，仅加载权重一次，没有添加临时文件。截断帧明确报错并退出；新进程可继续后续任务。取消后没有晚到的最终文本。完整非驻留路径在相同候选也重新跑通（当前工作负载下，Moonshine 原生流式为 5 次预览 / 40.46s）。基准中多语 tiny 的译英模式有输出，但这段中文小样本译文严重失真；不能据此确认翻译质量。该中期驻留验证 worker SHA-256（非最终包）：22cf7ec96c8a9cc7168a5f257bdff646d70936f085244c1ecc7ad6e67c20d3b3。独立复测：`python engine/verify_server.py <可执行文件> <公开素材目录>`。
## 便携文件约束与最终候选验证

ASR、VAD 与语言识别模型的路径必须是**实际 worker 可执行文件旁**的 `Data/models/` 里的绝对路径；允许普通子目录，不允许 `..`、软/硬链接（含 Windows junction 和重解析点）或非普通文件。工作目录无关，用户指定的输入音频可以在便携目录外。该约束同样适用于直接运行 worker，不提供跳过开关。验证脚本用公开许可的样本、临时中文路径和独立的模型副本，不读用户真实数据。

- `verify_scope.py ENGINE FIXTURES`：验证模型路径和辅助模型边界、硬链接，按平台权限测 symlink，Windows 另测 junction。
- `verify_vad.py ENGINE FIXTURES Data/models/earshot-v1.2.2.weights`：真实 JFK 录音验证两种模型的流式输出与预览、Earshot 离线识别、错误权重明确报错。Windows 工作机的一次实测：Silero 流式 5 次预览、19.18 秒；Earshot 流式 7 次、10.42 秒；Earshot 普通离线识别 5.16 秒。受负载影响，同一录音耗时和预览次数会变，不能当作实时保证或识别准确率。
- 第一轮 Windows x64 MinGW CPU 候选 SHA-256（已取代，存在 Win7 loader 阻断）：`91b5ad0b1212ac30a42b95f4a6ec9ce9cc5f2cdc390d82c69f75b75cb38701e2`。构建后 CTest 3/3；设备/5种 GGUF/普通与实时识别/故障分支共 16 项真实素材回归全部通过。另测驻留的 FILE/RAM 一致、截断后重开、取消不输出，双 VAD 与便携范围测试均通过。Windows 这次测试可创建 junction 和硬链接并验证拒绝，普通 symlink 受权限限制未测。显式安装验证两份 VAD 均置于 Data/models，哈希与来源一致。对 Win7/8.1、GPU 加速、其他未测模型系列不作实机声明。
## Win7 静态导入阻断修正与语言来源

第一轮候选发现 ggml-cpu.c 在新版 Windows SDK 默认的宏版本下，额外静态链接了可选电源节流政策 API。依据 [Microsoft SetThreadInformation 文档](https://learn.microsoft.com/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadinformation)，它最低支持 Windows 8，会使 Windows 7 加载失败。构建现显式设置 ggml-cpu 的 WINVER 与 _WIN32_WINNT 为 0x0601，使用上游已有的 Win7 分支（仅省略这个现代 Windows 的可选节流优化）。不修改原生依赖源码，不改系统 DLL。新增 MinGW CTest 专门防止此函数静态导入回归，最终 PE 审计未发现已知的更高系统静态导入（不等于完整老系统验证）；UCRT 运行库还需随应用的下层运行库与系统服务条件验证。

识别结果额外提供 languageSource: selected（调用方确实指定语种）、single（原生模型明确仅支持单语）、detected（辅助语言识别）、model（ASR 原生报告）、unknown（缺失或不一致）。language 字段是输入语言，与翻译独立；translated 为是否请求了且完成支持的译英任务。未识别时不猜测语言，不把 auto 当作语言写入记录。

Win7 目标与语言来源验证中期候选 worker SHA-256（已替换）：0e68cf2348cfb9a5013fd7718f261a5a1960eeb7f78e36c39f2f9882535b3b3f。Windows 10 工作机验证，不冒称 Win7/8.1 实机；完整 CTest 新增静态检查。
## 长音频分段

参考 Handy 的 long_form_chunking 设置，默认启用质量导向停顿切分；关闭传 --no-long-form。原生流式模型和自带 long-form 能力的模型优先使用其本身的处理能力，不额外做可选切分；其他非流式模型超过可选窗口优先寻找约 30 秒附近的安静帧，最大 40 秒。停顿搜索是 VoxKey 的低能量确定性实现，并非 Handy 原版神经概率规划器。无论开关如何，始终按原生模型的 effective_max_audio_ms、60 秒内存窗口和 Earshot 前导帧约束分块；这与 Handy 长音频整段模式的无上限表现有刻意差异。单独的 --live 使用模型的流式 API，不使用此批式分段规则；非原生流式模型目前不提供 Handy 的实时分块预览。

上一轮 Windows Win7 目标候选 SHA-256（斜杠修复前，已替换）：6926f829dd9441505cda536ef751532c5c966624f2f77cbf141041ae88a5caea。CMake CTest 共 5 项通过（含 chunk-policy 和 PE 静态导入），按工具的完整已知 API 审计清单无阻断；仍未在实际 Win7/8.1 环境运行。
包级实际 Qt 路径回归发现新版 MinGW 文件路径会缓存正斜杠的根组件，与原生可执行目录的反斜杠比较误拒。最终 worker 在 Windows 中先规范化原始 UTF-16 路径的分隔符再构造 filesystem path；仍严格检查实际 exe 所在 DATA 根、路径遍历、普通文件和软硬链接。正、反斜杠的实际中文空格绝对模型路径均测试通过；越界、外部辅助模型、硬链接、junction 拒绝。最终修复后的 Windows x64 worker SHA-256：0b77d000db749285177b752915bbd67cfaee620624687f44bba53e9d5e1a7caf。
最终候选实测：ASR、VAD、语言识别与驻留脚本都使用 Qt 风格的斜杠绝对路径，17 项公开语音/模型/错误分支全部通过；关闭可选长音频分段的短语音仍输出正确英文（11.96s）。原生流式 Silero 9 次预览、Earshot 6 次，均返回含预期关键词的最终文本；Earshot 离线正确，错误权重明确失败。驻留 FILE/RAM 同结果、截断错误后重开、取消无结果均通过。静态导入 CTest 和长音频单元均通过。以上时间仅是这一轮 Windows 10 工作机实测。