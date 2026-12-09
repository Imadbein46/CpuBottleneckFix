// In-game A/B test of the CPU fix. Pure logic (no Windows code) so the statistics and the state machine can be
// unit-tested natively.
//
// Design: the fix is switched on and off in blocks of a few seconds in a balanced ABBA order (ON OFF OFF ON ON OFF
// OFF ON ...). Each block yields one mean frame time. A least-squares fit  frameTime = a + b*blockIndex + c*fixOn
// estimates the effect c while absorbing a linear drift in scene difficulty; a 95% confidence interval for c says
// whether the fix helped, hurt, or made no measurable difference. Blocks that contain hitches, unstable scenes or a
// frame cap are discarded, because they cannot show a CPU effect.
#pragma once
#include <vector>

namespace cbf {

struct SecondSample {
    bool valid = false;         // frames were being presented during this second
    double frameMsAvg = 0;      // average frame time of the second
    double frameMsMax = 0;      // worst frame of the second
    double presentShare = 0;    // share of the frame spent waiting inside Present (0..1)
};

struct AbBlock {
    bool fixOn = false;
    bool valid = false;
    bool capped = false;        // mostly waiting in Present: a cap / vsync / GPU limit, not the CPU
    double meanFrameMs = 0;
    const char* why = "";      // for an invalid block: what disqualified it
};

enum class AbVerdict { Inconclusive, Helps, NoEffect, Hurts };

struct AbResult {
    AbVerdict verdict = AbVerdict::Inconclusive;
    double effectPercent = 0;   // change of frame time with the fix ON, in % of the OFF level (negative = faster)
    double ciLowPercent = 0, ciHighPercent = 0;   // 95% confidence interval of effectPercent
    bool hasInterval = false;   // effectPercent and the interval were actually computed
    int validBlocks = 0, onBlocks = 0, offBlocks = 0;
    const char* note = "";
};

// ON OFF OFF ON ON OFF OFF ON ...  (cancels a linear drift; balanced when blocks is a multiple of 4)
std::vector<bool> AbSchedule(int blocks);

// Turns the per-second samples of one block into a block summary. The first `warmupSeconds` are ignored.
AbBlock SummarizeBlock(bool fixOn, const std::vector<SecondSample>& seconds, int warmupSeconds);

// Two-sided 95% critical value of Student's t (slightly conservative for df > 30).
double TCritical95(int df);

AbResult AnalyzeAb(const std::vector<AbBlock>& blocks, double minEffectPercent);

struct AbConfig {
    int blocks = 12;            // multiple of 4, 8..24
    int blockSeconds = 12;      // 6..60
    int warmupSeconds = 4;      // ignored at the start of each block (must cover the tuner's sample interval)
    double minEffectPercent = 1.0;
};

// What the caller must do after an event.
struct AbStep {
    bool setFix = false;        // switch the fix to `fixOn` now
    bool fixOn = false;
    bool finished = false;      // the test ended (normally); `result` is valid
    bool cancelled = false;     // the test ended early; `reason` says why
    AbResult result;
    const char* reason = "";
    int block = 0, totalBlocks = 0;
    bool blockCompleted = false;   // a block just ended; `completed` is its summary and `completedIndex` its number (0-based)
    AbBlock completed;
    int completedIndex = 0;
};

// Drives the test. Call Start once, then OnSecond once per second of gameplay. Every path that ends the test
// (finished, cancelled, game stopped presenting) returns a step that puts the fix into its final state.
class AbRunner {
public:
    explicit AbRunner(const AbConfig& cfg);
    AbStep Start(bool currentFixOn);
    AbStep OnSecond(const SecondSample& s);
    AbStep Cancel(const char* reason);
    bool running() const { return running_; }
    int block() const { return block_; }
    int totalBlocks() const { return static_cast<int>(schedule_.size()); }
    bool currentFixOn() const { return block_ < totalBlocks() ? schedule_[static_cast<size_t>(block_)] : originalOn_; }

private:
    AbConfig cfg_;
    std::vector<bool> schedule_;
    std::vector<AbBlock> blocks_;
    std::vector<SecondSample> current_;
    bool running_ = false;
    bool originalOn_ = false;
    int block_ = 0;
    int silentSeconds_ = 0;
};

}  // namespace cbf
