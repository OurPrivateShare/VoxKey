# 可选本地音频解码器

VoxKeyMedia 是 **FFmpeg 7.1.6 本地音频专用构建**。它是独立可替换的命令行程序，不与 VoxKey 链接。仅启用文件/管道协议；无网络、图形播放、设备录制、视频编码器、自动发现外部依赖、GPL、nonfree 或 version3 组件。仅对程序明确支持的容器解码音轨，并将单声道 16kHz 16-bit PCM 写至 stdout；调用者需继续限制输入为普通本地文件及协议/容器白名单。库存变体因解析音频容器等必要的内部依赖，仍以实际 `-buildconf`、协议和编解码器清单为准。

- 上游发行与签名：https://ffmpeg.org/download.html ，源码 https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz ；官方发布键 `FCF986EA15E6E293A5644F10B4322F04D67658D8`；归档 SHA-256 `d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f`。
- 许可：[FFmpeg licensing](https://ffmpeg.org/legal.html)。本构建禁用 GPL/nonfree。随包提供 LGPL-2.1 许可、实际构建对应完整源代码、发布签名、校验脚本、构建参数；保留原始名称和所有源文件中的署名。单独发布二进制时须继续提供对应材料。FFmpeg 的贡献者保留各自权利；音频专利等问题因地区/用途而异。
- 从此目录执行：`python fetch_source.py [gpg程序]`。验证签名后在受控 POSIX shell 执行 `bash build-native.sh`。Windows 例使用 x86_64 MinGW GCC 与 Git Bash，若没有 MSYS GNU Make，可选执行 `python fetch_make.py` 校验官方软件包后，Git Bash 内使用 `PATH=/usr/bin:/c/Code/MinGW/bin:$PATH MAKE="$PWD/.work/make.exe" JOBS=2 bash build-native.sh`（不安装）；Linux 使用原生 GCC 和 GNU make；未在目标平台运行不能据此称其兼容。构建产物在 `bundle/media/` 和 `bundle/licenses/`。
- 测试诊断 `qt_probe.cpp` 直接调用 VoxKey 的 `src/mediafallback.cpp`，不调用麦克风或音频播放，不修改输入。使用 Caq 的[公开“北京话”语音](https://commons.wikimedia.org/wiki/File:Zh-%E5%8C%97%E4%BA%AC%E8%AF%9D-part_0.ogg)，CC BY-SA 4.0；开发测试对其中 18 秒做格式转换，录音不随包发布。`verify_fixture_tool.py` 通过官方 PyPI wheel 逐字节校验已有开发转换器。该第三方测试工具**不得被打入便携包**；开发样本、临时对象和系统密钥库均不参与分发。
