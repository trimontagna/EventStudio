#include <gtest/gtest.h>

#include "core/value_history.h"

using namespace evs;

TEST(ValueHistory, KeepsTheSamplesOfTheWindow) {
    ValueHistory h(10'000'000); // 10 s
    EXPECT_TRUE(h.empty());
    for (int i = 0; i <= 20; ++i)
        h.add(i, i * 1'000'000LL); // one sample per second, values 0..20
    const auto v = h.values(20'000'000);
    ASSERT_EQ(v.size(), 11u); // 10 s window ending at 20 s: samples 10..20
    EXPECT_FLOAT_EQ(v.front(), 10.f);
    EXPECT_FLOAT_EQ(v.back(), 20.f);
    EXPECT_DOUBLE_EQ(h.last(), 20.0);
    EXPECT_EQ(h.last_time(), 20'000'000);
}

TEST(ValueHistory, RangeOverTheWindow) {
    ValueHistory h(5'000'000);
    h.add(100, 0); // falls out of the window
    h.add(3, 6'000'000);
    h.add(-1, 7'000'000);
    h.add(2, 8'000'000);
    double lo = 0, hi = 0;
    ASSERT_TRUE(h.range(8'000'000, lo, hi));
    EXPECT_DOUBLE_EQ(lo, -1.0);
    EXPECT_DOUBLE_EQ(hi, 3.0);
    EXPECT_FALSE(h.range(20'000'000, lo, hi)); // nothing within 5 s of 20 s
}

TEST(ValueHistory, Reset) {
    ValueHistory h;
    h.add(1, 0);
    h.reset();
    EXPECT_TRUE(h.empty());
    EXPECT_TRUE(h.values(0).empty());
}
