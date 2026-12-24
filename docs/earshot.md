# Earshot 1.2.2 VAD 后端

## 原项目与实现

Handy 在 Cargo.lock 锁定 `earshot 1.2.2`。上游 [earshot](https://github.com/pykeio/earshot/tree/c400f15bd232dda30a297eec90235bd09066cab7) 是神经网络语音活动检测，不是音量或能量阈值判定。VoxKey 采用其默认 Rust std 分支语义的 C++17 移植：原 FFT 的蝶形和重组计算顺序、768 点 Hann 窗、前加重、对应 Mel 表、三层卷积、量化循环单元和 sigmoid。编译禁用 fast-math/FMA 重排，整数环绕与移位显式实现，避免有符号溢出的 C++ 未定义行为。纯 C++ 静态库 `voxearshot` 无需 Qt、Rust 应用框架、Rust 运行时、Python、ONNX Runtime 或额外系统 SDK。

来源为官方缓存中的 1.2.2、commit `c400f15bd232dda30a297eec90235bd09066cab7`；选择 MIT 许可，FFT 原作者 Jan Teske 的著作权一并保留。见 `earshot/LICENSE-MIT.txt`（安装为 `licenses/Earshot-MIT.txt`）。参考源 `earshot/reference/upstream/src` 保留官方算法，唯一移除其内置权重副本；`generate_tables.py` 能逐值还原官方 DSP 常数 `tables.inc`，不生成模型权重。

## 唯一模型文件

运行时从绝对 UTF-8 路径读取 `Data/models/earshot-v1.2.2.weights`，不在 exe 里重复内嵌，不访问系统缓存、不联网。原文件 39,940 B：

- SHA-256: `27d6a6640685ac694a359cf2d55cca3b10dd70417d15fab82c10bbb2fcafdd19`
- [固定官方权重文件](https://raw.githubusercontent.com/pykeio/earshot/c400f15bd232dda30a297eec90235bd09066cab7/src/weights.bin)
- 文件确切长度和 SHA 同时验证；缺失或损坏即报错，绝不改用能量阈值冒充。

安装只在目标 `Data/models` 中缺失该文件时从上述已验证源播种；存在文件保留。拒绝目录/文件符号链接、重定向 Data 路径。Windows 隔离安装测试已验证首次 SHA 完全匹配、已有测试文件不被换掉、Windows Junction 拒绝且外部目录未写入。归档不得带入开发参考编译器、二进制、原始录音或测试生成数据。

C++ 接口 `vox::earshot::Detector(absoluteUtf8Path)` 接受 16 kHz、单声道、每次严格 256 个浮点 PCM 采样（范围 [-1,1]）并输出 [0,1] 概率；实例各自保留循环状态、不能在多音频流间交叉使用，新音频流应 reset。引擎调用 `--vad-backend earshot --vad-model <绝对权重路径>` 后做时间片连续性、前后缓存和静音过滤；分段策略属引擎层，不是原 NN 的概率输出。Silero 和停用 VAD 仍各自可选。

## 实际逐帧验证

Windows 10 x64 (MSVC 19.44.35230，Release /fp:strict)，以本地缓存中的**未修改官方原版** Earshot 1.2.2（rustc 1.99.1，默认 std+alloc、不启用 libm 特性）独立编译为参考，且两边读取相同已许可 WAV 的相同 PCM16LE 帧。不播放音频，不开启任何麦克风。

| 已许可公开测试录音 | 完整帧（16ms） | 官方 ≥0.5 帧数 | 最大绝对概率差 | 平均差 | 阈值分歧 |
|---|---:|---:|---:|---:|---:|
| JFK（公共领域，whisper.cpp 官方示例） | 687 | 464 | 0 | 0 | 0 |
| 北京话（Caq / Wikimedia，CC BY-SA 4.0；节选和转码见 engine.md） | 1125 | 895 | 0 | 0 | 0 |
| 合计 | **1812** | **1359** | **0** | **0** | **0** |

结果以双方共同打印的 10 位十进制精度比较；只证明本次语料一致，不是对所有信号精度或识别准确性/速度的普遍保证。另有 CTest `vox-earshot-unit` 通过，覆盖状态重置、零值静音帧、无效 PCM、非本地模型路径与哈希不符的错误。引擎实测状态见主 engine.md。

`earshot/reference/scores.json` 保存官方参考概率和原录音 SHA、完整 PCM 帧 SHA，可用同一公开录音在其他编译器/平台对照，无须安装 Rust。它不含原始声音，也不进入运行包。只有与清单一致的 PCM 才作逐帧比较；不同转码不进行伪匹配。

```text
cmake -S earshot -B build-earshot -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-earshot --config Release
ctest --test-dir build-earshot -C Release --output-on-failure
python earshot/compare.py --cpp <vox-earshot-probe 可执行文件> --model Data/models/earshot-v1.2.2.weights --expected earshot/reference/scores.json <已许可且与清单同PCM的 WAV>
```

需要独立重验官方预测器时，可使用相同版本的 crates.io 官方源路径，通过 `rustc --edition=2024 --crate-name earshot --crate-type rlib --cfg 'feature="std"' --cfg 'feature="alloc"' -C opt-level=3 -C overflow-checks=no <官方 earshot-1.2.2/src/lib.rs> -o <构建目录>/libearshot.rlib`，然后 `rustc --edition=2024 -C opt-level=3 --extern earshot=<构建目录>/libearshot.rlib earshot/reference/probe.rs -o <构建目录>/reference-probe`。再把 compare.py 的 `--expected` 替换为 `--rust <参考可执行文件>`。参考库调用只用官方默认分支；编译测试不改变原缓存和用户模型。

Windows 7/8.1 真机未验收；纯 C++/基础标准库并不单独保证整个可执行文件的系统兼容性。Linux 实际逐帧结果应以对应的构建验收报告为准。当前不把真实麦克风/跨应用完整语音听写或其他系统版本标记为已验证。
