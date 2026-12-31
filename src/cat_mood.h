#pragma once

#include "cat_clips.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <cwchar>
#include <string>

namespace cat {

// Slow personality variables: 1 Hz updates, never touched per frame.
enum class MoodPreset : int {
    Lazy = 1,
    Normal = 2,
    Lively = 3
};

struct MoodInputs {
    double cursorSpeedDipPerSec = 0.0;
    double idleSeconds = 0.0;      // 鼠标没动多久
    double inputIdleSeconds = 0.0; // 键盘或鼠标最后一次输入距今（不记键值）
    double catDistDip = 1e9;      // cursor distance to the cat centre
    double hourActivity = 0.0;    // 0..1 from MoodStats::hour[localHour]
    double idleEwmaSeconds = 0.0; // typical idle length learned from the user
    int localHour = 12;           // 0..23
    bool yarnGrabbed = false;
    bool catAsleep = false;       // 猫已经睡着：只有这时困倦才回落
};

struct MoodState {
    double energy = 0.6;
    double sleepiness = 0.2;
    double curiosity = 0.5;
    double affection = 0.5;
};

inline double moodClamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

// 光标速度的 5 秒滑动平均（1 Hz 采样）。单点采样会撞上「动/停」相位，一个 2000 DIP/s
// 的甩手尖峰就能把精力、好奇直接顶满；这里同时把输入钳到 1200 DIP/s。
struct MoodSpeedSmoother {
    static constexpr int kWindow = 5;

    double push(double dipPerSec) {
        const double v = std::clamp(dipPerSec, 0.0, 1200.0);
        if (!primed) {
            buf.fill(v); // 启动时用第一个样本填满，避免前 5 秒被 0 拉低
            primed = true;
        }
        buf[static_cast<size_t>(pos)] = v;
        pos = (pos + 1) % kWindow;
        double sum = 0.0;
        for (double x : buf) sum += x;
        return sum / kWindow;
    }

private:
    std::array<double, kWindow> buf{};
    int pos = 0;
    bool primed = false;
};

class MoodEngine {
public:
    static constexpr size_t kClipCount = static_cast<size_t>(ClipId::Count);

    void setPreset(MoodPreset p) {
        preset_ = p;
        st_.energy = presetEnergy(p);
    }
    MoodPreset preset() const { return preset_; }
    const MoodState& state() const { return st_; }

    // 重启后接着上次的情绪，而不是每次启动都从 0.6/0.2/0.5/0.5 重来。
    void restoreState(const MoodState& s) { st_ = s; }

    // 猫自己动也在累：每个被接受的待机动作都记一点困倦，光榨鼠标静止时间不够。
    void onOwnAction() { st_.sleepiness = moodClamp01(st_.sleepiness + kActionSleepiness); }

    void tick(const MoodInputs& in, double dt) {
        if (dt <= 0.0) return;
        const double night = (in.localHour >= 23 || in.localHour <= 6) ? 1.0 : 0.0;
        const double speed = in.cursorSpeedDipPerSec;
        // 作息加权：这个小时你通常在忙 → 猫闲下来也更有精神、更不容易困；通常不在 → 反之。
        // 以前只给精力 ±0.001/s，等于装饰。以 0.15（典型办公活跃度）为中性，限制在 0.8–1.25。
        const double habitGain = std::clamp(1.0 + (0.15 - in.hourActivity) * 0.8, 0.8, 1.25);
        // 真走开：键盘鼠标都停了，且远超你平时的停顿。60 秒只是「你在看网页／思考」，
        // 拿它当离开会让猫一发呆就趴下睡，所以门槛提到 3 分钟。
        away_ = in.inputIdleSeconds > std::max(in.idleEwmaSeconds * 3.0, 180.0);
        const double awayMul = away_ ? 2.0 : 1.0;

        // 精力：只要在用电脑就该有劲。涨速按 (1-e²) 收敛：用一整天停在 0.65–0.85，
        // 而不是钉死在 1.0（钉住时动作间隔缩到 6 秒，看着一直在抖）。
        // 睡着回精力：否则睡一觉起来还是没劲，永远只能靠鼠标速度续命。
        double de = in.catAsleep
                        ? 0.020 * (1.0 - st_.energy * st_.energy)
                        : (speed > 30.0 ? 0.015 * (1.0 - st_.energy * st_.energy)
                                        : -0.003 * habitGain) - 0.006 * night;
        st_.energy = moodClamp01(st_.energy + de * dt);
        // 停手 30 秒（键盘也算在用）就别再抽体力：回来时不该从 0 体力开始发呆。
        if (in.inputIdleSeconds > 30.0) st_.energy = std::max(st_.energy, 0.30);

        // 困倦 = 清醒时长：醒着就匀速累积，跟你动没动鼠标无关（停 5 秒不等于变困）。
        // 睡够一分钟左右才回满，睡眠才像一件事，而不是每两分钟打一次卡。
        double ds;
        if (in.catAsleep) {
            ds = -0.015;
        } else {
            ds = 0.001 * habitGain + 0.010 * night;
            if (in.yarnGrabbed) ds -= 0.050;
            // 人真走了就快点找个地方趴下（约 20 秒到睡觉闸门），别在空桌前自己玩几分钟。
            if (away_) ds = std::max(ds, 0.040);
        }
        st_.sleepiness = moodClamp01(st_.sleepiness + ds * dt);

        // 好奇：跟着「你在用电脑」走，同样按 (1-c²) 收敛。
        st_.curiosity = moodClamp01(st_.curiosity +
            (speed > 30.0 ? 0.010 * (1.0 - st_.curiosity * st_.curiosity)
                          : -0.003 * awayMul) * dt);
        // 黏人：指针在猫身边且在动，才算「你在陪它玩」。涨跌同速——以前涨 0.020、跌 0.004（5:1），
        // 只要还在用鼠标就永远涨得过跌，于是被钉死在 100%，怎么等都不掉。
        const bool playing = in.catDistDip < 220.0 && speed > 60.0;
        st_.affection = moodClamp01(st_.affection + (playing ? 0.008 : -0.008 * awayMul) * dt);
    }

    double minActionGapSeconds() const {
        return 6.0 / std::max(st_.energy, 0.2) * presetGapScale(preset_);
    }

    // 到点不一定动：真实感很大一部分来自「想动才动」，不是排队表演。
    double nextActionGap(uint32_t& rng) const {
        return minActionGapSeconds() * (1.0 + 1.6 * next01(rng));
    }

    // 只有真被控制器接受的动作才烧冷却，否则被拒的那次白等十秒。
    void commitAction(ClipId id, double nowSeconds) {
        if (id == ClipId::Count) return;
        lastUsed_[static_cast<size_t>(id)] = nowSeconds;
    }

    bool inCooldown(ClipId id, double nowSeconds) const {
        return nowSeconds - lastUsed_[static_cast<size_t>(id)] < cooldownFor(id);
    }

    static double sleepThreshold(MoodPreset p) {
        switch (p) {
            case MoodPreset::Lazy:   return 0.55;
            case MoodPreset::Lively: return 0.90;
            default:                 return 0.80;
        }
    }

    static double weightFor(ClipId id, const MoodState& s, MoodPreset p) {
        const double act = presetActionScale(p);
        double w = 0.0;
        switch (id) {
            case ClipId::GroomPaw:     w = 20.0 * (0.4 + s.sleepiness); break;
            case ClipId::HeadShake:    w = 15.0 * (0.4 + s.curiosity); break;
            case ClipId::BigStretch:   w = act * 12.0 * (1.6 - s.energy); break;
            case ClipId::Sit:          w = 14.0 * (1.6 - s.energy); break;
            case ClipId::Roll:         w = s.energy > 0.35 ? act * 10.0 * s.curiosity : 0.0; break;
            case ClipId::TailChase:    w = s.energy > 0.45 ? act * 10.0 * s.curiosity * s.energy : 0.0; break;
            case ClipId::PounceWiggle: w = s.energy > 0.55 ? act * 8.0 * s.energy * s.energy : 0.0; break;
            case ClipId::Meow:         w = 6.0 * s.affection * s.affection; break;
            case ClipId::Purr360:      w = s.energy > 0.50 ? act * 5.0 * s.affection * s.energy : 0.0; break;
            case ClipId::LieDown:
                w = (s.sleepiness > sleepThreshold(p) - 0.25)
                        ? 4.0 * s.sleepiness * s.sleepiness * s.sleepiness
                        : 0.0;
                break;
            default: break;
        }
        return w > 0.0 ? w : 0.0;
    }

    // Returns ClipId::Count when nothing should change this second.
    ClipId decide(double nowSeconds, uint32_t& rng) {
        // Sleepy enough to call it a day. 何时真的趴下由 requestIdleAction 把关
        // （鼠标必须停下、猫在 Idle/Sit），所以这里只看困倦，不再要求精力见底。
        if (st_.sleepiness > sleepThreshold(preset_)) {
            lastActionAt_ = nowSeconds;
            return ClipId::LieDown;
        }
        if (nowSeconds - lastActionAt_ < nextActionGap(rng)) return ClipId::Count;

        double weights[kClipCount] = {};
        double sum = 0.0;
        for (size_t i = 0; i < kClipCount; ++i) {
            const ClipId id = static_cast<ClipId>(i);
            if (nowSeconds - lastUsed_[i] < cooldownFor(id)) continue;
            const double w = weightFor(id, st_, preset_);
            if (w <= 0.0) continue;
            weights[i] = w;
            sum += w;
        }
        if (sum <= 0.0) return ClipId::Count;

        double r = next01(rng) * sum;
        for (size_t i = 0; i < kClipCount; ++i) {
            if (weights[i] <= 0.0) continue;
            r -= weights[i];
            if (r <= 0.0) {
                lastActionAt_ = nowSeconds;
                return static_cast<ClipId>(i);
            }
        }
        return ClipId::Count;
    }

    static double cooldownFor(ClipId id) {
        switch (id) {
            case ClipId::GroomPaw:
            case ClipId::TailChase:
            case ClipId::Purr360:  return 25.0;
            case ClipId::LieDown:  return 60.0;
            default:               return 10.0;
        }
    }

    static void forceStateForTest(MoodEngine& e, double energy, double sleepiness,
                                  double curiosity, double affection) {
        e.st_ = MoodState{energy, sleepiness, curiosity, affection};
    }

private:
    static constexpr double kActionSleepiness = 0.01; // 一次待机动作的困倦增量

    static double presetEnergy(MoodPreset p) {
        switch (p) {
            case MoodPreset::Lazy:   return 0.35;
            case MoodPreset::Lively: return 0.80;
            default:                 return 0.60;
        }
    }
    static double presetGapScale(MoodPreset p) {
        switch (p) {
            case MoodPreset::Lazy:   return 2.0;
            case MoodPreset::Lively: return 0.6;
            default:                 return 1.0;
        }
    }
    static double presetActionScale(MoodPreset p) {
        switch (p) {
            case MoodPreset::Lazy:   return 0.4;
            case MoodPreset::Lively: return 1.6;
            default:                 return 1.0;
        }
    }
    static double next01(uint32_t& s) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return (s >> 8) * (1.0 / 16777216.0);
    }

    MoodPreset preset_ = MoodPreset::Normal;
    MoodState st_{};
    bool away_ = false; // 最近一次 tick 判定的「人真的离开了」
    double lastActionAt_ = -1e9;
    std::array<double, kClipCount> lastUsed_{};
};

// 24 hourly activity buckets (EWMA) plus a couple of slow habits, persisted locally.
struct MoodStats {
    static constexpr int kHours = 24;

    std::array<double, kHours> hour{};
    double idleEwmaSeconds = 0.0;
    double activeSecondsToday = 0.0;
    int day = 0;
    // 上次退出时的四个慢变量。hasMoodState = false 表示旧文件没有这一行。
    MoodState moodState{};
    bool hasMoodState = false;

    void addMinute(int h, double activity01, double activeSeconds, int today) {
        rollover(today);
        if (h < 0 || h >= kHours) return;
        const double a = moodClamp01(activity01);
        double& bucket = hour[static_cast<size_t>(h)];
        bucket += (a - bucket) * 0.15;
        activeSecondsToday += std::max(0.0, activeSeconds);
    }

    // 跨天后立刻清零「今日」，不必等下一次整分钟采样（否则午夜前后会显示昨天的数）。
    void rollover(int today) {
        if (today != day) {
            activeSecondsToday = 0.0;
            day = today;
        }
    }

    // 一次「停下来又动」= 一次真实打盹。按次采样远比每分钟抽一帧准：
    // 之前每分钟抽一次瞬时闲置，一次 7 分钟离开就把「平均闲置」拉到几分钟下不来。
    void sampleIdle(double seconds) {
        if (!(seconds > 0.5) || seconds > 300.0) return; // 超过 5 分钟算离开，不算习惯性打盹
        idleEwmaSeconds = (idleEwmaSeconds <= 0.0)
            ? seconds
            : idleEwmaSeconds + (seconds - idleEwmaSeconds) * 0.15;
    }

    static int todayStamp() {
        const std::time_t now = std::time(nullptr);
        std::tm lt{};
        localtime_s(&lt, &now);
        return (lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday;
    }

    std::string serialize() const {
        std::string out;
        char buf[32];
        for (int i = 0; i < kHours; ++i) {
            if (i) out += ' ';
            snprintf(buf, sizeof(buf), "%.4f", hour[static_cast<size_t>(i)]);
            out += buf;
        }
        out += '\n';
        snprintf(buf, sizeof(buf), "%.1f", idleEwmaSeconds);
        out += buf;
        out += '\n';
        snprintf(buf, sizeof(buf), "%.1f", activeSecondsToday);
        out += buf;
        out += '\n';
        out += std::to_string(day);
        out += '\n';
        // 第 5 行：情绪四变量。旧版本文件没有这一行，读取时按「无存档」处理。
        if (hasMoodState) {
            snprintf(buf, sizeof(buf), "%.3f %.3f %.3f %.3f", moodState.energy,
                     moodState.sleepiness, moodState.curiosity, moodState.affection);
            out += buf;
            out += '\n';
        }
        return out;
    }

    static MoodStats parse(const std::string& text) {
        MoodStats s;
        size_t pos = 0;
        std::string lines[5];
        int n = 0;
        while (n < 5 && pos <= text.size()) {
            size_t nl = text.find('\n', pos);
            lines[n++] = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
        // Any malformed value falls back to 0 instead of failing startup.
        auto toDouble = [](const std::string& t) {
            try {
                const double v = std::stod(t);
                return std::isfinite(v) ? v : 0.0;
            } catch (...) {
                return 0.0;
            }
        };
        // Bucket 0 is the first space-separated field; missing fields stay 0.
        {
            int idx = 0;
            size_t i = 0;
            while (i < lines[0].size() && idx < kHours) {
                while (i < lines[0].size() && lines[0][i] == ' ') ++i;
                if (i >= lines[0].size()) break;
                size_t j = lines[0].find(' ', i);
                if (j == std::string::npos) j = lines[0].size();
                s.hour[static_cast<size_t>(idx++)] = moodClamp01(toDouble(lines[0].substr(i, j - i)));
                i = j;
            }
        }
        s.idleEwmaSeconds = std::clamp(toDouble(lines[1]), 0.0, 86400.0);
        s.activeSecondsToday = std::clamp(toDouble(lines[2]), 0.0, 86400.0);
        s.day = static_cast<int>(std::clamp(toDouble(lines[3]), 0.0, 99999999.0));
        // 情绪行可选：旧文件缺失或写坏都退回默认值，不影响启动。
        {
            // 有非数值就当整行作废：宁可回到默认情绪，也不要 restore 成 0/0/0/0。
            auto numOk = [](const std::string& t, double& out) {
                try {
                    out = std::stod(t);
                } catch (...) {
                    return false;
                }
                return std::isfinite(out);
            };
            double v[4] = {};
            int idx = 0;
            size_t i = 0;
            while (i < lines[4].size() && idx < 4) {
                while (i < lines[4].size() && lines[4][i] == ' ') ++i;
                if (i >= lines[4].size()) break;
                size_t j = lines[4].find(' ', i);
                if (j == std::string::npos) j = lines[4].size();
                if (!numOk(lines[4].substr(i, j - i), v[idx])) break;
                ++idx;
                i = j;
            }
            if (idx == 4) {
                s.moodState = MoodState{moodClamp01(v[0]), moodClamp01(v[1]),
                                        moodClamp01(v[2]), moodClamp01(v[3])};
                s.hasMoodState = true;
            }
        }
        return s;
    }
};

inline std::wstring formatDurationZh(double seconds) {
    if (!(seconds > 0.0)) seconds = 0.0;
    wchar_t buf[64];
    if (seconds < 60.0) {
        swprintf(buf, 64, L"%d 秒", static_cast<int>(seconds + 0.5));
    } else if (seconds < 3600.0) {
        int m = static_cast<int>(seconds / 60.0);
        int s = static_cast<int>(seconds - m * 60.0 + 0.5);
        if (s >= 60) { ++m; s = 0; }
        swprintf(buf, 64, L"%d 分 %02d 秒", m, s);
    } else {
        int h = static_cast<int>(seconds / 3600.0);
        int m = static_cast<int>((seconds - h * 3600.0) / 60.0 + 0.5);
        if (m >= 60) { ++h; m = 0; }
        swprintf(buf, 64, L"%d 小时 %02d 分", h, m);
    }
    return buf;
}

} // namespace cat
