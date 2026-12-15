# Soundnet Studio for Windows

**Run the ZIP build.** Extract the whole folder and launch `soundnet-studio.exe`. Drag `examples/three-voice-arrangement.v4.json` into the window. Click **播放** to play and **停止** to stop. Use **Home** to fit all nodes. This preview supports graph-only v4 and v6 JSON projects. Projects with embedded or referenced assets require the macOS app.

**使用 ZIP 版。** 解压整个目录，双击 `soundnet-studio.exe`，再把 `examples/three-voice-arrangement.v4.json` 拖入窗口。点击「播放」即可试听。按 **Home** 适配画布，按 **Ctrl+Shift+S** 另存工程。

To render an eight-second WAV without an audio device, open PowerShell in the extracted folder. 在解压后的程序目录打开 PowerShell，可离线导出 8 秒 WAV。

```powershell
.\soundnet-portable.exe --export ".\examples\three-voice-arrangement.v4.json" ".\arrangement.wav" 8
```

[Source and documentation / 源码和文档](https://github.com/santzhm186/Soundnet)

## Windows 开发与性能

Soundnet 3.0.0 / build 100 的 Windows 预览版包含 Win32 编辑器 `soundnet-studio.exe` 和命令行工具 `soundnet-portable.exe`。两者与 macOS App、AU 共用 SDK 2 的节点描述、图编译器和实时内核。Windows 使用静态节点目录，支持无素材工程。当前验证平台为 Windows 11 x64。

## 1. 构建和测试

安装 Visual Studio 2022 的「使用 C++ 的桌面开发」、Windows SDK 和 CMake 3.21 以上版本。PowerShell 脚本优先使用 PATH 中的 CMake，找不到时通过 `vswhere` 定位 VS 随附版本。安装 Python 3.8 或更高版本可启用注册表检查和两项 Python 测试。在仓库根目录执行以下命令。Windows PowerShell 5.1 用户可将 `pwsh` 换为 `powershell.exe`。

```powershell
pwsh -File scripts/build-windows.ps1 -NodeTests -Package
```

默认输出在 `build/windows/bin/RelWithDebInfo/`。`-Package` 使用 CPack 生成 ZIP，含两个程序、六个无素材示例、文档和许可。常规 MSVC 构建静态链接 C++ 运行库。解压后，将 `examples/three-voice-arrangement.v4.json` 拖进 Studio 即可试用。

| 选项 | 用途 |
| --- | --- |
| `-Test` | 运行基础测试，包括图编译、离线渲染、并发、工程读写、WASAPI 数据转换和隐藏窗口操作。 |
| `-NodeTests` | 包含基础测试，另加 44 个独立节点测试。Git Bash 的 `bash scripts/test-all.sh` 在 Windows 上执行这一组。 |
| `-SkipWasapi` | 只编辑和离线渲染，不编译设备输出层。 |
| `-SkipWindowsGui -SkipPortableTests` | 只构建命令行工具，仍会执行离线自检。 |
| `-BuildDirectory build/custom -Jobs 4` | 隔离构建目录并限制并行编译数。切换生成器或架构时使用新目录。 |
| `-Sanitize -Test` | 使用独立的 `build/portable-sanitize` 目录。需为所选 MSVC 工具集安装 x64 AddressSanitizer 组件。 |

也可在 PATH 中已有 CMake 的 VS 2022 环境中分步构建。多配置测试预设已指定 RelWithDebInfo，编译测试时保留断言。

```powershell
cmake --preset windows-portable -DSOUNDNET_BUILD_PORTABLE_NODE_TESTS=ON
cmake --build --preset windows-portable
ctest --preset windows-portable
```

节点的 `Node.hpp` 与独立的 `Tests.cpp` 可以声明 `// soundnet-platform: macos`。47 个模块中，依赖 CoreFoundation 和 Grand Central Dispatch 的 VST3 音源只在 macOS 注册。Windows 注册其余 46 个模块，其中含环境节点和隐藏样例。ACE-Step、YuE2 的外部进程测试不在 Windows 运行。变更节点发现声明后运行 `python scripts/generate-node-registry.py`，再重新构建。

## 2. 试用和导出

从仓库根目录启动 Studio 或运行命令行工具。含空格、中文或表情符号的文件名可以放在双引号中。

```powershell
$bin = ".\build\windows\bin\RelWithDebInfo"
$song = ".\examples\three-voice-arrangement.v4.json"
& "$bin\soundnet-studio.exe" $song
& "$bin\soundnet-portable.exe" --self-test
& "$bin\soundnet-portable.exe" --validate $song
& "$bin\soundnet-portable.exe" --export $song ".\build\三声部 编配.wav" 8
& "$bin\soundnet-portable.exe" --inspect-wav ".\build\三声部 编配.wav"
```

`--export 工程 输出文件 秒数 [采样率] [位深]` 默认沿用项目设定，时长大于 0.05 秒且不超过 120 秒。支持 8000 至 192000 Hz，16/24 位整数 PCM 或 32 位浮点。渲染时使用独立的运行实例。示例导出 8 秒得到 384000 帧、48 kHz、24 位立体声 WAV。命令行自检和自动化测试均无需音频设备。

| Studio 操作 | 方法 |
| --- | --- |
| 新建、打开、保存、另存为 | Ctrl+N、Ctrl+O、Ctrl+S、Ctrl+Shift+S。也可拖入单个本地 JSON 工程。 |
| 插入和编辑节点 | 按标题或节点 key 搜索，双击插入。选中节点后使用右侧参数区。 |
| 接线、断线 | 从输出拖到兼容输入，右键点击输入端口断开。 |
| 调整视野 | 在空白处拖动平移，用滚轮围绕指针缩放，按 Home 适配画布。 |
| 撤销、重做 | Ctrl+Z、Ctrl+Y。切换或关闭工程前会提示保存未提交的编辑。 |
| 试听 | 点击「播放」「停止」或「急停」。画布获得焦点时可用空格切换播放状态。 |

## 3. 工程读写

Windows 控制线程在读入无素材 v4/v6 工程时，将自定义节点名、分组、占位节点的未知参数等额外 JSON 字段保存在所属 `GraphSpec`、`GraphNode` 或 `GraphEdge` 的 `documentExtras` 中。编辑文档拥有这些数据，内核和音频线程不解析它们。写出 v6 时以当前图字段为准，保留其余字段。打开或另存成功后，`project.folder` 指向实际工程根。遇到未支持的素材、校验或写入失败时，保留当前文档和原工程文件，报告原因。SDK、节点包 ABI 和磁盘版本保持不变。

`platform/windows/ProjectStore.hpp` 在提交文档前校验 UTF-8、版本、参数、稳定端口和工程环境。保存时在同一目录独占创建临时文件，写完后通过 Win32 原子替换。路径检查拒绝目录穿越、保留设备名和备用数据流。带内嵌素材、外部引用、模型或生成历史的工程暂时无法打开。转移此类 macOS 工程时仍需将 JSON 与同名 `.assets` 目录一起携带。

## 4. 性能和设备

Studio 把实时图放在堆上，拖动节点时只更新绘制位置，松开后提交一次编辑。历史最多保留 32 次编辑，并按文档估算大小裁剪。大图不会在每次鼠标移动时重建 DSP。画布支持按显示器 DPI 调整。

`platform/audio/WasapiOutput.cpp` 在同一工作线程建立和释放 COM 与 WASAPI 对象。共享模式使用默认输出设备和系统混音采样率。事件到达时分块渲染交错 Float32 立体声，设备格式和声道转换由系统负责。设备中断由控制线程报告。使用 `--play-demo 5` 可手动播放 5 秒噪声，试听前请调低监听音量。自动测试不验证真实声卡、设备热拔插或多显示器切换。

下表列出 `platform/PerformanceBudget.hpp` 的工程预算。素材相关条目用于平台规划和独立解析器检查，Windows 工程暂不加载素材集合。

| 项目 | 预算 | 目的 |
| --- | ---: | --- |
| 节点 / 连线 | 4096 / 16384 | 防止画布编辑和图编译出现无界增长 |
| 工程清单 | 64 MiB | 防止打开 JSON 时一次性占满内存 |
| 单个导入文件 | 256 MiB | 保护导入任务和临时内存 |
| 解码音频 | 16M Float32 采样点 | 约束采样器的常驻 PCM 内存 |
| 单节点资源集合 | 512 MiB / 1024 条 | 防止生成历史无限膨胀 |
| 工程资源记录 | 8192 条 | 保护集合索引和保存时间 |
| 实时块 | 128 帧默认 | 平衡回调次数、延迟和 DSP 开销 |
| MIDI/触发事件 | 4096 条缓冲 | 溢出时释放状态并报告故障，不能静默丢音 |

内部处理统一使用 Float32。48 kHz 立体声每分钟约需 22 MiB PCM 内存。音频回调禁止动态分配、访问磁盘和等待后台任务。默认后台并发建议为逻辑核心数减一，范围为 1 至 8。

## 5. 当前限制

- Windows 暂无音频输入、设备选择、ASIO、动态节点包刷新、专用节点面板和本地模型生成流程。
- Windows 没有加载第三方 VST3 音源。`platform/plugins/PluginHost.hpp` 定义候选目录、稳定身份、状态容量和实时处理接口，独立测试覆盖候选去重和路径处理。设置 `SOUNDNET_VST3_PATH` 不会让 Studio 开始加载插件。
- macOS App、AU、节点包刷新与签名仍使用原有 macOS 脚本验证。Windows 测试只覆盖当前平台适用的代码。
