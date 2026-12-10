#include "core/sensor_log.h"

#include <cmath>
#include <cstdio>

namespace evs {

namespace {
// 0xFFFFFFFF is what OpenEB's register access returns for a register it cannot reach: not a reading.
constexpr uint32_t kUnreachable = 0xFFFFFFFFu;

std::string times(std::int64_t a, std::int64_t b, std::int64_t c) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%lld,%lld,%lld", static_cast<long long>(a), static_cast<long long>(b),
                  static_cast<long long>(c));
    return buf;
}
} // namespace

LifoReading decode_lifo_status(uint32_t reg) {
    LifoReading r;
    if (reg == kUnreachable || !(reg & (1u << 29)))
        return r;
    constexpr uint32_t mask = (1u << 29) - 1;
    r.counter = reg & mask;
    if (r.counter == 0 || r.counter == mask) // empty or saturated counter
        return r;
    r.valid = true;
    r.t     = r.counter / 100.0;
    r.lux   = std::pow(10.0, 3.5 - std::log10(r.t * 0.37));
    return r;
}

AdcTemperature decode_adc_temperature(uint32_t reg) {
    AdcTemperature a;
    if (reg == kUnreachable || !(reg & (1u << 11)))
        return a;
    a.valid   = true;
    a.code    = reg & 0x3FFu;
    a.celsius = 0.190 * a.code - 56.0;
    return a;
}

DeadTimeReading decode_refractory(uint32_t reg) {
    DeadTimeReading d;
    if (reg == kUnreachable || !(reg & (1u << 28)))
        return d;
    d.counter = reg & ((1u << 28) - 1);
    d.valid   = true;
    d.us      = d.counter / 200.0;
    return d;
}

std::filesystem::path sensor_log_path(const std::filesystem::path &recording, const char *extension) {
    auto p = recording;
    p.replace_extension(extension);
    return p;
}

static const char *kTimeColumns =
    "# pc_unix_time_us: PC clock (us since 1970, UTC); pc_elapsed_us: since the recording started;\n"
    "# camera_time_us: last camera timestamp decoded when the value was read (same time base as the events).\n";

std::string SensorLogFile::light_header(const std::string &source) {
    return std::string("# EventStudio light log: on-chip light monitor of the sensor (OpenEB \"LIFO\"), sampled "
                       "during the recording.\n"
                       "# Source: ") +
           source + "\n" + kTimeColumns +
           "# register_value: raw lifo_status register; valid: bit 29; lifo_counter: bits 0-28 (cycle time in 100 MHz "
           "ticks), inversely proportional to the light;\n"
           "# t = lifo_counter / 100 (us); lux_sensor = 10^(3.5 - log10(0.37 t)) = 8546 / t, OpenEB's conversion, "
           "valid only for the spectrum the sensor maker assumed:\n"
           "# under another light use 1 / t (proportional to the photocurrent) with a calibration. "
           "(OpenEB itself keeps bits 0-26 only, which wraps below about 6.4 mlx.)\n"
           "pc_unix_time_us,pc_elapsed_us,camera_time_us,register_value,valid,lifo_counter,t,lux_sensor\n";
}

std::string SensorLogFile::temperature_header(const std::string &source) {
    return std::string("# EventStudio temperature log: sensor temperature, sampled during the recording.\n"
                       "# Source: ") +
           source + "\n" + kTimeColumns +
           "# temperature_c: whole degrees Celsius as OpenEB returns them (get_temperature);\n"
           "# adc_status: raw ADC status register read right after; adc_code: bits 0-9 (empty when bit 11, done, is "
           "clear); temperature_adc_c = 0.190 * adc_code - 56 (OpenEB's formula, steps of 0.19 degC).\n"
           "pc_unix_time_us,pc_elapsed_us,camera_time_us,temperature_c,adc_status,adc_code,temperature_adc_c\n";
}

std::string SensorLogFile::sensor_header(const std::string &source) {
    return std::string("# EventStudio sensor info: read at the start and at the end of the recording.\n"
                       "# Source: ") +
           source +
           "\n"
           "# when: start / end; pc_unix_time_us: PC clock (us since 1970, UTC); camera_time_us: last camera "
           "timestamp decoded.\n"
           "# Bias rows (item = bias name): offset as OpenEB reports it and .bias files store it; register_value: raw "
           "bias/<name> register;\n"
           "#   raw_code: its DAC code (bits 0-7); factory_code = raw_code - offset (this camera's code for offset 0).\n"
           "# pixel_dead_time row: the chip's own refractory measurement (get_pixel_dead_time, presumably a replica "
           "circuit); offset column empty;\n"
           "#   value: OpenEB's whole us; register_value: raw refractory_ctrl; raw_code: refr_counter (bits 0-27, "
           "100 MHz); value_fine_us = refr_counter / 200.\n"
           "when,pc_unix_time_us,camera_time_us,item,offset,register_value,raw_code,factory_code,value,"
           "value_fine_us\n";
}

std::string SensorLogFile::light_row(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                                     const LightSample &s) {
    char buf[160];
    const std::string t = times(pc_unix_us, pc_elapsed_us, camera_us);
    if (s.reg) {
        const auto r = decode_lifo_status(*s.reg);
        if (r.valid)
            std::snprintf(buf, sizeof(buf), ",%u,1,%u,%.2f,%.6g\n", *s.reg, r.counter, r.t, r.lux);
        else
            std::snprintf(buf, sizeof(buf), ",%u,0,,,\n", *s.reg);
    } else if (s.hal_lux >= 0) {
        std::snprintf(buf, sizeof(buf), ",,1,,,%d\n", s.hal_lux);
    } else {
        std::snprintf(buf, sizeof(buf), ",,0,,,\n");
    }
    return t + buf;
}

std::string SensorLogFile::temperature_row(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us,
                                           std::int64_t camera_us, const TemperatureSample &s) {
    std::string row = times(pc_unix_us, pc_elapsed_us, camera_us) + ",";
    if (s.hal_celsius)
        row += std::to_string(*s.hal_celsius);
    row += ",";
    if (s.adc_reg) {
        row += std::to_string(*s.adc_reg);
        const auto a = decode_adc_temperature(*s.adc_reg);
        if (a.valid) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), ",%u,%.2f", a.code, a.celsius);
            row += buf;
        } else {
            row += ",,";
        }
    } else {
        row += ",,";
    }
    return row + "\n";
}

std::string SensorLogFile::snapshot_rows(const char *when, std::int64_t pc_unix_us, std::int64_t camera_us,
                                         const SensorSnapshot &s) {
    std::string out;
    char buf[256];
    for (const auto &b : s.biases) {
        if (b.reg && *b.reg != kUnreachable) {
            const uint32_t code = bias_code(*b.reg);
            std::snprintf(buf, sizeof(buf), "%s,%lld,%lld,%s,%d,%u,%u,%d,,\n", when, static_cast<long long>(pc_unix_us),
                          static_cast<long long>(camera_us), b.name.c_str(), b.offset, *b.reg, code,
                          static_cast<int>(code) - b.offset);
        } else {
            std::snprintf(buf, sizeof(buf), "%s,%lld,%lld,%s,%d,,,,,\n", when, static_cast<long long>(pc_unix_us),
                          static_cast<long long>(camera_us), b.name.c_str(), b.offset);
        }
        out += buf;
    }
    std::string value = s.dead_time_hal_us ? std::to_string(*s.dead_time_hal_us) : std::string();
    std::string reg, code, fine;
    if (s.refractory_reg) {
        reg            = std::to_string(*s.refractory_reg);
        const auto d   = decode_refractory(*s.refractory_reg);
        if (d.valid) {
            code = std::to_string(d.counter);
            std::snprintf(buf, sizeof(buf), "%.3f", d.us);
            fine = buf;
        }
    }
    std::snprintf(buf, sizeof(buf), "%s,%lld,%lld,pixel_dead_time,,%s,%s,,%s,%s\n", when,
                  static_cast<long long>(pc_unix_us), static_cast<long long>(camera_us), reg.c_str(), code.c_str(),
                  value.c_str(), fine.c_str());
    out += buf;
    return out;
}

bool SensorLogFile::open(const std::filesystem::path &path, Kind kind, const std::string &source,
                         std::string *error) {
    close();
    out_.open(path, std::ios::out | std::ios::trunc);
    if (!out_) {
        if (error)
            *error = "Cannot write " + path.u8string();
        return false;
    }
    out_ << (kind == Kind::Light ? light_header(source) :
             kind == Kind::Temperature ? temperature_header(source) : sensor_header(source));
    path_ = path;
    rows_ = 0;
    return true;
}

void SensorLogFile::close() {
    if (out_.is_open())
        out_.close();
}

void SensorLogFile::write_light(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                                const LightSample &s) {
    if (!out_.is_open())
        return;
    out_ << light_row(pc_unix_us, pc_elapsed_us, camera_us, s);
    out_.flush(); // keeps what was logged if the app stops abnormally
    ++rows_;
}

void SensorLogFile::write_temperature(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                                      const TemperatureSample &s) {
    if (!out_.is_open())
        return;
    out_ << temperature_row(pc_unix_us, pc_elapsed_us, camera_us, s);
    out_.flush();
    ++rows_;
}

void SensorLogFile::write_snapshot(const char *when, std::int64_t pc_unix_us, std::int64_t camera_us,
                                   const SensorSnapshot &s) {
    if (!out_.is_open())
        return;
    out_ << snapshot_rows(when, pc_unix_us, camera_us, s);
    out_.flush();
    ++rows_;
}

} // namespace evs
