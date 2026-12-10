#pragma once

#include <deque>
#include <vector>

#include "core/types.h"

namespace evs {

// Samples of a slowly varying value (sensor light, temperature) over a history window, for a live graph.
// Time in microseconds (PC clock). Used on one thread only.
class ValueHistory {
public:
    explicit ValueHistory(timestamp history_us = 600'000'000) : history_us_(history_us) {}

    void add(double value, timestamp now_us);
    // Values of the samples within the history window ending at now_us, oldest first.
    std::vector<float> values(timestamp now_us) const;
    bool empty() const { return samples_.empty(); }
    double last() const { return samples_.empty() ? 0.0 : samples_.back().value; }
    timestamp last_time() const { return samples_.empty() ? -1 : samples_.back().t; }
    // Smallest and largest value within the window ending at now_us; false when there is none.
    bool range(timestamp now_us, double &lo, double &hi) const;
    timestamp history_window_us() const { return history_us_; }
    void reset() { samples_.clear(); }

private:
    struct Sample {
        timestamp t;
        double value;
    };
    void prune(timestamp now_us);
    const timestamp history_us_;
    std::deque<Sample> samples_;
};

} // namespace evs
