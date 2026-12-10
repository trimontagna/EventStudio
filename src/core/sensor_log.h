#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace evs {

// Sensor monitoring registers of the IMX636 (and Gen4.1), as named in OpenEB's register map. Reading them changes
// nothing on the sensor and adds nothing to the event stream. All clocks below are 100 MHz.
//
// Light monitor, which OpenEB calls the "LIFO" (register lifo_status): fed by a mirror of the photocurrent, switched
// on when OpenEB opens the camera, then running on its own. Field lifo_ton (bits 0-28) is the time of one
// measurement cycle in clock ticks, inversely proportional to the light; bit 29 says it is valid.
// OpenEB (TzImx636::get_illumination) keeps only bits 0-26 and converts with t = ticks / 100 (us),
// lux = 10^(3.5 - log10(0.37 t)) = 8546 / t. Its 27-bit mask wraps below about 6.4 mlx; here all 29 bits are kept.
// That lux assumes the spectrum the sensor maker calibrated with: under another light (e.g. a 450 nm laser) only
// the counter, proportional to the photocurrent, is meaningful until calibrated.
struct LifoReading {
    bool valid       = false;
    uint32_t counter = 0;
    double t         = 0; // counter / 100, us
    double lux       = 0; // OpenEB / sensor maker's lux, 0 when not valid
};
LifoReading decode_lifo_status(uint32_t reg);

// Temperature ADC (register adc_status, read after OpenEB's get_temperature() ran a conversion): field adc_dac_dyn
// (bits 0-9) is the code, adc_done_dyn (bit 11) says the conversion finished. OpenEB: degC = 0.190 * code - 56,
// returned as a whole number; the code gives steps of 0.19 degC.
struct AdcTemperature {
    bool valid    = false;
    uint32_t code = 0;
    double celsius = 0;
};
AdcTemperature decode_adc_temperature(uint32_t reg);

// Pixel dead time measured by the chip (register refractory_ctrl, after OpenEB's get_pixel_dead_time()): field
// refr_counter (bits 0-27), refr_valid (bit 28). OpenEB returns counter / 200 as whole us.
struct DeadTimeReading {
    bool valid       = false;
    uint32_t counter = 0;
    double us        = 0;
};
DeadTimeReading decode_refractory(uint32_t reg);

// Bias DAC code (register bias/<name>, field idac_ctl, bits 0-7). OpenEB reports a bias as code - factory code.
inline uint32_t bias_code(uint32_t reg) { return reg & 0xFFu; }

// Logs written next to a recording: <recording stem>.lux, .temp, .sensor.
// Text files: '#' comment lines describing the columns, then one header line and comma-separated rows.
std::filesystem::path sensor_log_path(const std::filesystem::path &recording, const char *extension);

// What the light log read: the raw register (preferred) or, when the register is not reachable, OpenEB's
// get_illumination() (whole lux only).
struct LightSample {
    bool ok                      = false;
    std::optional<uint32_t> reg; // raw lifo_status value
    int hal_lux                  = -1; // get_illumination() fallback
};

// What the temperature log read: OpenEB's whole degrees and, when reachable, the raw ADC status register.
struct TemperatureSample {
    std::optional<int> hal_celsius;
    std::optional<uint32_t> adc_reg;
};

// One bias at one moment: the offset OpenEB reports (as in .bias files) and the raw register when reachable.
struct BiasCode {
    std::string name;
    int offset = 0;
    std::optional<uint32_t> reg;
};

// The sensor's state read at the start or the end of a recording (.sensor file).
struct SensorSnapshot {
    std::vector<BiasCode> biases;
    std::optional<int> dead_time_hal_us;      // get_pixel_dead_time()
    std::optional<uint32_t> refractory_reg;   // raw refractory_ctrl after that call
};

class SensorLogFile {
public:
    enum class Kind { Light, Temperature, Sensor };
    // source: one line describing where the values come from (written as a comment).
    bool open(const std::filesystem::path &path, Kind kind, const std::string &source, std::string *error);
    void close();
    bool is_open() const { return out_.is_open(); }
    const std::filesystem::path &path() const { return path_; }
    uint64_t rows() const { return rows_; }

    // pc_unix_us: PC system clock (us since 1970, UTC); pc_elapsed_us: since the recording started;
    // camera_us: last camera timestamp decoded when the value was read (aligns the row with the events).
    void write_light(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                     const LightSample &s);
    void write_temperature(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                           const TemperatureSample &s);
    // when: "start" or "end".
    void write_snapshot(const char *when, std::int64_t pc_unix_us, std::int64_t camera_us, const SensorSnapshot &s);

    // Header and row text (also used by the tests).
    static std::string light_header(const std::string &source);
    static std::string temperature_header(const std::string &source);
    static std::string sensor_header(const std::string &source);
    static std::string light_row(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                                 const LightSample &s);
    static std::string temperature_row(std::int64_t pc_unix_us, std::int64_t pc_elapsed_us, std::int64_t camera_us,
                                       const TemperatureSample &s);
    static std::string snapshot_rows(const char *when, std::int64_t pc_unix_us, std::int64_t camera_us,
                                     const SensorSnapshot &s);

private:
    std::ofstream out_;
    std::filesystem::path path_;
    uint64_t rows_ = 0;
};

} // namespace evs
