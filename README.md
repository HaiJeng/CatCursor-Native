# 猫猫光标 · CatCursor Native（极低占用 Windows 桌面宠物 / 原生光标版）

> Ultra-lightweight (~4 MB RAM, 0 MiB VRAM) native C++20 Win32 Windows desktop pet & animated cat cursor — zero .NET, zero WebView2, single portable executable.

一款极低占用的 **Windows 桌宠 / 猫猫光标（桌面宠物）**原生软件。参考开源项目 [SpaceX-Vision/CatCursor](https://github.com/SpaceX-Vision/CatCursor)（MIT License），使用 **纯原生 C++20 + Win32 API + 自研解析抗锯齿 2D 矢量光栅化引擎** 完全重写，**彻底移除了原版的 .NET 8 运行时、WPF 和 WebView2 (Chromium)  浏览器内核**。 

📦 **下载绿色版**：前往仓库右侧 **Releases** 页面下载最新 `Source code (zip)`，解压后双击 `CatCursor.exe` 即可运行（免安装、零外部依赖）。

---

## 核心优化效果

| 指标 | 原版 (C# WPF + WebView2) | 本原生重构版 (C++20 Win32) |
| --- | --- | --- |
| **内存占用 (Working Set)** | ~200–350 MB（含多进程 Chromium + .NET） | **~3.5–4.5 MB**（主进程）+ **~0.15 MB**（守护进程） |
| **独立显卡显存 (VRAM)** | ~80–180 MB（全屏透明合成 + Chromium GPU 进程） | **0 MiB**（纯 CPU 软件光栅化，不创建任何 D3D/Vulkan/OpenGL 上下文，`nvidia-smi` 无进程占用） |
| **窗口合成开销** | 4K 全屏透明大窗口（3840×2160） | 跟随移动的微型局部透明分层窗口（默认 240×240 DIP） |
| **C 盘文件写入** | ~100+ MB（`%LOCALAPPDATA%\CatCursor\WebView2`） | **0 字节**（所有配置、构建和运行均绿色便携保存在本目录） |
| **渲染帧耗时 (4K 150% DPI)** | 依赖 WebView2 合成 | **~1.8 ms/帧**，自动适配高刷显示器（静止打盹时自动降至 30 Hz 省电） |
| **安装包体积** | ~65 MB+（需安装 WebView2 运行时） | **~910 KB** 单文件绿色版（零外部依赖，双击即用） |

---

## 快速使用

1. 直接双击运行本目录下的 `CatCursor.exe`。
2. 任务栏右下角系统托盘会出现小猫图标：
   - **双击托盘图标**：暂停并恢复系统指针 / 恢复猫猫光标。
   - **右键托盘图标**：
     - 切换 **黑猫 / 橘猫 / 三花猫**（默认三花猫，3D 不对称橘黑花纹 + 白开脸 + 白袜子 + 三色尾巴；橘猫完整还原虎斑花纹）
     - 切换尺寸：**小 / 中 / 大**
     - 切换 **指针样式**：`绿色逗猫棒`（默认，贴纸画风弹性弯曲绿色钢丝逗猫棒，随鼠标移动方向动态弯曲回弹，长宽与系统原指针一致）/ `保留系统指针`
     - 切换 **帧率上限**：`自动高刷 (推荐)` / `60 FPS (低占用)` / `30 FPS (极省电)`
     - 开关 **全屏/游戏自动静默**（默认开启）：检测到独占全屏或无边框全屏游戏/视频时自动隐藏小猫、恢复系统原指针并临时卸载鼠标钩子（0% CPU），切回桌面或退出后自动恢复
     - 开关 **开机自启动**（默认关闭）：勾选后写入当前用户启动项 `HKCU\...\CurrentVersion\Run\CatCursor`（仅一条注册表值，不生成任何文件），取消勾选即删除；移动程序目录后需重新勾选一次
     - **暂停并恢复系统指针** / **退出**
3. 配置保存在同目录的 `preferences.txt` 中，**不向 C 盘写入任何文件**。

### 和小猫互动

| 操作 | 效果 |
| --- | --- |
| 移动鼠标 | 小猫追着绿色逗猫棒走，距离远时加速奔跑；停下后坐下、趴下并睡着（冒 Zzz） |
| 单击左键 / 右键 / 中键 | 小猫挥左爪 / 右爪 / 双爪拍击逗猫棒顶端（带打击特效） |
| 按住左键拖动 | 逗猫棒暂时隐藏，小猫伸爪推起 3D 旋转毛线球；松手后逗猫棒立刻恢复，毛线球惯性滚出并淡出 |
| 滚动鼠标滚轮 | 小猫蜷成团向前/向后翻滚 |
| 快速来回晃动鼠标 | 小猫转晕摔倒，头顶冒星星并转圈眼 |
| 轻柔来回抚摸鼠标 | 小猫开心呼噜转圈，冒小爱心 |
| 悬停托盘图标 | 实时显示近期帧率与最长帧耗时（`fps ... worstMs ...`） |

---

## 指针安全与恢复

- 程序仅临时替换当前会话的系统指针，**不修改 Windows 注册表**。
- 正常退出或暂停时会自动恢复系统指针；若主进程意外崩溃，极轻量的守护进程（`CatCursor.exe --guard`，仅 ~0.15 MB 内存、0% CPU）会立即自动恢复指针并退出。
- 如两个进程同时被强制结束，双击同目录的 `恢复系统指针.bat`，或运行：
  ```powershell
  .\CatCursor.exe --restore
  ```

---

## 本地重新构建与验证

全部构建与临时文件均限制在项目目录下的 `build\` 内，不写入系统临时目录（C 盘）：

```powershell
# 编译单文件原生版 CatCursor.exe（需要 Visual Studio MSVC 工具链）
powershell -ExecutionPolicy Bypass -File .\build.ps1

# 运行光标、托盘、守护退出与自测失败路径回归（不修改真实指针，会短暂创建自测窗口）
powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1

# 运行自测（验证透明层像素、鼠标穿透与各动作状态，输出到本目录 test.log）
.\CatCursor.exe --self-test

# 运行性能与内存基准测试（默认 4 秒，输出到本目录 bench.log）
.\CatCursor.exe --bench 4 0        # 可选帧率：0=自动，30 或 60；输出实际帧间隔到 bench.log
```

---

## 开源协议与致谢

- 架构与交互灵感源自 [SpaceX-Vision/CatCursor](https://github.com/SpaceX-Vision/CatCursor)（MIT License，详见 `LICENSE-upstream.txt`）。
- 本项目基于 [MIT License](LICENSE) 开源。
