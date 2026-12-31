# AGENTS.md

## 项目结构与构建

- 仅支持 Windows 的 C++20 / Win32 程序，无包管理器、CMake 或 lint/format 配置。编译本身就是主要的静态检查；`.github/workflows/build.yml` 在 GitHub Actions 的 `windows-latest` 上运行安全回归、构建和自测并上传 EXE 工件，不自动发布 Release。`tests/cursor_safety_test.cpp` 是唯一的无框架回归测试，覆盖光标故障、托盘注册、守护退出、呈现失败、显示/配置边界和自测状态，没有测试过滤参数。
- `src/main.cpp` 是唯一编译单元，包含 `src/*.h`：`App` 负责窗口、托盘、鼠标钩子、守护进程和生命周期；`canvas2d.h` 是软件光栅器，`cat_controller.h`/`cat_clips.h` 负责动作状态与动画，`cat_rig.h` 负责猫的绘制，`laser.h` 负责系统光标。新增 `.cpp` 不会被自动编译。
- 在仓库根目录用 PowerShell 构建：

  ```powershell
  powershell -ExecutionPolicy Bypass -File .\build.ps1
  ```

  脚本通过 `vswhere` 找 MSVC `vcvars64.bat`，使用 `/MT` 静态 CRT；中间文件和 `TEMP`/`TMP` 都定向到被忽略的 `build\`，最终输出根目录 `CatCursor.exe`。该 exe 被 Git 跟踪，不要把意外重编译造成的二进制变化混入无关修改。
- 保持单文件绿色版、无新增运行时依赖、无 GPU/GDI+ 渲染的产品约束；性能敏感的绘制路径复用现有 scratch/缓存，不要为省事引入逐帧大分配。

## 验证

修改光标故障、托盘注册、守护退出或自测状态后，先运行回归测试（会编译 `tests/cursor_safety_test.cpp`，用 Win32 调用替身覆盖失败路径；不替换真实指针，但会短暂创建自测窗口）：

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1
```

构建后优先运行固定自测。它需要可交互的 Windows 桌面，不能在无桌面的 headless 环境完成；会创建测试窗口和全屏检测窗口，但不会真正替换系统光标。

```powershell
Remove-Item .\test.log -ErrorAction SilentlyContinue
$p = Start-Process -FilePath .\CatCursor.exe -ArgumentList '--self-test' -Wait -PassThru
Get-Content .\test.log
$p.ExitCode
```

- 这是 `/SUBSYSTEM:WINDOWS` 程序；需要可靠退出码时用 `Start-Process -Wait -PassThru`，不要依赖直接调用后的 `$LASTEXITCODE`。
- 必须同时确认退出码为 `0`、新 `test.log` 包含 `status=ok`；早期失败可能不写日志，所以先删除旧日志。`gdi_delta` 和 `user_delta` 只记录、不会导致自测失败；非零单次值不等于泄漏，应观察重复运行后是否持续增长。
- 不要用正常启动 GUI 代替冒烟测试：它是单实例程序，会安装全局鼠标钩子、启动 `--guard <pid>` 子进程并替换当前会话的系统光标。恢复入口是 `.\CatCursor.exe --restore`（内部调用 `SPI_SETCURSORS`）。
- `.\CatCursor.exe --bench 4 [0|30|60]` 使用真实等待定时器并输出根目录 `bench.log`，包含渲染耗时和实际帧间隔；没有通过阈值，数字需结合机器环境人工比较。追加 `--profile` 才有分段耗时，`.\build.ps1 -ProfileAllocations` 生成的仅分析构建才统计阶段堆分配；两者都有额外开销，不能与普通基准直接对比。它不是正常交互模式或静止降频的完整测量。
- 改外观后可生成图片人工检查：`--render-samples <目录>` 只生成固定的 15 张动作/姿态/毛色样本，未覆盖的动作需另行检查；`--render-cursors <PNG路径>` 生成光标弯曲矩阵，并写 `build\wand_bbox.txt`，其中 `CLIPPED!` 表示光标可能被裁切。后者要求 `build\` 已存在（先运行构建即可）。这些渲染命令不等于自动视觉回归。
- 排查行为问题时用 `--log` 启动：exe 同目录生成 `catcursor.log`（默认不建文件），每 10 秒一条 `sample` 快照加点击、性格动作、每分钟统计与存档结果，每行落盘，8 MB 后滚动为 `.old`。只记「最后一次输入距今」，不记录键值。

## 运行时约定

- 修改光标替换、退出、崩溃恢复或 `App` 清理逻辑时，必须保留守护进程、`Local\CatCursor.Active.<pid>` 事件和正常恢复路径；`--guard` 是内部参数，需要父进程 PID 和对应事件，不是手动运行的模式。光标恢复应沿用 `SPI_SETCURSORS`，不要用持久化的光标注册表修改替代它。
- `preferences.txt` 位于 exe 同目录且已被忽略，不是 `key=value` 格式：先毛色，再依次为尺寸、帧率、光标样式、全屏暂停。新增设置必须保持可选并追加在末尾，避免旧配置解析错位。
- 布局和动画使用按显示器 DPI 缩放的 DIP 坐标；不要把多显示器、不同 DPI 下的坐标简单替换成固定屏幕像素。开机自启动仅保存指向当前 exe 的 `HKCU\...\Run\CatCursor` 值。
