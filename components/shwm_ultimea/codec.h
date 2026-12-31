#ifndef SHWM_ULTIMEA_CODEC_H
#define SHWM_ULTIMEA_CODEC_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace shwm::ultimea {

enum class Direction : uint8_t { request = 0xaa, response = 0xbb };
enum class DecodeError { none, truncated, marker, length, checksum };

struct Frame {
    Direction direction;
    uint8_t group;
    uint8_t command;
    std::vector<uint8_t> payload;
};

inline uint8_t checksum(uint8_t group, uint8_t command, const uint8_t* payload, std::size_t count) {
    unsigned sum = 0xaa + group + command;
    for (std::size_t i = 0; i < count; ++i) sum += payload[i];
    return static_cast<uint8_t>(sum);
}

// This offline codec owns no BLE connection, permissions or model capability policy.
inline bool encode(const Frame& frame, std::vector<uint8_t>& output) {
    const auto size = frame.payload.size();
    if (size > 65535 || (frame.direction != Direction::request && frame.direction != Direction::response)) return false;
    output = {static_cast<uint8_t>(frame.direction), static_cast<uint8_t>(size),
              static_cast<uint8_t>(size >> 8), frame.group, frame.command};
    output.insert(output.end(), frame.payload.begin(), frame.payload.end());
    output.push_back(checksum(frame.group, frame.command, frame.payload.data(), size));
    return true;
}

inline DecodeError decode(const uint8_t* data, std::size_t size, Frame& output) {
    if (!data || size < 6) return DecodeError::truncated;
    if (data[0] != 0xaa && data[0] != 0xbb) return DecodeError::marker;
    const auto length = std::size_t(data[1]) | (std::size_t(data[2]) << 8);
    if (length != size - 6) return DecodeError::length;
    if (checksum(data[3], data[4], data + 5, length) != data[size - 1]) return DecodeError::checksum;
    output = {static_cast<Direction>(data[0]), data[3], data[4], {data + 5, data + 5 + length}};
    return DecodeError::none;
}

// Physically observed A30 V49 protocol 1 custom profiles. Raw units retained.
inline constexpr std::array<uint16_t, 10> a30_frequencies{31,62,125,250,500,1000,2000,4000,8000,16000};

struct A30EqCurve {
    uint8_t profile;
    std::array<int16_t, 10> gain;
};

inline bool valid_curve(const A30EqCurve& curve) {
    if (curve.profile != 7 && curve.profile != 8) return false;
    for (const auto raw : curve.gain) if (raw < -60 || raw > 60) return false;
    return true;
}

inline bool encode_a30_eq(const A30EqCurve& curve, std::vector<uint8_t>& payload) {
    if (!valid_curve(curve)) return false;
    payload = {curve.profile};
    for (std::size_t i = 0; i < curve.gain.size(); ++i) {
        const auto frequency = a30_frequencies[i];
        const auto raw = static_cast<uint16_t>(curve.gain[i]);
        payload.insert(payload.end(), {static_cast<uint8_t>(frequency), static_cast<uint8_t>(frequency >> 8),
                                       static_cast<uint8_t>(raw), static_cast<uint8_t>(raw >> 8)});
    }
    return true;
}

inline bool decode_a30_eq(const Frame& frame, A30EqCurve& curve) {
    const bool eq_read = frame.direction == Direction::response && frame.group == 1 && frame.command == 8;
    const bool eq_write = frame.group == 2 && frame.command == 4;
    if ((!eq_read && !eq_write) || frame.payload.size() != 41) return false;
    A30EqCurve decoded{frame.payload[0], {}};
    for (std::size_t i = 0; i < decoded.gain.size(); ++i) {
        const auto pos = 1 + i * 4;
        const auto frequency = unsigned(frame.payload[pos]) | (unsigned(frame.payload[pos + 1]) << 8);
        const auto raw = int(frame.payload[pos + 2]) | (int(frame.payload[pos + 3]) << 8);
        if (frequency != a30_frequencies[i]) return false;
        decoded.gain[i] = static_cast<int16_t>(raw >= 32768 ? raw - 65536 : raw);
    }
    if (!valid_curve(decoded)) return false;
    curve = decoded;
    return true;
}

} // namespace shwm::ultimea
#endif
