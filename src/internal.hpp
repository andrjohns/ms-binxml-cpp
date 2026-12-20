#ifndef MS_BINXML_INTERNAL_HPP
#define MS_BINXML_INTERNAL_HPP

#include "binxml.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <utility>

namespace binxml::detail {

using bytes = std::span<const std::uint8_t>;

inline const std::string xmlns_uri = "http://www.w3.org/2000/xmlns/";
inline constexpr std::array<std::size_t, 8> katmai_time_length = {3, 3, 3, 4, 4, 5, 5, 5};

template <typename... Args>
[[noreturn]] void fail(const std::format_string<Args...> fmt, Args&&... args) {
  throw error(std::format(fmt, std::forward<Args>(args)...));
}

inline std::uint16_t le16(const bytes p) {
  return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

inline std::uint32_t le32(const bytes p) {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

inline std::uint64_t le64(const bytes p) {
  return static_cast<std::uint64_t>(le32(p)) | (static_cast<std::uint64_t>(le32(p.subspan(4))) << 32);
}

void check_utf16(bytes data);
std::string utf16_to_utf8(bytes data);
std::string decode_codepage(const value& v);
std::string money_text(std::int64_t v);
std::string sql_decimal_text(const value& v);
std::string float_text(double v, bool single);
std::string datetime_text(const value& v);

}  // namespace binxml::detail

#endif
