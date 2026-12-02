#pragma once

#include <cstddef>
#include <cstdint>

#include "stm32f407/lsm9ds1.hpp"

namespace smartbin {

constexpr std::uint32_t bin_state_magic = 0x53424E31U;  // "SBN1"
constexpr std::uint32_t incident_magic = 0x42424F58U;   // "BBOX"
constexpr std::uint32_t state_flash_sector = 0U;
constexpr std::uint32_t incident_first_sector = 1U;
constexpr std::uint32_t incident_sector_slots = 8U;
constexpr std::size_t incident_sample_count = 150U; // 3.0 s @ 50 Hz (2.0 s pre + 1.0 s post)

enum class IncidentType : std::uint8_t {
    NONE = 0U,
    SHOCK_VANDALISM = 1U,
    TIP_OVER = 2U,
    FIRE_OVERHEAT = 3U,
    TAMPER_TEST = 4U,
};

inline const char* incident_type_name(IncidentType type) noexcept
{
    switch (type) {
    case IncidentType::SHOCK_VANDALISM:
        return "SHOCK";
    case IncidentType::TIP_OVER:
        return "TIP_OVER";
    case IncidentType::FIRE_OVERHEAT:
        return "FIRE";
    case IncidentType::TAMPER_TEST:
        return "TAMPER";
    case IncidentType::NONE:
    default:
        return "NONE";
    }
}

// Persisted in SPI NOR Flash Sector 0 with STM32 Hardware CRC-32 protection.
struct __attribute__((packed)) PersistentBinState {
    std::uint32_t magic;
    std::uint16_t version;
    std::uint8_t fill_percent;
    std::uint8_t full_threshold_percent;
    std::uint32_t collection_count;
    std::uint32_t incident_count;
    float pitch_zero_deg;
    float roll_zero_deg;
    std::uint8_t imu_calibrated;
    std::uint8_t reserved[3];
    std::uint32_t crc32; // Hardware CRC-32 over all preceding bytes
};

static_assert(offsetof(PersistentBinState, crc32) % 4U == 0U,
              "PersistentBinState CRC payload must be 4-byte aligned");
static_assert(sizeof(PersistentBinState) <= 4096U,
              "PersistentBinState must fit inside one 4 KB SPI Flash sector");

// Persisted in SPI NOR Flash Sectors 1..8 (rotating black-box ring).
struct __attribute__((packed)) IncidentRecord {
    std::uint32_t magic;
    std::uint32_t event_id;
    std::uint32_t uptime_ms;
    float peak_g;
    float max_tilt_deg;
    std::int16_t temp_tenths_c;
    std::uint8_t fill_percent;
    std::uint8_t incident_type; // IncidentType
    stm32f407::ImuAccelRaw samples[incident_sample_count];
    std::uint32_t crc32; // Hardware CRC-32 over all preceding bytes
};

static_assert(offsetof(IncidentRecord, crc32) % 4U == 0U,
              "IncidentRecord CRC payload must be 4-byte aligned");
static_assert(sizeof(IncidentRecord) <= 4096U,
              "IncidentRecord must fit inside one 4 KB SPI Flash sector");

} // namespace smartbin
