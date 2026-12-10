#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/sensor_log.h"

using namespace evs;

namespace {
uint32_t lifo(uint32_t counter, bool valid = true) {
    return (valid ? (1u << 29) : 0u) | counter;
}
} // namespace

TEST(SensorLog, DecodesTheLightMonitorLikeOpenEB) {
    // OpenEB: t = counter / 100, lux = 10^(3.5 - log10(0.37 t)) = 8546 / t.
    const auto r = decode_lifo_status(lifo(8'546'000)); // t = 85460: 0.1 lux
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.counter, 8'546'000u);
    EXPECT_DOUBLE_EQ(r.t, 85'460.0);
    EXPECT_NEAR(r.lux, std::pow(10.0, 3.5) / (0.37 * 85'460.0), 1e-12);
    EXPECT_NEAR(r.lux, 0.1, 1e-4);
}

TEST(SensorLog, LuxIsInverselyProportionalToTheCounter) {
    const auto a = decode_lifo_status(lifo(1000));
    const auto b = decode_lifo_status(lifo(2000));
    ASSERT_TRUE(a.valid && b.valid);
    EXPECT_NEAR(a.lux / b.lux, 2.0, 1e-12);
}

TEST(SensorLog, RejectsInvalidReadings) {
    EXPECT_FALSE(decode_lifo_status(lifo(1000, false)).valid);   // valid bit clear
    EXPECT_FALSE(decode_lifo_status(0xFFFFFFFFu).valid);         // unreachable register (OpenEB returns -1)
    EXPECT_FALSE(decode_lifo_status(lifo(0)).valid);             // empty counter
    EXPECT_FALSE(decode_lifo_status(lifo((1u << 27) - 1)).valid); // saturated counter
    EXPECT_EQ(decode_lifo_status(lifo(1000) | (1u << 28)).counter, 1000u); // bits above 26 are not the counter
}

TEST(SensorLog, LogFilesSitNextToTheRecording) {
    const std::filesystem::path rec = std::filesystem::path("D:/data") / "run_1.raw";
    EXPECT_EQ(sensor_log_path(rec, ".lux"), std::filesystem::path("D:/data") / "run_1.lux");
    EXPECT_EQ(sensor_log_path(rec, ".temp"), std::filesystem::path("D:/data") / "run_1.temp");
}

TEST(SensorLog, LightRowsFromTheRegisterAndFromTheFallback) {
    LightSample reg;
    reg.ok  = true;
    reg.reg = lifo(85'460); // t = 854.6: 10 lux
    const auto row = SensorLogFile::light_row(1'700'000'000'000'000, 500'000, 123'456, reg);
    std::istringstream in(row);
    std::string f[8];
    for (auto &x : f)
        std::getline(in, x, ',');
    EXPECT_EQ(f[0], "1700000000000000");
    EXPECT_EQ(f[1], "500000");
    EXPECT_EQ(f[2], "123456");
    EXPECT_EQ(f[3], std::to_string(lifo(85'460)));
    EXPECT_EQ(f[4], "1");
    EXPECT_EQ(f[5], "85460");
    EXPECT_EQ(f[6], "854.60");
    EXPECT_NEAR(std::stod(f[7]), 10.0, 1e-3);

    LightSample bad;
    bad.ok  = true;
    bad.reg = lifo(1000, false);
    EXPECT_EQ(SensorLogFile::light_row(1, 2, 3, bad), "1,2,3," + std::to_string(lifo(1000, false)) + ",0,,,\n");

    LightSample hal;
    hal.ok      = true;
    hal.hal_lux = 12;
    EXPECT_EQ(SensorLogFile::light_row(1, 2, 3, hal), "1,2,3,,1,,,12\n");

    EXPECT_EQ(SensorLogFile::light_row(1, 2, 3, LightSample{}), "1,2,3,,0,,,\n");
}

TEST(SensorLog, TemperatureRows) {
    EXPECT_EQ(SensorLogFile::temperature_row(1, 2, 3, 41), "1,2,3,41\n");
    EXPECT_EQ(SensorLogFile::temperature_row(1, 2, 3, std::nullopt), "1,2,3,\n");
}

TEST(SensorLog, WritesHeaderAndRows) {
    const auto dir = std::filesystem::temp_directory_path() / "evs_sensor_log_test";
    std::filesystem::create_directories(dir);
    const auto path = dir / "rec.lux";
    {
        SensorLogFile f;
        std::string error;
        ASSERT_TRUE(f.open(path, "lux", "test source", &error)) << error;
        LightSample s;
        s.ok  = true;
        s.reg = lifo(1000);
        f.write_light(1, 2, 3, s);
        f.write_light(4, 5, 6, s);
        EXPECT_EQ(f.rows(), 2u);
        f.close();
    }
    std::string text;
    {
        std::ifstream in(path);
        std::stringstream all;
        all << in.rdbuf();
        text = all.str();
    } // closed before the folder is removed
    std::istringstream lines(text);
    std::string line, header;
    int rows = 0;
    while (std::getline(lines, line)) {
        if (line.rfind("#", 0) == 0)
            continue;
        if (header.empty())
            header = line;
        else
            ++rows;
    }
    EXPECT_EQ(header, "pc_unix_time_us,pc_elapsed_us,camera_time_us,register_value,valid,lifo_counter,t,lux_sensor");
    EXPECT_EQ(rows, 2);
    EXPECT_NE(text.find("# Source: test source"), std::string::npos);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
