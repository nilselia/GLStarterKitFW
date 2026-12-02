#include "stm32f407/lsm9ds1.hpp"

namespace stm32f407 {

Lsm9ds1::Lsm9ds1(I2c1Bus& bus) noexcept : bus_(bus)
{
    ag_ctx_.write_reg = &Lsm9ds1::write_ag;
    ag_ctx_.read_reg = &Lsm9ds1::read_ag;
    ag_ctx_.handle = &bus_;

    mag_ctx_.write_reg = &Lsm9ds1::write_mag;
    mag_ctx_.read_reg = &Lsm9ds1::read_mag;
    mag_ctx_.handle = &bus_;
}

std::int32_t Lsm9ds1::write_ag(void* handle,
                               std::uint8_t reg,
                               const std::uint8_t* buf,
                               std::uint16_t len)
{
    auto* bus = static_cast<I2c1Bus*>(handle);
    return bus->write_reg(ag_addr_7bit, reg, buf, len) ? 0 : -1;
}

std::int32_t Lsm9ds1::read_ag(void* handle,
                              std::uint8_t reg,
                              std::uint8_t* buf,
                              std::uint16_t len)
{
    auto* bus = static_cast<I2c1Bus*>(handle);
    return bus->read_reg(ag_addr_7bit, reg, buf, len) ? 0 : -1;
}

std::int32_t Lsm9ds1::write_mag(void* handle,
                                std::uint8_t reg,
                                const std::uint8_t* buf,
                                std::uint16_t len)
{
    auto* bus = static_cast<I2c1Bus*>(handle);
    // LSM9DS1 datasheet §5.1.1: magnetometer sub-address MSB (0x80) enables auto-increment.
    const std::uint8_t sub = (len > 1U) ? static_cast<std::uint8_t>(reg | 0x80U) : reg;
    return bus->write_reg(mag_addr_7bit, sub, buf, len) ? 0 : -1;
}

std::int32_t Lsm9ds1::read_mag(void* handle,
                               std::uint8_t reg,
                               std::uint8_t* buf,
                               std::uint16_t len)
{
    auto* bus = static_cast<I2c1Bus*>(handle);
    // LSM9DS1 datasheet §5.1.1: magnetometer sub-address MSB (0x80) enables auto-increment.
    const std::uint8_t sub = (len > 1U) ? static_cast<std::uint8_t>(reg | 0x80U) : reg;
    return bus->read_reg(mag_addr_7bit, sub, buf, len) ? 0 : -1;
}

bool Lsm9ds1::init()
{
    ag_ready_ = false;
    mag_ready_ = false;

    std::uint8_t who_ag = 0U;
    if (lsm9ds1_read_reg(&ag_ctx_, LSM9DS1_WHO_AM_I, &who_ag, 1U) != 0 ||
        who_ag != LSM9DS1_IMU_ID) {
        return false;
    }

    // Enable Block Data Update (no byte tearing) and register auto-increment.
    lsm9ds1_ctrl_reg8_t ctrl8{};
    if (lsm9ds1_read_reg(&ag_ctx_, LSM9DS1_CTRL_REG8, reinterpret_cast<std::uint8_t*>(&ctrl8), 1U) != 0) {
        return false;
    }
    ctrl8.bdu = PROPERTY_ENABLE;
    ctrl8.if_add_inc = PROPERTY_ENABLE;
    if (lsm9ds1_write_reg(&ag_ctx_, LSM9DS1_CTRL_REG8, reinterpret_cast<std::uint8_t*>(&ctrl8), 1U) != 0) {
        return false;
    }

    // +/-8 g accel (0.244 mg/LSB) & +/-245 dps gyro @ 119 Hz for shock & tilt tracking.
    if (lsm9ds1_xl_full_scale_set(&ag_ctx_, LSM9DS1_8g) != 0 ||
        lsm9ds1_gy_full_scale_set(&ag_ctx_, LSM9DS1_245dps) != 0 ||
        lsm9ds1_imu_data_rate_set(&ag_ctx_, LSM9DS1_IMU_119Hz) != 0) {
        return false;
    }
    ag_ready_ = true;

    // Magnetometer (optional degradation if absent): BDU=1, +/-4 gauss @ 20 Hz continuous.
    std::uint8_t who_mag = 0U;
    if (lsm9ds1_read_reg(&mag_ctx_, LSM9DS1_WHO_AM_I_M, &who_mag, 1U) == 0 &&
        who_mag == LSM9DS1_MAG_ID) {
        lsm9ds1_ctrl_reg5_m_t ctrl5_m{};
        const bool bdu_ok =
            lsm9ds1_read_reg(&mag_ctx_,
                             LSM9DS1_CTRL_REG5_M,
                             reinterpret_cast<std::uint8_t*>(&ctrl5_m),
                             1U) == 0 &&
            (ctrl5_m.bdu = PROPERTY_ENABLE,
             lsm9ds1_write_reg(&mag_ctx_,
                               LSM9DS1_CTRL_REG5_M,
                               reinterpret_cast<std::uint8_t*>(&ctrl5_m),
                               1U) == 0);
        if (bdu_ok &&
            lsm9ds1_mag_full_scale_set(&mag_ctx_, LSM9DS1_4Ga) == 0 &&
            lsm9ds1_mag_data_rate_set(&mag_ctx_, LSM9DS1_MAG_UHP_20Hz) == 0) {
            mag_ready_ = true;
        }
    }

    return true;
}

bool Lsm9ds1::read_sample(ImuSample& out, bool read_mag)
{
    if (!ag_ready_) {
        return false;
    }

    std::int16_t raw_xl[3]{0, 0, 0};
    std::int16_t raw_gy[3]{0, 0, 0};
    if (lsm9ds1_acceleration_raw_get(&ag_ctx_, raw_xl) != 0 ||
        lsm9ds1_angular_rate_raw_get(&ag_ctx_, raw_gy) != 0) {
        return false;
    }

    out.accel_raw.ax = raw_xl[0];
    out.accel_raw.ay = raw_xl[1];
    out.accel_raw.az = raw_xl[2];

    out.ax_g = raw_accel_to_g(raw_xl[0]);
    out.ay_g = raw_accel_to_g(raw_xl[1]);
    out.az_g = raw_accel_to_g(raw_xl[2]);

    out.gx_dps = static_cast<float>(raw_gy[0]) * gyro_dps_per_lsb;
    out.gy_dps = static_cast<float>(raw_gy[1]) * gyro_dps_per_lsb;
    out.gz_dps = static_cast<float>(raw_gy[2]) * gyro_dps_per_lsb;

    out.mag_valid = false;
    if (read_mag && mag_ready_) {
        std::int16_t raw_mag[3]{0, 0, 0};
        if (lsm9ds1_magnetic_raw_get(&mag_ctx_, raw_mag) == 0) {
            out.mx_gauss = static_cast<float>(raw_mag[0]) * mag_gauss_per_lsb;
            out.my_gauss = static_cast<float>(raw_mag[1]) * mag_gauss_per_lsb;
            out.mz_gauss = static_cast<float>(raw_mag[2]) * mag_gauss_per_lsb;
            out.mag_valid = true;
        }
    }

    return true;
}

} // namespace stm32f407
