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

std::string read_all(const std::filesystem::path &path) {
    std::ifstream in(path);
    std::stringstream all;
    all << in.rdbuf();
    return all.str();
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

TEST(SensorLog, KeepsAll29BitsOfTheLightCounter) {
    // Below about 6.4 mlx the counter needs more than 27 bits; OpenEB's mask would wrap it.
    const uint32_t big = (1u << 27) + 12345; // t = 1.34 s: about 6.4 mlx
    const auto r       = decode_lifo_status(lifo(big));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.counter, big);
    EXPECT_NEAR(r.lux, 8546.0 / (big / 100.0), 1e-3 * r.lux);
    EXPECT_EQ(decode_lifo_status(lifo(1000) | (1u << 30)).counter, 1000u); // bit 30 is not the counter
}

TEST(SensorLog, RejectsInvalidLightReadings) {
    EXPECT_FALSE(decode_lifo_status(lifo(1000, false)).valid);    // valid bit clear
    EXPECT_FALSE(decode_lifo_status(0xFFFFFFFFu).valid);          // unreachable register (OpenEB returns -1)
    EXPECT_FALSE(decode_lifo_status(lifo(0)).valid);              // empty counter
    EXPECT_FALSE(decode_lifo_status(lifo((1u << 29) - 1)).valid); // saturated counter
}

TEST(SensorLog, DecodesTheTemperatureAdc) {
    const uint32_t done = 1u << 11;
    const auto a        = decode_adc_temperature(done | 500); // 0.190 * 500 - 56 = 39 degC
    ASSERT_TRUE(a.valid);
    EXPECT_EQ(a.code, 500u);
    EXPECT_NEAR(a.celsius, 39.0, 1e-9);
    EXPECT_NEAR(decode_adc_temperature(done | 501).celsius - a.celsius, 0.19, 1e-9); // 0.19 degC steps
    EXPECT_FALSE(decode_adc_temperature(500).valid);         // conversion not done
    EXPECT_FALSE(decode_adc_temperature(0xFFFFFFFFu).valid); // unreachable
    EXPECT_EQ(decode_adc_temperature(done | (1u << 10) | 500).code, 500u); // bit 10 is not the code
}

TEST(SensorLog, DecodesTheDeadTimeCounter) {
    const auto d = decode_refractory((1u << 28) | 4321); // OpenEB: counter / 200 us
    ASSERT_TRUE(d.valid);
    EXPECT_EQ(d.counter, 4321u);
    EXPECT_NEAR(d.us, 21.605, 1e-12);
    EXPECT_EQ(static_cast<int>(d.counter / 200), 21); // OpenEB's whole us
    EXPECT_FALSE(decode_refractory(4321).valid);
    EXPECT_FALSE(decode_refractory(0xFFFFFFFFu).valid);
}

TEST(SensorLog, LogFilesSitNextToTheRecording) {
    const std::filesystem::path rec = std::filesystem::path("D:/data") / "run_1.raw";
    EXPECT_EQ(sensor_log_path(rec, ".lux"), std::filesystem::path("D:/data") / "run_1.lux");
    EXPECT_EQ(sensor_log_path(rec, ".temp"), std::filesystem::path("D:/data") / "run_1.temp");
    EXPECT_EQ(sensor_log_path(rec, ".sensor"), std::filesystem::path("D:/data") / "run_1.sensor");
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
    TemperatureSample s;
    s.hal_celsius = 38;
    s.adc_reg     = (1u << 11) | 500;
    EXPECT_EQ(SensorLogFile::temperature_row(1, 2, 3, s), "1,2,3,38," + std::to_string((1u << 11) | 500) +
                                                              ",500,39.00\n");
    TemperatureSample hal_only;
    hal_only.hal_celsius = 41;
    EXPECT_EQ(SensorLogFile::temperature_row(1, 2, 3, hal_only), "1,2,3,41,,,\n");
    EXPECT_EQ(SensorLogFile::temperature_row(1, 2, 3, TemperatureSample{}), "1,2,3,,,,\n");
}

TEST(SensorLog, SnapshotRowsGiveTheFactoryCodes) {
    SensorSnapshot s;
    s.biases.push_back({"bias_fo", 167, 0x11A10000u | 230u}); // raw code 230: factory code 63
    s.biases.push_back({"bias_hpf", 0, std::nullopt});        // register not read
    s.dead_time_hal_us = 21;
    s.refractory_reg   = (1u << 28) | 4321;
    const auto rows    = SensorLogFile::snapshot_rows("start", 10, 20, s);
    std::istringstream in(rows);
    std::string l1, l2, l3;
    std::getline(in, l1);
    std::getline(in, l2);
    std::getline(in, l3);
    EXPECT_EQ(l1, "start,10,20,bias_fo,167," + std::to_string(0x11A10000u | 230u) + ",230,63,,");
    EXPECT_EQ(l2, "start,10,20,bias_hpf,0,,,,,");
    EXPECT_EQ(l3, "start,10,20,pixel_dead_time,," + std::to_string((1u << 28) | 4321) + ",4321,,21,21.605");

    SensorSnapshot empty;
    EXPECT_EQ(SensorLogFile::snapshot_rows("end", 1, 2, empty), "end,1,2,pixel_dead_time,,,,,,\n");
}

TEST(SensorLog, WritesHeaderAndRows) {
    const auto dir = std::filesystem::temp_directory_path() / "evs_sensor_log_test";
    std::filesystem::create_directories(dir);
    const auto path = dir / "rec.lux";
    {
        SensorLogFile f;
        std::string error;
        ASSERT_TRUE(f.open(path, SensorLogFile::Kind::Light, "test source", &error)) << error;
        LightSample s;
        s.ok  = true;
        s.reg = lifo(1000);
        f.write_light(1, 2, 3, s);
        f.write_light(4, 5, 6, s);
        EXPECT_EQ(f.rows(), 2u);
        f.close();
    }
    const std::string text = read_all(path);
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

    const auto spath = dir / "rec.sensor";
    {
        SensorLogFile f;
        ASSERT_TRUE(f.open(spath, SensorLogFile::Kind::Sensor, "test", nullptr));
        f.write_snapshot("start", 1, 2, SensorSnapshot{});
    }
    EXPECT_NE(read_all(spath).find("when,pc_unix_time_us,camera_time_us,item,offset,register_value,raw_code,"
                                   "factory_code,value,value_fine_us\nstart,1,2,pixel_dead_time"),
              std::string::npos);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
