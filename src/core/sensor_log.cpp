#include "core/sensor_log.h"

#include <cmath>
#include <cstdio>

namespace evs {

LifoReading decode_lifo_status(uint32_t reg) {
    LifoReading r;
    // 0xFFFFFFFF is what OpenEB's register access returns for a register it cannot reach: not a reading.
    if (reg == 0xFFFFFFFFu || !(reg & (1u << 29)))
        return r;
    r.counter = reg & ((1u << 27) - 1);
    if (r.counter == 0 || r.counter == (1u << 27) - 1) // empty or saturated counter
        return r;
    r.valid = true;
    r.t     = r.counter / 100.0;
    r.lux   = std::pow(10.0, 3.5 - std::log10(r.t * 0.37));
    return r;
}

std::filesystem::path sensor_log_path(const std::filesystem::path &recording, const char *extension) {
    auto p = recording;
    p.replace_extension(extension);
    return p;
}

std::string SensorLogFile::light_header(const std::string &source) {
    return "# EventStudio light log: on-chip light monitor of the sensor (OpenEB \"LIFO\"), sampled during the "
           "recording.\n"
           "# Source: " + source + "\n"
           "# pc_unix_time_us: PC clock (us since 1970, UTC); pc_elapsed_us: since the recording started;\n"
           "# camera_time_us: last camera timestamp decoded when the value was read (same time base as the events).\n"
           "# register_value: raw lifo_status register; valid: bit 29; lifo_counter: bits 0-26, inversely "
           "proportional to the light;\n"
           "# t = lifo_counter / 100; lux_sensor = 10^(3.5 - log10(0.37 t)) = 8546 / t, OpenEB's conversion, "
           "valid only for the spectrum the sensor maker assumed:\n"
           "# under another light use 1 / t (proportional to the photocurrent) with a calibration.\n"
           "pc_unix_time_us,pc_elapsed_us,camera_time_us,register_value,valid,lifo_counter,t,lux_sensor\n";
}

std::string SensorLogFile::temperature_header(const std::string &source) {
    return "# EventStudio temperature log: sensor temperature, sampled during the recording.\n"
           "# Source: " + source + "\n"
           "# pc_unix_time_us: PC clock (us since 1970, UTC); pc_elapsed_us: since the recording started;\n"
           "# camera_time_us: last camera timestamp decoded when the value was read (same time base as the events).\n"
           "# temperature_c: whole degrees Celsius as OpenEB returns them (empty when the read failed).\n"
           "pc_unix_time_us,pc_elapsed_us,camera_time_us,temperature_c\n";
}

std::string SensorLogFile::light_row(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                                     const LightSample &s) {
    char buf[256];
    if (s.reg) {
        const auto r = decode_lifo_status(*s.reg);
        if (r.valid)
            std::snprintf(buf, sizeof(buf), "%lld,%lld,%lld,%u,1,%u,%.2f,%.6g\n", static_cast<long long>(pc_unix_us),
                          static_cast<long long>(pc_elapsed_us), static_cast<long long>(camera_us), *s.reg, r.counter,
                          r.t, r.lux);
        else
            std::snprintf(buf, sizeof(buf), "%lld,%lld,%lld,%u,0,,,\n", static_cast<long long>(pc_unix_us),
                          static_cast<long long>(pc_elapsed_us), static_cast<long long>(camera_us), *s.reg);
    } else if (s.hal_lux >= 0) {
        std::snprintf(buf, sizeof(buf), "%lld,%lld,%lld,,1,,,%d\n", static_cast<long long>(pc_unix_us),
                      static_cast<long long>(pc_elapsed_us), static_cast<long long>(camera_us), s.hal_lux);
    } else {
        std::snprintf(buf, sizeof(buf), "%lld,%lld,%lld,,0,,,\n", static_cast<long long>(pc_unix_us),
                      static_cast<long long>(pc_elapsed_us), static_cast<long long>(camera_us));
    }
    return buf;
}

std::string SensorLogFile::temperature_row(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us,
                                           std::int64_t camera_us, std::optional<int> celsius) {
    char buf[128];
    if (celsius)
        std::snprintf(buf, sizeof(buf), "%lld,%lld,%lld,%d\n", static_cast<long long>(pc_unix_us),
                      static_cast<long long>(pc_elapsed_us), static_cast<long long>(camera_us), *celsius);
    else
        std::snprintf(buf, sizeof(buf), "%lld,%lld,%lld,\n", static_cast<long long>(pc_unix_us),
                      static_cast<long long>(pc_elapsed_us), static_cast<long long>(camera_us));
    return buf;
}

bool SensorLogFile::open(const std::filesystem::path &path, const std::string &kind, const std::string &source,
                         std::string *error) {
    close();
    out_.open(path, std::ios::out | std::ios::trunc);
    if (!out_) {
        if (error)
            *error = "Cannot write " + path.u8string();
        return false;
    }
    out_ << (kind == "lux" ? light_header(source) : temperature_header(source));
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
                                      std::optional<int> celsius) {
    if (!out_.is_open())
        return;
    out_ << temperature_row(pc_unix_us, pc_elapsed_us, camera_us, celsius);
    out_.flush();
    ++rows_;
}

} // namespace evs
