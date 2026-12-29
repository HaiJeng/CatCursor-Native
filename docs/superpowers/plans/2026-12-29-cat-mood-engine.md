# 猫猫光标 · 情绪引擎与统计可视化 实现计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 让猫在无人操作时按「精力/困倦/好奇/黏人」四个慢变量自己选择动作，不再一待机就趴下睡着，并把情绪状态与 24 小时活跃度画进托盘右键菜单。

**Architecture:** 新增 `src/cat_mood.h`，内含纯数学的 `MoodEngine`（1 Hz 更新变量、每秒一次加权随机选动作、自带冷却）与 `MoodStats`（24 个小时桶 EWMA + 闲置 EWMA + 今日活跃秒数，可序列化）。`CatController` 只新增一个公开入口 `requestIdleAction()`，并删除现有的写死计时触发；`App` 负责喂输入、把选出的 `ClipId` 交给控制器、读写 `mood_stats.txt`；`tray_menu.h` 新增两种自绘行（情绪条、活跃度柱状图）放进新的「状态」子菜单。

**Tech Stack:** C++20 / Win32 / 现有软件光栅器 `Canvas2D` / 无新增依赖、无新编译单元

**Spec:** 本计划即设计文档（本轮对话已逐条确认：情绪变量与速率、10 个候选动作与权重、睡觉闸门、冷却、三档预设、24 小时统计与菜单版式）

## Global Constraints

- 单编译单元：新头文件只能被 `src/main.cpp`（经 `cat_controller.h` / `tray_menu.h`）包含，不得新增 `.cpp`。
- 零新增运行时依赖、零 GPU/GDI+ 渲染、保持单文件绿色版：情绪条与柱状图必须用 `Canvas2D` 绘制。
- `preferences.txt` 是行序格式且无 key：新设置只能**追加到最后一行**，旧文件缺行时用默认值。
- `mood_stats.txt` 为新增便携文件，必须加入 `.gitignore`；纯本地，不联网。
- 保留既有优先级：拖拽、抓毛线球、拍打（`Paw*`）、被吓 `wakeUp`、全屏静默、暂停、光标速度驱动的 `Walk`/`Run` 全部优先于情绪引擎。
- 情绪引擎只在 `funAnimations == true` 时运行；`funAnimations == false` 等价于整机行为与今天完全一致。
- 1 Hz 结算，不做逐帧情绪计算；绘制路径复用现有 scratch，禁止逐帧大分配。
- 提交信息中文 `<类型>(<scope>): <描述>`。

## Review Focus

- **`funAnimations` 关闭时行为不变**：用户关掉彩蛋动画后，猫必须回到今天「Idle→Sit→LieDown→Sleep，鼠标动才醒」的表现，不能因为引擎仍在跑而多出动作。
- **睡着后只能被鼠标唤醒**：引擎不得在 `Sleep` 里自己切出动作，否则会出现「睡着了自己爬起来又睡」的抖动。
- **`mood_stats.txt` 损坏或不存在**：必须静默按全 0 起步，不能弹窗、不能阻止启动。
- **一次动作播放中不能被再次切走**：`requestIdleAction()` 必须拒绝非 `Idle`/`Sit` 的当前状态，否则 `GroomPaw` 这类一次性动作会被打断成闪烁。
- **`preferences.txt` 旧文件（14 行）**：第 15 行性格档位缺失时必须默认「普通」，且写回后前 14 行逐字节不变。

---

### Task 1: `MoodEngine` 变量与更新

**Files:**
- Create: `src/cat_mood.h`
- Test: `tests/cursor_safety_test.cpp`（在 `main()` 的调用列表里新增用例）

**Interfaces:**
- Produces:
  - `enum class cat::MoodPreset : int { Lazy = 1, Normal = 2, Lively = 3 };`
  - `struct cat::MoodInputs { double cursorSpeedDipPerSec = 0.0; double idleSeconds = 0.0; double catDistDip = 1e9; double hourActivity = 0.0; double idleEwmaSeconds = 0.0; int localHour = 12; bool yarnGrabbed = false; };`
  - `struct cat::MoodState { double energy = 0.6; double sleepiness = 0.2; double curiosity = 0.5; double affection = 0.5; };`
  - `class cat::MoodEngine { public: void setPreset(MoodPreset p); MoodPreset preset() const; const MoodState& state() const; void tick(const MoodInputs& in, double dtSeconds); };`

- [ ] **Step 1: 写失败测试**

在 `tests/cursor_safety_test.cpp` 顶部（`#include "../src/main.cpp"` 之后）新增：

```cpp
void testMoodVariablesStayInRange() {
    const char* name = "mood-variables-range";
    cat::MoodEngine m;
    cat::MoodInputs in;
    in.cursorSpeedDipPerSec = 4000.0; // 极端活跃
    in.localHour = 3;
    for (int i = 0; i < 600; ++i) m.tick(in, 1.0);
    CHECK(name, m.state().energy >= 0.0 && m.state().energy <= 1.0);
    CHECK(name, m.state().sleepiness >= 0.0 && m.state().sleepiness <= 1.0);
    CHECK(name, m.state().curiosity >= 0.0 && m.state().curiosity <= 1.0);
    CHECK(name, m.state().affection >= 0.0 && m.state().affection <= 1.0);

    cat::MoodInputs idle;
    idle.idleSeconds = 3600.0;
    idle.localHour = 3;
    for (int i = 0; i < 600; ++i) m.tick(idle, 1.0);
    CHECK(name, m.state().sleepiness <= 1.0 && m.state().sleepiness >= 0.0);
    CHECK(name, m.state().energy >= 0.0);
}

void testMoodLivelyPresetStartsMoreEnergetic() {
    const char* name = "mood-preset-initial-energy";
    cat::MoodEngine lazy, lively;
    lazy.setPreset(cat::MoodPreset::Lazy);
    lively.setPreset(cat::MoodPreset::Lively);
    CHECK(name, lazy.state().energy < lively.state().energy);
    CHECK(name, lazy.state().energy == 0.35);
    CHECK(name, lively.state().energy == 0.80);
}
```

在 `main()` 里加 `testMoodVariablesStayInRange();` 与 `testMoodLivelyPresetStartsMoreEnergetic();`。

- [ ] **Step 2: 运行测试确认失败**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`
Expected: FAIL，编译报错 `cat::MoodEngine` 未定义

- [ ] **Step 3: 实现 `src/cat_mood.h` 的变量与 tick**

每秒速率（`dtSeconds` 为倍率，`tick` 内一律 `clamp01`）：

- `energy`：光标速度 `> 60` DIP/s 时 `+0.012`，否则 `-0.008`；`localHour` 在 23–6 时额外 `-0.006`
- `sleepiness`：`idleSeconds > 5` 时 `+0.006`，否则 `-0.020`；夜间额外 `+0.010`；`yarnGrabbed` 时 `-0.050`
- `curiosity`：光标速度 `> 200` 时 `+0.010`，否则 `-0.006`
- `affection`：`catDistDip < 220` 时 `+0.020`，否则 `-0.004`
- 三档预设只改 `energy` 初值：0.35 / 0.60 / 0.80（`sleepiness/curiosity/affection` 初值不变）
- `setPreset()` 同时把 `energy` 重置到该档初值

- [ ] **Step 4: 运行测试确认通过**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`
Expected: `cursor safety tests: all passed`

- [ ] **Step 5: 提交**

```bash
git add src/cat_mood.h tests/cursor_safety_test.cpp
git commit -m "feat(mood): 添加情绪变量与每秒更新"
```

---

### Task 2: 动作打分、冷却与选择

**Files:**
- Modify: `src/cat_mood.h`
- Test: `tests/cursor_safety_test.cpp`

**Interfaces:**
- Consumes: Task 1 的 `MoodEngine` / `MoodState` / `MoodPreset`
- Produces:
  - `cat::ClipId cat::MoodEngine::decide(double nowSeconds, uint32_t& rngState);` 返回 `ClipId::Count` 表示「本次不切动作」
  - `static double cat::MoodEngine::weightFor(cat::ClipId id, const MoodState& s, MoodPreset p);`（纯函数，便于单测）

- [ ] **Step 1: 写失败测试**

```cpp
void testMoodNeverSleepsWhenAlert() {
    const char* name = "mood-no-sleep-when-alert";
    cat::MoodEngine m;
    cat::MoodInputs in;
    in.idleSeconds = 3600.0;
    for (int i = 0; i < 400; ++i) m.tick(in, 1.0); // sleepiness 拉满
    cat::MoodEngine::forceStateForTest(m, 0.90, 1.0, 0.5, 0.5); // energy 高
    uint32_t rng = 12345;
    for (int i = 0; i < 200; ++i) {
        CHECK(name, m.decide(1000.0 + i * 30.0, rng) != cat::ClipId::LieDown);
    }
}

void testMoodSleepsWhenTiredAndDrained() {
    const char* name = "mood-sleep-when-tired";
    cat::MoodEngine m;
    cat::MoodEngine::forceStateForTest(m, 0.10, 0.95, 0.5, 0.5);
    uint32_t rng = 1;
    CHECK(name, m.decide(500.0, rng) == cat::ClipId::LieDown);
}

void testMoodCooldownBlocksRepeat() {
    const char* name = "mood-cooldown-blocks-repeat";
    cat::MoodEngine m;
    cat::MoodEngine::forceStateForTest(m, 0.9, 0.1, 1.0, 0.5);
    uint32_t rng = 7;
    cat::ClipId first = m.decide(100.0, rng);
    CHECK(name, first != cat::ClipId::Count);
    int repeats = 0;
    for (int i = 0; i < 10; ++i) {
        if (m.decide(100.5 + i * 0.2, rng) == first) ++repeats; // 全局间隔 6s 内不该再出动作
    }
    CHECK(name, repeats == 0);
}

void testMoodLivelyActsSoonerThanLazy() {
    const char* name = "mood-preset-action-gap";
    cat::MoodEngine lazy, lively;
    lazy.setPreset(cat::MoodPreset::Lazy);
    lively.setPreset(cat::MoodPreset::Lively);
    CHECK(name, lively.minActionGapSeconds() < lazy.minActionGapSeconds());
    CHECK(name, lively.minActionGapSeconds() > 0.0);
}
```

- [ ] **Step 2: 运行测试确认失败**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`
Expected: FAIL，`decide` / `forceStateForTest` / `minActionGapSeconds` 未定义

- [ ] **Step 3: 实现打分与选择**

候选与基准权重、修饰、门槛严格照设计表：

| ClipId | 基准 | 修饰 | 门槛 |
|---|---|---|---|
| `GroomPaw` | 20 | `×(0.4 + sleepiness)` | — |
| `HeadShake` | 15 | `×(0.4 + curiosity)` | — |
| `BigStretch` | 12 | `×(1.6 − energy)` | — |
| `Sit` | 14 | `×(1.6 − energy)` | — |
| `Roll` | 10 | `×curiosity` | `energy > 0.35` |
| `TailChase` | 10 | `×curiosity × energy` | `energy > 0.45` |
| `PounceWiggle` | 8 | `×energy²` | `energy > 0.55` |
| `Meow` | 6 | `×affection²` | — |
| `Purr360` | 5 | `×affection × energy` | `energy > 0.5` |
| `LieDown` | 4 | `×sleepiness³` | `sleepiness > sleepThreshold − 0.25` 且 `energy < 0.70` |

- 修饰结果小于 0 时按 0（权重为 0 即不参与）
- `sleepThreshold`：Lazy 0.55 / Normal 0.80 / Lively 0.90
- **强制睡觉**：`sleepiness > sleepThreshold && energy < 0.35` 时 `decide()` 直接返回 `ClipId::LieDown`（不受随机与全局间隔约束）
- 单动作冷却：`GroomPaw`/`TailChase`/`Purr360` 25 秒、`LieDown` 60 秒、其余 10 秒
- 全局间隔：`minActionGapSeconds() = 6.0 / max(energy, 0.2) × presetGapScale`，`presetGapScale` = 2.0 / 1.0 / 0.6
- 随机：`rngState` 走 xorshift32，按累计权重选取；无候选时返回 `ClipId::Count`
- `forceStateForTest(MoodEngine&, double energy, double sleepiness, double curiosity, double affection)`：测试辅助，直接写 `MoodState`

- [ ] **Step 4: 运行测试确认通过**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`
Expected: `cursor safety tests: all passed`

- [ ] **Step 5: 提交**

```bash
git add src/cat_mood.h tests/cursor_safety_test.cpp
git commit -m "feat(mood): 加权随机选动作与冷却"
```

---

### Task 3: 控制器公开入口，删除写死计时

**Files:**
- Modify: `src/cat_controller.h:608-614`（删除 `nextIdlePlayMs_` / `nextBigStretchMs_` 两条分支）、`:557` 附近（删除 `XA_ = 1.95`）、`:2127`（删除两个计时成员）
- Test: `tests/cursor_safety_test.cpp`

**Interfaces:**
- Produces: `bool cat::CatController::requestIdleAction(cat::ClipId next, double blend);` —— 仅当当前 clip 是 `Idle` 或 `Sit` 且 `next != ClipId::Count` 时执行 `switchState(next, blend)`，并把 `nA_ = ClipId::Idle`、`WA_ = 0.0`、`XA_ = 0.0`、`Sq_ = {RA_.x, RA_.y}`、`FA_ = 0.0` 重置后返回 true；否则返回 false

- [ ] **Step 1: 写失败测试**

```cpp
void testControllerRejectsIdleActionWhileBusy() {
    const char* name = "idle-action-requires-idle-clip";
    AppFixture f;
    CHECK(name, !f.app.ctrl->requestIdleAction(cat::ClipId::GroomPaw, 0.22)); // 初始 Idle 之外的 busy 状态
    CHECK(name, !f.app.ctrl->requestIdleAction(cat::ClipId::Count, 0.22));
}
```

> 执行者注意：`AppFixture` 创建后控制器停在 `ClipId::Idle`。若断言 1 因此成立，改为先播放一次 `GroomPaw`（`requestIdleAction` 成功一次）后立刻再请求第二个动作，断言第二次返回 false，从而验证「一次性动作播放中不接受新动作」。

- [ ] **Step 2: 运行测试确认失败**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`
Expected: FAIL，`requestIdleAction` 未定义

- [ ] **Step 3: 实现入口并删除写死计时**

- 在 `CatController` 的 public 区加 `requestIdleAction()`（直接调用私有 `switchState`）
- 删除 `Sit` 分支里的 `funAnims_ && !edgePerch_ && XA_ > 1.45 && lV_ >= nextIdlePlayMs_` 触发（含 `idlePlayToggle_`）与 `XA_ > 2.2 → LieDown` 触发
- 删除 `Wake` 分支里的 `nextBigStretchMs_` / `BigStretch` 触发
- 删除成员 `nextIdlePlayMs_`、`nextBigStretchMs_`、`idlePlayToggle_`（确认无其它引用）
- 不再预置 `XA_ = 1.95`

- [ ] **Step 4: 运行测试与构建**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`，再 `powershell -ExecutionPolicy Bypass -File .\build.ps1`
Expected: `cursor safety tests: all passed`；`Built successfully: ... CatCursor.exe`

- [ ] **Step 5: 提交**

```bash
git add src/cat_controller.h tests/cursor_safety_test.cpp
git commit -m "refactor(cat): 待机动作改由外部调度，移除写死计时"
```

---

### Task 4: 接入 `App`，性格档位进 `preferences.txt`

**Files:**
- Modify: `src/main.cpp`（`App` 成员、`pollPointer` 速度 EWMA、1 Hz tick、`loadPrefsFromFile`/`savePrefsToFile`、`handleCommand`、`getTrayMenuState`）
- Modify: `src/tray_menu.h`（`State.moodPreset`、`CmdIds.moodLazy/moodNormal/moodLively`、互动子菜单三档单选）
- Test: `tests/cursor_safety_test.cpp`

**Interfaces:**
- Consumes: Task 2 的 `decide()`、Task 3 的 `requestIdleAction()`
- Produces: `int App::moodPreset = 2;`、`cat::MoodEngine App::mood;`、`double App::cursorSpeedEwma = 0.0;`

- [ ] **Step 1: 写失败测试**

```cpp
void testPrefsRoundTripKeepsMoodPreset() {
    const char* name = "prefs-mood-preset-line";
    AppFixture f;
    f.app.moodPreset = 3;
    f.app.savePrefsToFile(f.prefsPathForTest());
    AppFixture g;
    g.app.loadPrefsFromFile(g.prefsPathForTest());
    CHECK(name, g.app.moodPreset == 3);
}

void testPrefsLegacyFileDefaultsToNormal() {
    const char* name = "prefs-legacy-default-mood";
    AppFixture f;
    f.writePrefsForTest(L"orange\n78\n0\n0\n1\n1\n1\n1\n1\n0\n"); // 旧 10 行文件
    f.app.loadPrefsFromFile(f.prefsPathForTest());
    CHECK(name, f.app.moodPreset == 2);
}
```

- [ ] **Step 2: 运行测试确认失败**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`
Expected: FAIL，`moodPreset` / `prefsPathForTest` / `writePrefsForTest` 未定义

- [ ] **Step 3: 实现接线**

- `App` 加 `moodPreset = 2`、`cat::MoodEngine mood`、`double cursorSpeedEwma = 0.0`、`double moodTickAccum = 0.0`
- `pollPointer()` 里用相邻两次 `pt` 与 `now` 算 DIP/s 速度，EWMA `α = 0.2` 写入 `cursorSpeedEwma`
- `renderFrame(now)` 里累计 `moodTickAccum += dt`；每满 1.0 秒：
  - 组装 `MoodInputs`（`idleSeconds = (now - lastMoveMs) / 1000.0`、`catDistDip` 用光标到猫窗口中心的距离、`localHour` 由 `GetLocalTime()`、`yarnGrabbed` = 现有拖拽标志）
  - `mood.tick(inputs, 1.0)`
  - 仅当 `funAnimations && !suspended && !dragging && !yarnActive` 时 `cat::ClipId c = mood.decide(now / 1000.0, moodRng);`，非 `ClipId::Count` 则 `ctrl->requestIdleAction(c, blendForMoodClip(c))`
- `blendForMoodClip()`：`GroomPaw`/`Sit` 0.22、`BigStretch` 0.18、`Meow` 0.16、`Roll` 0.15、`Idle` 0.14、`LieDown` 0.12、`HeadShake`/`Purr360` 0.10、`PounceWiggle` 0.08
- `savePrefsToFile()` 末尾追加 `std::to_string(moodPreset)`；`loadPrefsFromFile()` 读第 15 行，缺失或越界取 2
- `handleCommand()` 新增三档 case：`moodPreset = 1/2/3; mood.setPreset(...); savePrefsWithError();`
- 托盘「互动与跟随」子菜单（`buildSubLayout` 的 `subIdx == 3`）加一组单选「性格：懒 / 普通 / 活泼」
- `getTrayMenuState()` 填 `st.moodPreset = moodPreset;`

- [ ] **Step 4: 运行测试、构建、自测**

Run:
```powershell
powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1
powershell -ExecutionPolicy Bypass -File .\build.ps1
Remove-Item .\test.log -ErrorAction SilentlyContinue
$p = Start-Process -FilePath .\CatCursor.exe -ArgumentList '--self-test' -Wait -PassThru
Get-Content .\test.log
$p.ExitCode
```
Expected: `cursor safety tests: all passed`；构建成功；退出码 `0` 且 `test.log` 含 `status=ok`

- [ ] **Step 5: 提交**

```bash
git add src/main.cpp src/tray_menu.h tests/cursor_safety_test.cpp
git commit -m "feat(mood): 接入待机调度并加入性格档位"
```

---

### Task 5: `MoodStats` 统计与持久化

**Files:**
- Modify: `src/cat_mood.h`
- Modify: `src/main.cpp`（加载/保存 `mood_stats.txt`、每分钟累积、退出与每 5 分钟写盘）
- Modify: `.gitignore`
- Test: `tests/cursor_safety_test.cpp`

**Interfaces:**
- Produces:
  - `struct cat::MoodStats { static constexpr int kHours = 24; std::array<double, kHours> hour{}; double idleEwmaSeconds = 0.0; double activeSecondsToday = 0.0; int day = 0; void addMinute(int hour, double activity01, int yyyymmdd); std::string serialize() const; static MoodStats parse(const std::string& text); };`
  - `int cat::MoodStats::todayStamp();`（`yyyymmdd`）

- [ ] **Step 1: 写失败测试**

```cpp
void testMoodStatsRoundTrip() {
    const char* name = "mood-stats-roundtrip";
    cat::MoodStats s;
    s.hour[9] = 0.75; s.idleEwmaSeconds = 252.0; s.activeSecondsToday = 11280.0; s.day = 20261229;
    cat::MoodStats r = cat::MoodStats::parse(s.serialize());
    CHECK(name, std::fabs(r.hour[9] - 0.75) < 1e-6);
    CHECK(name, std::fabs(r.idleEwmaSeconds - 252.0) < 1e-6);
    CHECK(name, std::fabs(r.activeSecondsToday - 11280.0) < 1e-6);
    CHECK(name, r.day == 20261229);
}

void testMoodStatsCorruptInputIsSilent() {
    const char* name = "mood-stats-corrupt-tolerated";
    cat::MoodStats r = cat::MoodStats::parse("garbage\n\nnan nan\n");
    CHECK(name, r.hour[0] == 0.0);
    CHECK(name, r.idleEwmaSeconds == 0.0);
    CHECK(name, r.activeSecondsToday == 0.0);
}

void testMoodStatsNewDayResetsToday() {
    const char* name = "mood-stats-day-reset";
    cat::MoodStats s;
    s.day = 20261228; s.activeSecondsToday = 999.0;
    s.addMinute(10, 0.5, 20261229);
    CHECK(name, s.activeSecondsToday < 999.0);
    CHECK(name, s.day == 20261229);
}

void testMoodStatsEwmaStaysInRange() {
    const char* name = "mood-stats-ewma-bounds";
    cat::MoodStats s;
    for (int i = 0; i < 200; ++i) s.addMinute(14, 1.0, 20261229);
    CHECK(name, s.hour[14] <= 1.0 && s.hour[14] > 0.9);
    for (int i = 0; i < 400; ++i) s.addMinute(14, 0.0, 20261229);
    CHECK(name, s.hour[14] >= 0.0 && s.hour[14] < 0.1);
}
```

- [ ] **Step 2: 运行测试确认失败**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`
Expected: FAIL，`cat::MoodStats` 未定义

- [ ] **Step 3: 实现统计**

- `addMinute(hour, activity01, today)`：跨天（`today != day`）时把 `activeSecondsToday` 清零并把 `day` 设为 `today`；`hour[hour] += (clamp01(activity01) - hour[hour]) * 0.15`；`activity01 > 0.05` 时 `activeSecondsToday += 60`；`idleEwmaSeconds` 用同一套 EWMA（由调用方每分钟传入当前闲置秒数，见 Task 7）
- `serialize()`：4 行 —— 24 个以单空格分隔的 `%g`、`idleEwmaSeconds`、`activeSecondsToday`、`day`
- `parse()`：逐行容错，任何 `std::stod` 抛错或 NaN 一律按 0，行数不足按 0
- `main.cpp`：`mood_stats.txt` 路径 = `getExeDir() + L"\\mood_stats.txt"`；启动时读，退出前写，运行中每 5 分钟写一次（复用 `moodTickAccum` 的分钟累积）
- `.gitignore` 加一行 `mood_stats.txt`

- [ ] **Step 4: 运行测试、构建**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`，再 `powershell -ExecutionPolicy Bypass -File .\build.ps1`
Expected: `cursor safety tests: all passed`；构建成功

- [ ] **Step 5: 提交**

```bash
git add src/cat_mood.h src/main.cpp .gitignore tests/cursor_safety_test.cpp
git commit -m "feat(mood): 24 小时活跃度统计与本地持久化"
```

---

### Task 6: 托盘菜单「状态」可视化

**Files:**
- Modify: `src/tray_menu.h`（`RowKind` 新增 `MoodBars` / `Sparkline`、`IconId::Mood`、`State` 增加 `mood`/`stats` 快照、`buildMainLayout` 新增子菜单行、`buildSubLayout` 新增 `subIdx == 8`、绘制分支）
- Modify: `src/main.cpp`（`getTrayMenuState()` 填快照、`makeTrayCmdIds()` 若需新 id）
- Test: `tests/cursor_safety_test.cpp` + 离线预览图

**Interfaces:**
- Consumes: Task 1/2 的 `MoodState`、Task 5 的 `MoodStats`
- Produces: `cat::LiquidGlassMenu::State` 新字段 `int moodPreset; cat::MoodState mood; cat::MoodStats stats; double idleEwmaSeconds;`

- [ ] **Step 1: 写失败测试**

```cpp
void testMoodMenuTextSummary() {
    const char* name = "mood-menu-summary-text";
    cat::MoodStats s;
    s.idleEwmaSeconds = 252.0;
    s.activeSecondsToday = 11280.0;
    std::wstring idle = cat::MoodStats::formatDurationZh(252.0);
    std::wstring active = cat::MoodStats::formatDurationZh(11280.0);
    CHECK(name, idle == L"4 分 12 秒");
    CHECK(name, active == L"3 小时 08 分");
}
```

- [ ] **Step 2: 运行测试确认失败**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`
Expected: FAIL，`formatDurationZh` 未定义

- [ ] **Step 3: 实现菜单行与绘制**

- `cat_mood.h` 加 `static std::wstring formatDurationZh(double seconds);`（<60 秒输出「N 秒」，<3600 输出「N 分 SS 秒」，否则「N 小时 SS 分」）
- `RowKind::MoodBars`（高 34 DIP）：四条水平条，标签「精力/困倦/好奇/黏人」，条宽 = `itemW - gutterW - 72`，右端百分比文字；颜色沿用菜单现有 `colText` 与强调色
- `RowKind::Sparkline`（高 44 DIP）：24 根竖条，每根宽 `(itemW - gutterW - rightPad) / 24 - 2`，当前小时高亮；底部三个刻度文字 `0时 / 12时 / 23时`
- `buildMainLayout` 在「设置」之后插入 `addRow(RowKind::Submenu, IconId::Mood, 0, 0, 8, false, L"状态", L"Status");`
- `buildSubLayout` 新增 `if (subIdx == 8)` 分支：4 个 `MoodBars` 行（或一个整行分四段）+ `Sparkline` + 两行 `Header`（「平均闲置 …」「今日活跃 …」）
- `getTrayMenuState()` 填 `st.mood = mood.state(); st.stats = moodStats;`
- 绘制不走 GDI：全部用 `Canvas2D`（`fillRect`/`roundRect`）与现有 `drawTextAA`

- [ ] **Step 4: 生成预览图人工确认**

Run:
```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
.\CatCursor.exe --render-menu build\menu_preview
```
Expected: 生成菜单预览 PNG；人工确认「状态」子菜单里的情绪条、24 格柱状图、刻度文字都在面板内、无裁切、暗亮两套配色都正常。若 `--render-menu` 只渲染默认子菜单，扩展它同时渲染 `subIdx == 8`。

- [ ] **Step 5: 运行测试与自测**

Run:
```powershell
powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1
Remove-Item .\test.log -ErrorAction SilentlyContinue
$p = Start-Process -FilePath .\CatCursor.exe -ArgumentList '--self-test' -Wait -PassThru
Get-Content .\test.log; $p.ExitCode
```
Expected: `cursor safety tests: all passed`；退出码 `0` 且 `status=ok`（含 `tray_menu_ok=true`）

- [ ] **Step 6: 提交**

```bash
git add src/tray_menu.h src/main.cpp src/cat_mood.h tests/cursor_safety_test.cpp
git commit -m "feat(menu): 状态子菜单展示情绪条与 24 小时活跃度"
```

---

### Task 7: 统计反馈进引擎 + 文档

**Files:**
- Modify: `src/cat_mood.h`（`tick()` 使用 `hourActivity` / `idleEwmaSeconds`）
- Modify: `src/main.cpp`（每分钟把活跃度写进 `MoodStats`，把 `hourActivity`/`idleEwma` 传进 `MoodInputs`）
- Modify: `README.md`、`README_EN.md`
- Test: `tests/cursor_safety_test.cpp`

**Interfaces:**
- Consumes: Task 5 的 `MoodStats`

- [ ] **Step 1: 写失败测试**

```cpp
void testMoodHourActivityLiftsEnergy() {
    const char* name = "mood-hour-activity-feedback";
    cat::MoodEngine quiet, busy;
    cat::MoodInputs q; q.localHour = 14; q.hourActivity = 0.0; q.idleSeconds = 30.0;
    cat::MoodInputs b = q; b.hourActivity = 1.0;
    for (int i = 0; i < 60; ++i) { quiet.tick(q, 1.0); busy.tick(b, 1.0); }
    CHECK(name, busy.state().energy > quiet.state().energy);

    cat::MoodEngine away;
    cat::MoodInputs a = q; a.idleEwmaSeconds = 60.0; a.idleSeconds = 600.0; // 远超典型闲置 3 倍
    away.tick(a, 1.0);
    CHECK(name, away.state().curiosity < cat::MoodEngine{}.state().curiosity);
}
```

- [ ] **Step 2: 运行测试确认失败**

Run: `powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1`
Expected: FAIL（当前 `tick` 忽略这两个输入，断言不成立）

- [ ] **Step 3: 实现反馈**

- `tick()` 中加入：`hourActivity > 0.5` 时 `energy += 0.002 * dt`，`hourActivity < 0.1` 时 `energy -= 0.002 * dt`
- `idleEwmaSeconds > 0 && idleSeconds > idleEwmaSeconds * 3` 时，`curiosity` 与 `affection` 的衰减速率 ×2
- `main.cpp` 每分钟：`moodStats.addMinute(hour, clamp01(cursorSpeedEwma / 400.0), MoodStats::todayStamp())`，并把 `moodStats.idleEwmaSeconds` 按 `alpha = 0.1` 向当前闲置秒数收敛
- `MoodInputs.hourActivity = moodStats.hour[hour]`、`MoodInputs.idleEwmaSeconds = moodStats.idleEwmaSeconds`
- README 两处补一段「性格引擎与状态统计」：三档预设怎么调、`mood_stats.txt` 存什么、右键「状态」看什么、数据不出本机

- [ ] **Step 4: 运行全部验证**

Run:
```powershell
powershell -ExecutionPolicy Bypass -File .\tests\run_cursor_safety_test.ps1
powershell -ExecutionPolicy Bypass -File .\build.ps1
Remove-Item .\test.log -ErrorAction SilentlyContinue
$p = Start-Process -FilePath .\CatCursor.exe -ArgumentList '--self-test' -Wait -PassThru
Get-Content .\test.log; $p.ExitCode
Remove-Item .\bench.log -ErrorAction SilentlyContinue
$b = Start-Process -FilePath .\CatCursor.exe -ArgumentList '--bench','4','0' -Wait -PassThru
Get-Content .\bench.log
```
Expected: 回归全过；构建成功；自测退出码 `0` + `status=ok`；`bench.log` 的 `fps` 不低于 58（60 Hz 桌面）、`avg_ms` 与改动前同一量级

- [ ] **Step 5: 提交**

```bash
git add src/cat_mood.h src/main.cpp README.md README_EN.md tests/cursor_safety_test.cpp
git commit -m "feat(mood): 活跃时段与闲置习惯反馈进情绪，补充文档"
```

---

## 人工验收（不写进自动测试）

1. 鼠标静止 30 秒，观察是否按设计出现甩头/舔爪/追尾/伸懒腰，而不是直接趴下。
2. 连续静止 4～6 分钟，确认才进入 `LieDown → Sleep`；抖一下鼠标能正常 `Wake`。
3. 右键 →「状态」，确认四条情绪条与 24 格柱状图数值合理、当前小时高亮、暗亮配色都可读。
4. 关掉「彩蛋动画」开关，确认行为回到改动前的「待机就趴下」。
5. 三档性格各跑 3 分钟，确认活泼档动作明显更密、懒档明显更安静。
6. 杀掉进程后重启，确认 `mood_stats.txt` 里的统计仍在增长（不重置）。
