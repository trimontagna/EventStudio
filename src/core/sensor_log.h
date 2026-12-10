#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace evs {

// On-chip light monitor of the IMX636 (and Gen4.1), which OpenEB calls the "LIFO". OpenEB switches it on when it
// opens the camera; it runs on its own and keeps a counter that is inversely proportional to the light. Reading
// its status register changes nothing on the sensor and adds nothing to the event stream.
//   bit 29: counter valid; bits 0-26: counter.
// OpenEB's conversion (TzImx636::get_illumination): t = counter / 100, lux = 10^(3.5 - log10(0.37 t)) = 8546 / t.
// That lux assumes the spectrum the sensor maker calibrated it with: under another light (e.g. a 450 nm laser) only
// the counter, proportional to the photocurrent, is meaningful until calibrated.
struct LifoReading {
    bool valid       = false;
    uint32_t counter = 0;
    double t         = 0;   // counter / 100 (OpenEB's unit, us if the counter clock is 100 MHz)
    double lux       = 0;   // OpenEB / sensor maker's lux, 0 when not valid
};

LifoReading decode_lifo_status(uint32_t reg);

// Light (.lux) and temperature (.temp) logs written next to a recording: <recording stem>.lux / .temp.
// Text files: '#' comment lines describing the columns, then one header line and comma-separated rows.
std::filesystem::path sensor_log_path(const std::filesystem::path &recording, const char *extension);

// What the light log read: the raw register (preferred) or, when the register is not reachable, OpenEB's
// get_illumination() (whole lux only).
struct LightSample {
    bool ok                       = false;
    std::optional<uint32_t> reg;  // raw lifo_status value
    int hal_lux                   = -1; // get_illumination() fallback
};

class SensorLogFile {
public:
    // kind: "lux" or "temp". source: one line describing where the values come from (written as a comment).
    bool open(const std::filesystem::path &path, const std::string &kind, const std::string &source,
              std::string *error);
    void close();
    bool is_open() const { return out_.is_open(); }
    const std::filesystem::path &path() const { return path_; }
    uint64_t rows() const { return rows_; }

    // pc_unix_us: PC system clock (us since 1970, UTC); pc_elapsed_us: since the recording started;
    // camera_us: last camera timestamp decoded when the value was read (aligns the row with the events).
    void write_light(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                     const LightSample &s);
    void write_temperature(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                           std::optional<int> celsius);

    // Header and row text (also used by the tests).
    static std::string light_header(const std::string &source);
    static std::string temperature_header(const std::string &source);
    static std::string light_row(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                                 const LightSample &s);
    static std::string temperature_row(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                                       std::optional<int> celsius);

private:
    std::ofstream out_;
    std::filesystem::path path_;
    uint64_t rows_ = 0;
};

} // namespace evs
