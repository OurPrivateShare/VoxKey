# 模型推荐与退役模型提示

VoxKey 以原 Handy 的构建期目录为数据源，在 Qt/C++ 中直接计算，不加载前端运行时，不在线请求推荐。`src/catalog.json` 须是 schema 2 的完整对象。纯函数没有模型下载、数据库或硬件探测副作用。

## 规则和来源

* 本地 Handy `src/hooks/useModelCatalog.ts`、`src/lib/models/catalog.ts`、`useMachineTier.ts`、`src-tauri/src/catalog/mod.rs`：下载候选和推荐是两个概念，推荐仅来自精选 ASR 且能通过平面模型目录提供的权重。其余模型不是被禁止使用；辅助模型不能充当转写推荐。
* 评分来自 Handy `bun.lock` 锁定的 [@handy-computer/models 0.5.0](https://www.npmjs.com/package/@handy-computer/models/v/0.5.0)；[对应修订](https://github.com/handy-computer/models/tree/13e860924a8283d497e7aa472591f594bfcf777a)。根据选中语种的实测错误率、最差语种、流式能力及清单内的速度预算评分，不把精选或下载量当作推荐。无可测成绩只在能覆盖全部语种的候选中找回退项，并返回 `unbenchmarked`；不支持所选语种则不推荐。
* **三个标签不是三台机器上的个性化结果。** 原版本的综合/更准确依据固定加速基准，更快依据固定 CPU 预算；三者可能属于同一个模型。用户当前的 CPU/加速档位影响列表顺序和 30 秒输入的基准等待时间，不会改写综合标签。`voxRecommendations` 返回所有角色；界面如只显示一个，依次优先 best、fast、accurate。状态要区分 eligible / experimental / unsupported / unbenchmarked，未知不是满分。
* 不为不同平台伪造吞吐；`voxEstimatedWaitSeconds` 是基准换算，不能冒充此台机器刚跑出的耗时。非精选模型、未验证输入和未计时变体不应以榜单替代真实试用。
* `voxRetiredModels` 复核了 Handy `src-tauri/src/managers/model.rs::RETIRED_ONNX_MODELS` 与 `src/lib/models/retired.ts`，仅在显式给出的便携目录中按确切名称只读发现 11 类原 ONNX（12 个名称），匹配可替代的 repository；不删除、迁移、不扫描系统其他位置，拒绝符号链接项。`previousRevisions` 中的旧 GGUF 仓库版本不是这一 ONNX 退役过滤器的一部分。

## 回归

`reference_cases.json` 是使用上述锁定 npm 源包、当前清单及 `reference_cases.mjs` 实际生成的对照，涵盖 277 个单语/多语/区域别名/未支持/英语预设与重复语种场景。在 Windows 10 x64、Qt 5.15.2、MSVC 14.44 上，两档位的 **全部三类标签和状态**均与参考实现一致，硬件榜单和退役模型浅层检测也有独立断言。未把个别模型的一次实测冒充总体识别质量。新目录引入后应重新生成对照。

```sh
cmake -S recommend -B recommend/.build -DCMAKE_PREFIX_PATH=<Qt5路径>
cmake --build recommend/.build --config Release
ctest --test-dir recommend/.build -C Release --output-on-failure
```

只在开发时可选重新生成对照。先向独立开发目录取固定 npm 源包，校验其 SHA-512 Base64：`AOlaCK6OSfDt3BegtP5dDRD8AjLDhRklpd2CRWwb1Io+83sb1KlwMWa7Nsw6AIm6aviytGdfwVjNLhjoIDu0rw==`，不运行安装脚本，再运行 `node recommend/reference_cases.mjs <解包后package> src/catalog.json recommend/reference_cases.json`。程序和便携包不需要 Node/npm。

## 许可声明

推荐规则参考 @handy-computer/models 0.5.0，由 Handy Computer 发布，包清单标明 MIT；该固定 npm 包及对应 git 树没有单独的 LICENSE 文件。另见 [MIT 许可正文](LICENSE-MIT.txt)。Handy 名称映射来源另保留 [Handy MIT 原文](LICENSE-Handy.txt)。未将 npm JavaScript 或 npm 运行时装入程序。
