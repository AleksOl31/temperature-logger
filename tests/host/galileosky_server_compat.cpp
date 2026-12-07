#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

#include "galileo/protocol/packet_parser.h"
#include "galileo/protocol/parse_result.h"
#include "galileo/protocol/telemetry_parser.h"

namespace {
constexpr std::byte B(uint8_t value) { return static_cast<std::byte>(value); }
}

int main() {
  constexpr std::array packet{
      B(0x01),B(0x54),B(0x00),B(0x03),
      B('6'),B('6'),B('5'),B('4'),B('7'),B('8'),B('8'),B('1'),B('7'),B('3'),B('0'),B('6'),B('1'),B('6'),B('4'),
      B(0x20),B(0xff),B(0x60),B(0x0d),B(0x6b),B(0xfe),B(0x3c),B(0x00),
      B(0x01),B(0x00),B(0x84),B(0xea),B(0xff),B(0xff), B(0x02),B(0x00),B(0xff),B(0xff),B(0xff),B(0xff),
      B(0x03),B(0x00),B(0x00),B(0x00),B(0x00),B(0x00), B(0x04),B(0x00),B(0xf6),B(0x09),B(0x00),B(0x00),
      B(0x05),B(0x00),B(0x10),B(0x27),B(0x00),B(0x00), B(0x06),B(0x00),B(0xd4),B(0x30),B(0x00),B(0x00),
      B(0x07),B(0x00),B(0x2e),B(0xfb),B(0xff),B(0xff), B(0x08),B(0x00),B(0x01),B(0x00),B(0x00),B(0x00),
      B(0x09),B(0x00),B(0x2a),B(0x00),B(0x00),B(0x00), B(0x0a),B(0x00),B(0xff),B(0x7f),B(0x00),B(0x00),
      B(0xb1),B(0xcb)};
  constexpr std::array<int32_t, 10> expected{-5500,-1,0,2550,10000,12500,-1234,1,42,32767};
  const galileo::protocol::PacketParser packet_parser;
  const auto packet_result = packet_parser.Parse(packet);
  assert(packet_result.status == galileo::protocol::ParseStatus::kOk);
  assert(packet_result.consumed_bytes == packet.size());
  const galileo::protocol::TelemetryParser telemetry_parser;
  const auto telemetry_result = telemetry_parser.Parse(packet_result.packet.payload);
  assert(telemetry_result.status == galileo::protocol::ParseStatus::kOk);
  assert(telemetry_result.record.imei.has_value());
  assert(telemetry_result.record.imei->View() == "665478817306164");
  assert(telemetry_result.record.timestamp.has_value());
  assert(telemetry_result.record.timestamp->unix_seconds == UINT32_C(1796038911));
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto value = telemetry_result.record.modbus_values[i];
    assert(value.has_value() && value->raw_value == expected[i]);
  }
  return 0;
}
