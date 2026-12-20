#ifndef MS_BINXML_INTERNAL_HPP
#define MS_BINXML_INTERNAL_HPP

#include "binxml.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace binxml::detail {

inline const std::string xmlns_uri = "http://www.w3.org/2000/xmlns/";
inline constexpr std::array<std::size_t, 8> katmai_time_length = {3, 3, 3, 4, 4, 5, 5, 5};

[[noreturn]] inline void fail(const std::string& message) {
  throw error(message);
}

inline std::string hex2(const unsigned int b) {
  char buf[8];
  std::snprintf(buf, sizeof buf, "0x%02X", b & 0xFFU);
  return std::string(buf);
}

inline std::uint16_t le16(const std::uint8_t* const p) {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

inline std::uint32_t le32(const std::uint8_t* const p) {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

inline std::uint64_t le64(const std::uint8_t* const p) {
  return static_cast<std::uint64_t>(le32(p)) | (static_cast<std::uint64_t>(le32(p + 4)) << 32);
}

void check_utf16(const std::uint8_t* data, std::size_t units);
std::string decode_codepage(const value& v);
std::string money_text(std::int64_t v);
std::string sql_decimal_text(const value& v);
std::string datetime_text(const value& v);

}  // namespace binxml::detail

#endif
