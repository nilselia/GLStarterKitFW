#pragma once

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace smartbin {

enum class RemoteAction : std::uint8_t {
    NONE,
    EMPTY_BIN,
    LOCK_LID,
    UNLOCK_LID,
    AUTO_LID,
    SET_THRESHOLD,
    READ_INCIDENT,
    CALIBRATE_IMU,
    TAMPER_TEST,
    CLEAR_ALERTS,
};

struct ParsedCommand {
    RemoteAction action = RemoteAction::NONE;
    std::uint8_t value = 0U;
};

inline bool payload_contains_ci(const char* payload, std::size_t length, const char* needle) noexcept
{
    const std::size_t needle_len = std::strlen(needle);
    if (payload == nullptr || needle_len == 0U || length < needle_len) {
        return false;
    }
    for (std::size_t i = 0U; i + needle_len <= length; ++i) {
        bool match = true;
        for (std::size_t j = 0U; j < needle_len; ++j) {
            const auto a = static_cast<unsigned char>(payload[i + j]);
            const auto b = static_cast<unsigned char>(needle[j]);
            if (std::tolower(a) != std::tolower(b)) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

inline bool extract_uint8_after(const char* payload,
                                std::size_t length,
                                const char* key,
                                std::uint8_t& out) noexcept
{
    const std::size_t key_len = std::strlen(key);
    if (payload == nullptr || key_len == 0U || length < key_len) {
        return false;
    }
    for (std::size_t i = 0U; i + key_len <= length; ++i) {
        bool match = true;
        for (std::size_t j = 0U; j < key_len; ++j) {
            if (std::tolower(static_cast<unsigned char>(payload[i + j])) !=
                std::tolower(static_cast<unsigned char>(key[j]))) {
                match = false;
                break;
            }
        }
        if (!match) {
            continue;
        }
        std::size_t pos = i + key_len;
        while (pos < length && (payload[pos] == ' ' || payload[pos] == ':' ||
                                payload[pos] == '=' || payload[pos] == '"')) {
            ++pos;
        }
        if (pos >= length || !std::isdigit(static_cast<unsigned char>(payload[pos]))) {
            return false;
        }
        unsigned acc = 0U;
        while (pos < length && std::isdigit(static_cast<unsigned char>(payload[pos]))) {
            acc = (acc * 10U) + static_cast<unsigned>(payload[pos] - '0');
            if (acc > 255U) {
                return false;
            }
            ++pos;
        }
        out = static_cast<std::uint8_t>(acc);
        return true;
    }
    return false;
}

// Parses both JSON payloads (e.g. {"action":"set_threshold","value":75})
// and plain-text CLI payloads (e.g. "empty", "lock", "threshold:75").
inline ParsedCommand parse_remote_command(const char* payload, std::size_t length) noexcept
{
    ParsedCommand cmd{};
    if (payload == nullptr || length == 0U) {
        return cmd;
    }

    if (payload_contains_ci(payload, length, "set_threshold") ||
        payload_contains_ci(payload, length, "threshold")) {
        std::uint8_t val = 0U;
        if (extract_uint8_after(payload, length, "value", val) ||
            extract_uint8_after(payload, length, "threshold", val)) {
            cmd.action = RemoteAction::SET_THRESHOLD;
            cmd.value = val;
            return cmd;
        }
    }

    if (payload_contains_ci(payload, length, "tamper")) {
        cmd.action = RemoteAction::TAMPER_TEST;
    } else if (payload_contains_ci(payload, length, "read_incident") ||
               payload_contains_ci(payload, length, "read_flash") ||
               payload_contains_ci(payload, length, "blackbox")) {
        cmd.action = RemoteAction::READ_INCIDENT;
    } else if (payload_contains_ci(payload, length, "calibrate")) {
        cmd.action = RemoteAction::CALIBRATE_IMU;
    } else if (payload_contains_ci(payload, length, "clear_alerts") ||
               payload_contains_ci(payload, length, "clear")) {
        cmd.action = RemoteAction::CLEAR_ALERTS;
    } else if (payload_contains_ci(payload, length, "empty") ||
               payload_contains_ci(payload, length, "reset")) {
        cmd.action = RemoteAction::EMPTY_BIN;
    } else if (payload_contains_ci(payload, length, "auto")) {
        cmd.action = RemoteAction::AUTO_LID;
    } else if (payload_contains_ci(payload, length, "unlock")) {
        cmd.action = RemoteAction::UNLOCK_LID;
    } else if (payload_contains_ci(payload, length, "lock")) {
        cmd.action = RemoteAction::LOCK_LID;
    }

    return cmd;
}

} // namespace smartbin
