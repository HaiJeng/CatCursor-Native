# 猫猫光标 · CatCursor Native（极低占用 Windows 桌面宠物 / 原生光标版）

[![build](https://github.com/HaiJeng/CatCursor-Native/actions/workflows/build.yml/badge.svg)](https://github.com/HaiJeng/CatCursor-Native/actions/workflows/build.yml)

> Native C++20 Win32 desktop pet & animated cat cursor with CPU rendering — zero .NET, zero WebView2, single portable executable.

一款极低占用的 **Windows 桌宠 / 猫猫光标（桌面宠物）**原生软件。参考开源项目 [SpaceX-Vision/CatCursor](https://github.com/SpaceX-Vision/CatCursor)（MIT License），使用 **纯原生 C++20 + Win32 API + 自研解析抗锯齿 2D 矢量光栅化引擎** 完全重写，**彻底移除了原版的 .NET 8 运行时、WPF 和 WebView2 (Chromium)  浏览器内核**。 

📦 **下载绿色版**：前往仓库右侧 **Releases** 页面下载最新 `Source code (zip)`，解压后双击 `CatCursor.exe` 即可运行（免安装、零外部依赖）。

---

## 核心优化效果

| 指标 | 原版 (C# WPF + WebView2) | 本原生重构版 (C++20 Win32) |
| --- | --- | --- |
| **内存占用** | 原版数据未在本机复测 | 2026-12-26 的 30 秒采样：主进程工作集约 **7.2–12.7 MB**，守护进程约 **3.0–9.5 MB**；会随 DPI、动作和资源回收变化 |
| **图形实现** | 依赖 WebView2 / 系统合成 | CPU 矢量光栅化，不创建应用自己的 D3D/Vulkan/OpenGL 上下文；DWM 的系统合成开销另计 |
| **窗口合成开销** | 4K 全屏透明大窗口（3840×2160） | 跟随移动的局部透明分层窗口（默认 78 DIP，尺寸可调） |
| **配置与构建位置** | `%LOCALAPPDATA%` 等浏览器数据 | 配置保存在 EXE 同目录，构建临时文件定向到 `build\`；Windows 自身的缓存、错误报告等系统写入另行统计 |
| **帧耗时** | 依赖 WebView2 合成 | 2026-12-26 同机交替 3 组 8 秒、120 Hz 自动档基准：平均渲染约 **3.01 ms**、p95 约 **4.27 ms**（优化前同机约 3.31 / 4.55 ms）；不是所有硬件上的固定值 |
| **EXE 体积** | ~65 MB+（需安装 WebView2 运行时） | 当前构建约 **938 KB**，单文件、无额外运行时 DLL |

上述本进程数据来自 Windows 11 26300、Ryzen 7 8845H、200% DPI、3072×1920、120 Hz；原始采样见验收报告引用的 `build/p2-07-measure/`。采样仅持续 30 秒，不代表长期稳定或所有场景。

---

## 快速使用

1. 直接双击运行本目录下的 `CatCursor.exe`。
2. 任务栏右下角系统托盘会出现小猫图标：
   - **双击托盘图标**：暂停并恢复系统指针 / 恢复猫猫光标。
   - **右键托盘图标**：
     - 切换 **黑猫 / 橘猫 / 三花猫**（默认三花猫，带立体明暗的二维矢量不对称橘黑花纹 + 白开脸 + 白袜子 + 三色尾巴；橘猫完整还原虎斑花纹）
     - 切换尺寸：**小 / 中 / 大**
     - 切换 **指针样式**：`绿色逗猫棒`（默认，贴纸画风弹性弯曲绿色钢丝逗猫棒，随鼠标移动方向动态弯曲回弹，长宽与系统原指针一致）/ `保留系统指针`
     - 切换 **帧率上限**：`自动高刷 (推荐)` / `60 FPS (低占用)` / `30 FPS (极省电)`；自动档熟睡时会降到 15 Hz 省电，鼠标移动会立即恢复高刷，手动 60/30 档不受影响
     - 开关 **全屏/游戏自动静默**（默认开启）：检测到独占全屏或无边框全屏游戏/视频时自动隐藏小猫、恢复系统原指针并临时卸载鼠标钩子；仍每 500 ms 检查一次全屏状态，切回桌面或退出后自动恢复
     - 开关 **开机自启动**（默认关闭）：勾选后写入当前用户启动项 `HKCU\...\CurrentVersion\Run\CatCursor`（仅一条注册表值，不生成任何文件），取消勾选即删除；移动程序目录后需重新勾选一次
     - **暂停并恢复系统指针** / **退出**
3. 配置保存在 EXE 同目录的 `preferences.txt` 中；目录不可写时保存会失败，程序不会改写其他位置的配置。

### 和小猫互动

| 操作 | 效果 |
| --- | --- |
| 移动鼠标 | 小猫追着绿色逗猫棒走，距离远时加速奔跑；停下后坐下、趴下并睡着（冒 Zzz） |
| 单击左键 / 右键 / 中键 | 小猫挥左爪 / 右爪 / 双爪拍击逗猫棒顶端（带打击特效） |
| 按住左键拖动 | 逗猫棒暂时隐藏，小猫伸爪推起带立体明暗的旋转毛线球；松手后逗猫棒恢复，毛线球惯性滚出并淡出 |
| 滚动鼠标滚轮 | 小猫蜷成团向前/向后翻滚 |
| 快速来回晃动鼠标 | 小猫转晕摔倒，头顶冒星星并转圈眼 |
| 轻柔来回抚摸鼠标 | 小猫开心呼噜转圈，冒小爱心 |
| 悬停托盘图标 | 实时显示近期帧率与最长帧耗时（`fps ... worstMs ...`） |

---

## 指针安全与恢复

- 程序使用 `SetSystemCursor` 临时替换当前会话的系统指针，退出或恢复时通过 `SPI_SETCURSORS` 还原，不持久保存光标方案；开机自启是另一个会写入 `HKCU\...\Run` 的可选设置。
- 正常退出或暂停时会尝试恢复系统指针；若主进程意外崩溃，守护进程会等待主进程退出并按活动事件尝试恢复，随后退出。恢复 API 也可能失败，因此仍需保留下面的手动恢复方法。
- 如两个进程同时被强制结束，双击同目录的 `恢复系统指针.bat`，或运行：
  ```powershell
  .\CatCursor.exe --restore
  ```

---

## 下载构建产物与本地验证

推送到 `main`、提交 PR 或手动运行 GitHub Actions 的 **build** 工作流后，可在对应运行页面的 **Artifacts** 下载 `CatCursor-windows-x64`。其中包含构建的 `CatCursor.exe` 和自测日志；工件保留 14 天，不等同于正式 Release，也没有代码签名。

本地构建脚本将编译中间文件及 `TEMP`/`TMP` 定向到项目目录下的 `build\`：

```powershell
# 编译单文件原生版 CatCursor.exe（需要 Visual Studio MSVC 工具链）
powershell -ExecutionPolicy Bypass -File .\build.ps1

# 运行光标、托盘、守护退出与自测失败路径回归（不修改真实指针，会短暂创建自测窗口）
powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1

# 运行自测（验证透明层像素、鼠标穿透与各动作状态，输出到本目录 test.log）
.\CatCursor.exe --self-test

# 运行性能与内存基准测试（默认 4 秒，输出到本目录 bench.log）
.\CatCursor.exe --bench 4 0                 # 可选帧率：0=自动，30 或 60；输出实际帧间隔到 bench.log
.\CatCursor.exe --bench 8 0 --profile       # 额外输出各绘制阶段耗时；有采样开销
powershell -ExecutionPolicy Bypass -File .\build.ps1 -ProfileAllocations
# 仅分析构建：替换全局 new，统计阶段堆分配次数；普通构建和 CI 不含该开销
```

---

## 开源协议与致谢

- 架构与交互灵感源自 [SpaceX-Vision/CatCursor](https://github.com/SpaceX-Vision/CatCursor)（MIT License，详见 `LICENSE-upstream.txt`）。
- 本项目基于 [MIT License](LICENSE) 开源。
