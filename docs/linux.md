# Linux 原生便携版

目标为 **x86_64 的 Debian 12 / Ubuntu 24.04 级桌面系统**。不是 AppImage、网页封装或安装器。将 tar.xz 解包到**可写目录**，保留所有子目录并运行顶层 `./VoxKey`。移动整个目录时先退出所有实例；不需要 root。首次打开没有听写模型是预期行为：从模型页选择/下载或者导入兼容模型。包内已有 Silero VAD 和 Earshot 两种已许可的语音活动检测资源，只用于判断何时有人说话，不能独立识别文字。

## 随包内容

- Qt 5 Widgets 及 QSQLITE、XCB/Wayland、音频、多媒体插件；GStreamer 的 WAV/MP3/FLAC 回放组件；私有目录内的 `gst-plugin-scanner`。
- 独立原生 `VoxKeyEngine` 使用 transcribe.cpp 0.6.0。CPU 构建关闭 native、AVX、AVX2、AVX-512、FMA、F16C、BMI2、SSE4.2；这描述的是**构建配置**，不代表在所有老 CPU 型号上实测过。不内置识别权重或任何用户录音。
- `media/VoxKeyMedia` 是从已认证的 Debian FFmpeg 5.1.9 源码单独构建的小型 LGPL 2.1+ 解码工具。不含 GPL/nonfree 组件，禁用网络，仅编入 file/pipe 协议、音频解码与 PCM 输出，不依赖系统 FFmpeg。相应源码、Debian 补丁和构建参数位于 `sources/FFmpeg/`。
- `libexec/xdotool` 仅用于兼容的 X11 直接文字输入。不在 Wayland 下绕开输入隔离。
- 图形驱动、Linux 动态加载器、glibc、libstdc++ 等保留为系统组件，避免让私有驱动加载不相容的用户态库。精确清单见 `system-libraries.txt`。需要桌面显示、字体、设备和相应桌面权限才能做实机听写；不会安装/替换驱动或系统语音服务。
- `SHA256SUMS` 可在首次启动前用 `sha256sum -c SHA256SUMS` 校验。程序建库后会在 `Data/` 内新增文件。在 `licenses/` 查阅各库条款、精确 Debian 包版本、补丁源码链接和替换说明。此包未公开发布。

## 构建与打包

开发依赖：C++17、CMake、Ninja、Qt5 Core/Gui/Widgets/Sql/Network/Multimedia/Concurrent，Linux X11 开发头、QSQLITE、binutils、patchelf、Python 3.9+、xdotool、Qt Wayland/音频插件与 GStreamer base/good 插件。**用户运行已经打好的包不需要开发组件。** 在项目源码树执行：

```sh
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux -j4
ctest --test-dir build-linux --output-on-failure
QT_QPA_PLATFORM=offscreen build-linux/bin/vox_ui_smoke --capture
cmake --install build-linux --prefix "$PWD/stage-linux"
# media-src 内为已核实的 Debian FFmpeg .dsc、orig.tar.xz、debian.tar.xz
dpkg-source -x media-src/ffmpeg_5.1.9-0+deb12u1.dsc ffmpeg-source
sh tools/build_media_linux.sh ffmpeg-source .media-build
python3 tools/package_linux.py --install stage-linux --source . \
  --ui-evidence build-linux/bin/ui-evidence \
  --media-program .media-build/VoxKeyMedia --media-sources media-src \
  --output VoxKey-linux-x86_64 --tar VoxKey-linux-x86_64.tar.xz
```

离线构建可事先准备并校验 `engine/CMakeLists.txt` 钉住的 transcribe-cpp-sys crate，传 `-DVOXKEY_TRANSCRIBE_SOURCE=/absolute/unpacked/source`。Linux 打包脚本也可对已提取的 Debian 根使用 `--sysroot` 和 `--archives`（对应已认证的二进制 .deb 集合）。

在可创建本地套接字的开发机上，用 `-DVOXKEY_X11_INTEGRATION=ON` 启用额外测试。它自行启动私有 Xvfb 并核实进程归属，不会操作已有 DISPLAY。包内校验可运行 `python3 tools/test_linux_package.py dist/解包目录 --work 新空目录`；提供 `--fixtures` 才会用指定的公开现成语音跑离线识别。无麦克风环境仍可进行文件转录。纯 Wayland 的全局快捷键可在桌面设置里绑定应用命令；不能直接跨程序输入时，请显式复制后手动粘贴。可选的输出静音依赖系统的 `pactl` 与兼容服务，缺失时提示不可用，不自动安装或修改系统。

如需另存所链接动态库的精确 Debian 对应源码，在启用对应签名 `deb-src`（精确版本若离开活动镜像，请使用 Debian Snapshot）的开发环境执行 `python3 tools/fetch_linux_sources.py <便携目录>/licenses/debian/sources.tsv --out 新目录`。脚本只下载 source package，不安装系统软件。对外重新发布前，应保留适用许可并安排所要求的对应源码交付；VoxKeyMedia 的源码已直接随包提供。
