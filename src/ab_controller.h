// Orchestrates the in-game A/B test: either one test of the whole fix, or a "sweep" that tests every part of the fix
// on its own. Pure logic written against a small Port interface, so the plugin plugs in the real tuner and logging
// while the unit tests plug in a fake game.
//
// Guarantees (tested in tests/test_controller.cpp):
//   * the set of active parts is only changed while the fix is switched off;
//   * every way out (finished, cancelled, the game stopped presenting) leaves the fix in its final state with all
//     parts active again: the state it was found in, or on/off as a single test's clear result calls for.
//
// Port must provide:
//   bool FixEnabled();  void SetFixEnabled(bool);  void SetComponents(uint32_t mask);
//   SecondSample Sample();                                           // one second of the game
//   void OnBlock(const AbStep& step, uint32_t component, bool sweep, int totalBlocks);
//   void OnSingleFinished(const AbResult& result, bool finalFixOn);
//   void OnPartFinished(uint32_t component, const AbResult& result);
//   void OnSweepFinished(const std::vector<SweepRow>& rows, bool restoredFixOn);
//   void OnCancelled(const char* reason, bool sweep, bool restoredFixOn);
#pragma once
#include <cstddef>
#include <vector>

#include "ab_test.h"
#include "fix_components.h"

namespace cbf {

template <class Port>
class AbController {
public:
    AbController(Port& port, const AbConfig& cfg) : port_(port), cfg_(cfg), ab_(cfg) {}

    bool running() const { return ab_.running(); }
    bool sweep() const { return sweep_; }
    int block() const { return ab_.block(); }
    int totalBlocks() const { return ab_.totalBlocks(); }
    bool currentFixOn() const { return ab_.currentFixOn(); }
    uint32_t currentComponent() const { return current_; }
    size_t partIndex() const { return index_; }
    size_t partCount() const { return queue_.size(); }

    // The whole fix, once.
    void StartSingle() {
        if (running()) return;
        sweep_ = false;
        originalOn_ = port_.FixEnabled();   // captured BEFORE anything is switched
        BeginTest(kCompAll, originalOn_);
    }

    // Each part of the fix on its own, one after the other. An empty queue starts nothing.
    void StartSweep(const std::vector<uint32_t>& parts) {
        if (running() || parts.empty()) return;
        sweep_ = true;
        originalOn_ = port_.FixEnabled();
        queue_ = parts;
        rows_.clear();
        index_ = 0;
        BeginTest(queue_[0], false);
    }

    void Cancel(const char* reason) {
        if (running()) Handle(ab_.Cancel(reason));
    }

    // Once per second of gameplay.
    void OnSecond() {
        if (running()) Handle(ab_.OnSecond(port_.Sample()));
    }

private:
    void BeginTest(uint32_t component, bool baseline) {
        port_.SetFixEnabled(false);          // parts may only change while the fix is off
        port_.SetComponents(component);
        current_ = component;
        ab_ = AbRunner(cfg_);
        Handle(ab_.Start(baseline));
    }

    void Restore(bool on) {
        port_.SetFixEnabled(false);
        port_.SetComponents(kCompAll);
        port_.SetFixEnabled(on);
    }

    void Handle(const AbStep& st) {
        if (st.blockCompleted) port_.OnBlock(st, current_, sweep_, ab_.totalBlocks());
        if (st.cancelled) {
            Restore(originalOn_);
            port_.OnCancelled(st.reason, sweep_, originalOn_);
            sweep_ = false;
            return;
        }
        if (!st.finished) {
            if (st.setFix) port_.SetFixEnabled(st.fixOn);
            return;
        }
        if (!sweep_) {
            Restore(false);                  // parts back to "all" first ...
            port_.SetFixEnabled(st.fixOn);   // ... then the state the result calls for
            port_.OnSingleFinished(st.result, st.fixOn);
            return;
        }
        rows_.push_back({current_, st.result});
        port_.OnPartFinished(current_, st.result);
        if (++index_ < queue_.size()) {
            BeginTest(queue_[index_], false);
            return;
        }
        Restore(originalOn_);
        port_.OnSweepFinished(rows_, originalOn_);
        sweep_ = false;
    }

    Port& port_;
    AbConfig cfg_;
    AbRunner ab_;
    bool sweep_ = false;
    bool originalOn_ = false;
    uint32_t current_ = kCompAll;
    std::vector<uint32_t> queue_;
    size_t index_ = 0;
    std::vector<SweepRow> rows_;
};

}  // namespace cbf
