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
    double idleSeconds = 0.0;
    double catDistDip = 1e9;      // cursor distance to the cat centre
    double hourActivity = 0.0;    // 0..1 from MoodStats::hour[localHour]
    double idleEwmaSeconds = 0.0; // typical idle length learned from the user
    int localHour = 12;           // 0..23
    bool yarnGrabbed = false;
};

struct MoodState {
    double energy = 0.6;
    double sleepiness = 0.2;
    double curiosity = 0.5;
    double affection = 0.5;
};

inline double moodClamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

class MoodEngine {
public:
    static constexpr size_t kClipCount = static_cast<size_t>(ClipId::Count);

    void setPreset(MoodPreset p) {
        preset_ = p;
        st_.energy = presetEnergy(p);
    }
    MoodPreset preset() const { return preset_; }
    const MoodState& state() const { return st_; }

    void tick(const MoodInputs& in, double dt) {
        if (dt <= 0.0) return;
        const double night = (in.localHour >= 23 || in.localHour <= 6) ? 1.0 : 0.0;
        const double speed = in.cursorSpeedDipPerSec;

        // 精力：只要在用电脑就该有劲。旧参数（阈值 60、涨 0.012/跌 0.008）在正常办公的
        // 25–35% 活动秒数下是负的，日志里精力被压到 0，翻滚/追尾全抽不到。
        double de = (speed > 30.0 ? 0.015 : -0.003) - 0.006 * night;
        // Habitual activity for this hour nudges the resting energy baseline.
        if (in.hourActivity > 0.5) de += 0.001;
        else if (in.hourActivity < 0.1) de -= 0.001;
        st_.energy = moodClamp01(st_.energy + de * dt);
        // 睡久不把体力耗到 0：否则挂一夜后猫以 0 体力醒来，头半分钟几乎抽不到动作。
        // 闸门仍需 energy < 0.35，所以「人走开就一直睡」不受影响。
        if (in.idleSeconds > 90.0) st_.energy = std::max(st_.energy, 0.30);

        double ds = (in.idleSeconds > 5.0 ? 0.0025 : -0.020) + 0.010 * night;
        if (in.yarnGrabbed) ds -= 0.050;
        st_.sleepiness = moodClamp01(st_.sleepiness + ds * dt);

        // A stretch well past the user's typical idle length means "away": disengage faster.
        const double away = (in.idleEwmaSeconds > 0.0 && in.idleSeconds > in.idleEwmaSeconds * 3.0) ? 2.0 : 1.0;
        // 好奇：跟着「你在用电脑」走。旧阈值要求速度 > 200（快速甩手）才涨，导致好奇长期是 0，
        // 而翻滚/追尾巴都以好奇为权重，于是那几个动作永远抽不到。
        st_.curiosity = moodClamp01(st_.curiosity + (speed > 30.0 ? 0.010 : -0.003 * away) * dt);
        // 黏人：指针在猫身边且在动，才算「你在陪它玩」。涨跌同速——以前涨 0.020、跌 0.004（5:1），
        // 只要还在用鼠标就永远涨得过跌，于是被钉死在 100%，怎么等都不掉。
        const bool playing = in.catDistDip < 220.0 && speed > 60.0;
        st_.affection = moodClamp01(st_.affection + (playing ? 0.008 : -0.008 * away) * dt);
    }

    double minActionGapSeconds() const {
        return 6.0 / std::max(st_.energy, 0.2) * presetGapScale(preset_);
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
                w = (s.sleepiness > sleepThreshold(p) - 0.25 && s.energy < 0.70)
                        ? 4.0 * s.sleepiness * s.sleepiness * s.sleepiness
                        : 0.0;
                break;
            default: break;
        }
        return w > 0.0 ? w : 0.0;
    }

    // Returns ClipId::Count when nothing should change this second.
    ClipId decide(double nowSeconds, uint32_t& rng) {
        // Too tired to keep playing: lie down regardless of RNG and the global gap.
        if (st_.sleepiness > sleepThreshold(preset_) && st_.energy < 0.35) {
            lastActionAt_ = nowSeconds;
            return ClipId::LieDown;
        }
        if (nowSeconds - lastActionAt_ < minActionGapSeconds()) return ClipId::Count;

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
                lastUsed_[i] = nowSeconds;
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
        return out;
    }

    static MoodStats parse(const std::string& text) {
        MoodStats s;
        size_t pos = 0;
        std::string lines[4];
        int n = 0;
        while (n < 4 && pos <= text.size()) {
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
