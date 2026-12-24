# 离线依赖来源

- miniaudio 0.11.22：从 [官方 GitHub](https://github.com/mackron/miniaudio/tree/0.11.22) 仅引入解码单头文件和 LICENSE，SHA-256 `9019743287e443c55e5737a7297f38e5e358561701d6db2d905afb114390c410`。本工程的编译单元关闭设备、生成和混音引擎，仅转换用户导入的 WAV、FLAC、MP3。
- OpenCC 1.1.9：[官方发行词典](https://github.com/BYVoid/OpenCC/tree/ver.1.1.9/data/dictionary)，许可证见 `opencc/LICENSE`。本应用的最长词匹配读取原始字典数据；不使用远程转换服务，不声称等同于所有 OpenCC 配置和 Cantonese 专用词典。
- Handy 模型目录取自本地只读 `my@3ea3af87`，对应 transcribe.cpp 0.6.0；版权与许可保留在 `docs/Handy-LICENSE.txt`。模型权重依据各自许可证，不由该 MIT 许可覆盖。
