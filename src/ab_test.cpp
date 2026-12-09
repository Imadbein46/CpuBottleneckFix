#include "ab_test.h"

#include <algorithm>
#include <cmath>

namespace cbf {
namespace {

constexpr double kHitchMs = 100.0;          // a block with a frame this long is a loading / compile hitch, not steady state
constexpr double kMaxRelativeSd = 0.10;     // per-second means may not vary more than 10% inside a block
constexpr double kCappedShare = 0.6;        // mostly waiting in Present
constexpr int kMinSecondsAfterWarmup = 4;
constexpr int kMinValidBlocks = 8;
constexpr int kMinPerArm = 3;
constexpr int kSilentSecondsToCancel = 5;

// Solves the 3x3 system A x = b by Gauss-Jordan with partial pivoting and also returns inv(A)[2][2].
bool Solve3(double A[3][3], const double b[3], double x[3], double* inv22) {
    double M[3][6];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) M[i][j] = A[i][j];
        for (int j = 0; j < 3; ++j) M[i][3 + j] = (i == j) ? 1.0 : 0.0;
    }
    for (int c = 0; c < 3; ++c) {
        int p = c;
        for (int r = c + 1; r < 3; ++r) if (std::fabs(M[r][c]) > std::fabs(M[p][c])) p = r;
        if (std::fabs(M[p][c]) < 1e-12) return false;
        if (p != c) for (int j = 0; j < 6; ++j) std::swap(M[p][j], M[c][j]);
        const double d = M[c][c];
        for (int j = 0; j < 6; ++j) M[c][j] /= d;
        for (int r = 0; r < 3; ++r) {
            if (r == c) continue;
            const double f = M[r][c];
            for (int j = 0; j < 6; ++j) M[r][j] -= f * M[c][j];
        }
    }
    for (int i = 0; i < 3; ++i) x[i] = M[i][3] * b[0] + M[i][4] * b[1] + M[i][5] * b[2];
    *inv22 = M[2][5];
    return true;
}

}  // namespace

std::vector<bool> AbSchedule(int blocks) {
    std::vector<bool> s;
    s.reserve(static_cast<size_t>(blocks > 0 ? blocks : 0));
    for (int i = 0; i < blocks; ++i) s.push_back((i % 4 == 0) || (i % 4 == 3));
    return s;
}

AbBlock SummarizeBlock(bool fixOn, const std::vector<SecondSample>& seconds, int warmupSeconds) {
    AbBlock b;
    b.fixOn = fixOn;
    const size_t skip = static_cast<size_t>(std::max(0, warmupSeconds));
    if (seconds.size() < skip + static_cast<size_t>(kMinSecondsAfterWarmup)) { b.why = "too few seconds"; return b; }

    double sum = 0, share = 0;
    size_t n = 0;
    for (size_t i = skip; i < seconds.size(); ++i) {
        const SecondSample& s = seconds[i];
        if (!s.valid || s.frameMsAvg <= 0) { b.why = "frames stopped"; return b; }
        if (s.frameMsMax > kHitchMs) { b.why = "a frame over 100 ms"; return b; }  // not steady state
        sum += s.frameMsAvg;
        share += s.presentShare;
        ++n;
    }
    const double mean = sum / static_cast<double>(n);
    double var = 0;
    for (size_t i = skip; i < seconds.size(); ++i) var += (seconds[i].frameMsAvg - mean) * (seconds[i].frameMsAvg - mean);
    const double sd = std::sqrt(var / static_cast<double>(std::max<size_t>(1, n - 1)));
    if (sd / mean > kMaxRelativeSd) { b.why = "unstable scene"; return b; }

    b.valid = true;
    b.meanFrameMs = mean;
    b.capped = (share / static_cast<double>(n)) >= kCappedShare;
    return b;
}

double TCritical95(int df) {
    static const double t[] = {0,     12.706, 4.303, 3.182, 2.776, 2.571, 2.447, 2.365, 2.306, 2.262, 2.228, 2.201, 2.179, 2.160, 2.145, 2.131,
                               2.120, 2.110,  2.101, 2.093, 2.086, 2.080, 2.074, 2.069, 2.064, 2.060, 2.056, 2.052, 2.048, 2.045, 2.042};
    if (df < 1) return 1e9;
    if (df <= 30) return t[df];
    if (df <= 40) return 2.04;   // the true values are slightly smaller, so the interval is slightly wider (conservative)
    if (df <= 60) return 2.02;
    if (df <= 120) return 2.00;
    return 1.98;
}

AbResult AnalyzeAb(const std::vector<AbBlock>& blocks, double minEffectPercent) {
    AbResult r;
    std::vector<size_t> idx;
    int capped = 0, valid = 0;
    for (size_t i = 0; i < blocks.size(); ++i) {
        if (!blocks[i].valid) continue;
        ++valid;
        if (blocks[i].capped) {   // a capped block is a different regime (the cap, vsync or the GPU decides): it is left out of the fit
            ++capped;
            continue;
        }
        idx.push_back(i);
        (blocks[i].fixOn ? r.onBlocks : r.offBlocks)++;
    }
    r.validBlocks = static_cast<int>(idx.size());

    if (r.validBlocks < kMinValidBlocks || r.onBlocks < kMinPerArm || r.offBlocks < kMinPerArm) {
        r.note = (capped > 0 && capped * 2 >= valid) ? "the game is held back by a frame cap, vsync or the GPU, so a CPU change cannot show"
                                                     : "too few steady blocks (hitches, an unstable scene, frame-capped scenes or no frames)";
        return r;
    }

    // least squares: y = a + b*t + c*on
    double A[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    double xy[3] = {0, 0, 0};
    double meanOff = 0;
    for (size_t i : idx) {
        const double x[3] = {1.0, static_cast<double>(i), blocks[i].fixOn ? 1.0 : 0.0};
        const double y = blocks[i].meanFrameMs;
        for (int p = 0; p < 3; ++p) {
            for (int q = 0; q < 3; ++q) A[p][q] += x[p] * x[q];
            xy[p] += x[p] * y;
        }
        if (!blocks[i].fixOn) meanOff += y;
    }
    meanOff /= static_cast<double>(r.offBlocks);

    double coef[3], inv22 = 0;
    double Acopy[3][3];
    for (int p = 0; p < 3; ++p) for (int q = 0; q < 3; ++q) Acopy[p][q] = A[p][q];
    if (!Solve3(Acopy, xy, coef, &inv22) || meanOff <= 0) {
        r.note = "the measurements cannot be separated (degenerate schedule)";
        return r;
    }
    double rss = 0;
    for (size_t i : idx) {
        const double fit = coef[0] + coef[1] * static_cast<double>(i) + coef[2] * (blocks[i].fixOn ? 1.0 : 0.0);
        rss += (blocks[i].meanFrameMs - fit) * (blocks[i].meanFrameMs - fit);
    }
    const int df = r.validBlocks - 3;
    const double se = std::sqrt((rss / df) * inv22);
    const double half = TCritical95(df) * se;

    r.hasInterval = true;
    r.effectPercent = coef[2] / meanOff * 100.0;
    r.ciLowPercent = (coef[2] - half) / meanOff * 100.0;
    r.ciHighPercent = (coef[2] + half) / meanOff * 100.0;

    if (r.ciHighPercent < 0 && r.effectPercent <= -minEffectPercent) {
        r.verdict = AbVerdict::Helps;
        r.note = "frame time is measurably lower with the fix on";
    } else if (r.ciLowPercent > 0 && r.effectPercent >= minEffectPercent) {
        r.verdict = AbVerdict::Hurts;
        r.note = "frame time is measurably higher with the fix on";
    } else if (std::max(std::fabs(r.ciLowPercent), std::fabs(r.ciHighPercent)) <= 3.0) {
        r.verdict = AbVerdict::NoEffect;
        r.note = "no measurable effect (any effect is smaller than 3%)";
    } else {
        r.note = "too noisy to tell";
    }
    return r;
}

// ------------------------------------------------------------------------------------------------- runner

AbRunner::AbRunner(const AbConfig& cfg) : cfg_(cfg) {
    cfg_.blocks = std::min(24, std::max(8, (cfg_.blocks / 4) * 4));
    cfg_.blockSeconds = std::min(60, std::max(6, cfg_.blockSeconds));
    cfg_.warmupSeconds = std::min(cfg_.blockSeconds - kMinSecondsAfterWarmup, std::max(0, cfg_.warmupSeconds));
}

AbStep AbRunner::Start(bool currentFixOn) {
    AbStep st;
    if (running_) return st;
    running_ = true;
    originalOn_ = currentFixOn;
    schedule_ = AbSchedule(cfg_.blocks);
    blocks_.clear();
    current_.clear();
    block_ = 0;
    silentSeconds_ = 0;
    st.setFix = true;
    st.fixOn = schedule_[0];
    st.totalBlocks = totalBlocks();
    return st;
}

AbStep AbRunner::Cancel(const char* reason) {
    AbStep st;
    if (!running_) return st;
    running_ = false;
    st.cancelled = true;
    st.reason = reason;
    st.setFix = true;
    st.fixOn = originalOn_;  // always put things back as they were
    st.block = block_;
    st.totalBlocks = totalBlocks();
    return st;
}

AbStep AbRunner::OnSecond(const SecondSample& s) {
    AbStep st;
    if (!running_) return st;

    silentSeconds_ = s.valid ? 0 : silentSeconds_ + 1;
    if (silentSeconds_ >= kSilentSecondsToCancel) return Cancel("the game stopped presenting frames");

    current_.push_back(s);
    st.block = block_;
    st.totalBlocks = totalBlocks();
    if (static_cast<int>(current_.size()) < cfg_.blockSeconds) return st;

    blocks_.push_back(SummarizeBlock(schedule_[static_cast<size_t>(block_)], current_, cfg_.warmupSeconds));
    st.blockCompleted = true;
    st.completed = blocks_.back();
    st.completedIndex = block_;
    current_.clear();
    ++block_;

    if (block_ < totalBlocks()) {
        st.setFix = true;
        st.fixOn = schedule_[static_cast<size_t>(block_)];
        st.block = block_;
        return st;
    }

    // finished: Helps -> leave it on, Hurts -> leave it off, anything else -> back to how it was
    running_ = false;
    st.finished = true;
    st.result = AnalyzeAb(blocks_, cfg_.minEffectPercent);
    st.setFix = true;
    st.fixOn = st.result.verdict == AbVerdict::Helps ? true : (st.result.verdict == AbVerdict::Hurts ? false : originalOn_);
    st.block = totalBlocks();
    return st;
}

}  // namespace cbf
