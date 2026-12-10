#include "core/value_history.h"

#include <algorithm>

namespace evs {

void ValueHistory::prune(timestamp now_us) {
    while (!samples_.empty() && samples_.front().t < now_us - history_us_)
        samples_.pop_front();
}

void ValueHistory::add(double value, timestamp now_us) {
    samples_.push_back({now_us, value});
    prune(now_us);
}

std::vector<float> ValueHistory::values(timestamp now_us) const {
    std::vector<float> out;
    for (const auto &s : samples_)
        if (s.t >= now_us - history_us_)
            out.push_back(static_cast<float>(s.value));
    return out;
}

bool ValueHistory::range(timestamp now_us, double &lo, double &hi) const {
    bool any = false;
    for (const auto &s : samples_) {
        if (s.t < now_us - history_us_)
            continue;
        lo  = any ? std::min(lo, s.value) : s.value;
        hi  = any ? std::max(hi, s.value) : s.value;
        any = true;
    }
    return any;
}

} // namespace evs
