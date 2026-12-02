#pragma once

#include <cstdint>

#include "stm32f407/i2c1_bus.hpp"

extern "C" {
#include "lsm9ds1_reg.h"
}

namespace stm32f407 {

// Compact 6-byte packed 3-axis raw accelerometer sample (+/-8 g, 0.244 mg/LSB).
struct __attribute__((packed)) ImuAccelRaw {
    std::int16_t ax;
    std::int16_t ay;
    std::int16_t az;
};
static_assert(sizeof(ImuAccelRaw) == 6U, "ImuAccelRaw must remain exactly 6 bytes");

struct ImuSample {
    ImuAccelRaw accel_raw{};
    float ax_g = 0.0F;
    float ay_g = 0.0F;
    float az_g = 0.0F;
    float gx_dps = 0.0F;
    float gy_dps = 0.0F;
    float gz_dps = 0.0F;
    float mx_gauss = 0.0F;
    float my_gauss = 0.0F;
    float mz_gauss = 0.0F;
    bool mag_valid = false;
};

// Onboard GlobalLogic Starter Kit 9-DoF IMU (LSM9DS1) on shared I2C1:
// - Accel + Gyro: 7-bit 0x6B (WHO_AM_I = 0x68), +/-8 g & +/-245 dps @ 119 Hz
// - Magnetometer: 7-bit 0x1E (WHO_AM_I = 0x3D), +/-4 gauss @ 20 Hz continuous
class Lsm9ds1 {
public:
    static constexpr std::uint8_t ag_addr_7bit = 0x6BU;
    static constexpr std::uint8_t mag_addr_7bit = 0x1EU;
    static constexpr float accel_g_per_lsb = 0.000244F;  // +/-8 g
    static constexpr float gyro_dps_per_lsb = 0.00875F;  // +/-245 dps
    static constexpr float mag_gauss_per_lsb = 0.00014F; // +/-4 gauss

    explicit Lsm9ds1(I2c1Bus& bus) noexcept;

    Lsm9ds1(const Lsm9ds1&) = delete;
    Lsm9ds1& operator=(const Lsm9ds1&) = delete;

    bool init();
    bool is_ready() const noexcept { return ag_ready_; }
    bool is_mag_ready() const noexcept { return mag_ready_; }

    bool read_sample(ImuSample& out, bool read_mag);

    static constexpr float raw_accel_to_g(std::int16_t raw) noexcept
    {
        return static_cast<float>(raw) * accel_g_per_lsb;
    }

private:
    static std::int32_t write_ag(void* handle, std::uint8_t reg, const std::uint8_t* buf, std::uint16_t len);
    static std::int32_t read_ag(void* handle, std::uint8_t reg, std::uint8_t* buf, std::uint16_t len);
    static std::int32_t write_mag(void* handle, std::uint8_t reg, const std::uint8_t* buf, std::uint16_t len);
    static std::int32_t read_mag(void* handle, std::uint8_t reg, std::uint8_t* buf, std::uint16_t len);

    I2c1Bus& bus_;
    stmdev_ctx_t ag_ctx_{};
    stmdev_ctx_t mag_ctx_{};
    bool ag_ready_ = false;
    bool mag_ready_ = false;
};

} // namespace stm32f407
