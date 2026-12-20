#ifndef MS_BINXML_INTERNAL_HPP
#define MS_BINXML_INTERNAL_HPP

#include "binxml.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace binxml::detail {

using bytes = std::span<const std::uint8_t>;

inline constexpr std::string_view xmlns_uri = "http://www.w3.org/2000/xmlns/";
inline constexpr std::array<std::size_t, 8> katmai_time_length = {3, 3, 3, 4, 4, 5, 5, 5};

// How a value token's payload is delimited and turned into text; none marks non-value tokens.
enum class value_kind : std::uint8_t { none, integer, boolean, floating, money, uuid, decimal, binary, binhex, codepage, utf16, qname, datetime, katmai };

struct token_info {
  value_kind kind = value_kind::none;
  // Fixed payload bytes; for Katmai types, those besides the scale-dependent time.
  std::uint8_t size = 0;
  bool is_signed = false;
};

inline constexpr std::array<token_info, 256> token_table = [] {
  std::array<token_info, 256> t{};
  t[tok::sql_bit] = {.kind = value_kind::integer, .size = 1};
  t[tok::sql_tinyint] = {.kind = value_kind::integer, .size = 1};
  t[tok::xsd_byte] = {.kind = value_kind::integer, .size = 1, .is_signed = true};
  t[tok::sql_smallint] = {.kind = value_kind::integer, .size = 2, .is_signed = true};
  t[tok::xsd_unsignedshort] = {.kind = value_kind::integer, .size = 2};
  t[tok::sql_int] = {.kind = value_kind::integer, .size = 4, .is_signed = true};
  t[tok::xsd_unsignedint] = {.kind = value_kind::integer, .size = 4};
  t[tok::sql_bigint] = {.kind = value_kind::integer, .size = 8, .is_signed = true};
  t[tok::xsd_unsignedlong] = {.kind = value_kind::integer, .size = 8};
  t[tok::xsd_boolean] = {.kind = value_kind::boolean, .size = 1};
  t[tok::sql_real] = {.kind = value_kind::floating, .size = 4};
  t[tok::sql_float] = {.kind = value_kind::floating, .size = 8};
  t[tok::sql_smallmoney] = {.kind = value_kind::money, .size = 4};
  t[tok::sql_money] = {.kind = value_kind::money, .size = 8};
  t[tok::sql_uuid] = {.kind = value_kind::uuid, .size = 16};
  t[tok::sql_decimal] = {.kind = value_kind::decimal};
  t[tok::sql_numeric] = {.kind = value_kind::decimal};
  t[tok::xsd_decimal] = {.kind = value_kind::decimal};
  t[tok::sql_binary] = {.kind = value_kind::binary};
  t[tok::sql_varbinary] = {.kind = value_kind::binary};
  t[tok::sql_image] = {.kind = value_kind::binary};
  t[tok::sql_udt] = {.kind = value_kind::binary};
  t[tok::xsd_base64] = {.kind = value_kind::binary};
  t[tok::xsd_binhex] = {.kind = value_kind::binhex};
  t[tok::sql_char] = {.kind = value_kind::codepage};
  t[tok::sql_varchar] = {.kind = value_kind::codepage};
  t[tok::sql_text] = {.kind = value_kind::codepage};
  t[tok::sql_nchar] = {.kind = value_kind::utf16};
  t[tok::sql_nvarchar] = {.kind = value_kind::utf16};
  t[tok::sql_ntext] = {.kind = value_kind::utf16};
  t[tok::xsd_qname] = {.kind = value_kind::qname};
  t[tok::sql_smalldatetime] = {.kind = value_kind::datetime, .size = 4};
  t[tok::sql_datetime] = {.kind = value_kind::datetime, .size = 8};
  t[tok::xsd_time] = {.kind = value_kind::datetime, .size = 8};
  t[tok::xsd_datetime] = {.kind = value_kind::datetime, .size = 8};
  t[tok::xsd_date] = {.kind = value_kind::datetime, .size = 8};
  t[tok::xsd_katmai_date] = {.kind = value_kind::katmai, .size = 3};
  t[tok::xsd_katmai_time] = {.kind = value_kind::katmai, .size = 4};
  t[tok::xsd_katmai_datetime] = {.kind = value_kind::katmai, .size = 4};
  t[tok::xsd_katmai_timeoffset] = {.kind = value_kind::katmai, .size = 6};
  t[tok::xsd_katmai_dateoffset] = {.kind = value_kind::katmai, .size = 6};
  t[tok::xsd_katmai_datetimeoffset] = {.kind = value_kind::katmai, .size = 6};
  return t;
}();

template <typename... Args>
[[noreturn]] void fail(const std::format_string<Args...> fmt, Args&&... args) {
  throw error(std::format(fmt, std::forward<Args>(args)...));
}

inline std::uint64_t le_n(const bytes p) {
  std::uint64_t v = 0;
  for (std::size_t i = 0; i < p.size(); ++i) {
    v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
  }
  return v;
}

inline std::uint64_t be_n(const bytes p) {
  std::uint64_t v = 0;
  for (std::size_t i = 0; i < p.size(); ++i) {
    v = (v << 8) | p[i];
  }
  return v;
}

// The first sizeof(T) bytes as T; signed types take the two's complement value.
template <typename T>
T le(const bytes p) {
  return static_cast<T>(le_n(p.first(sizeof(T))));
}

template <typename T>
T be(const bytes p) {
  return static_cast<T>(be_n(p.first(sizeof(T))));
}

inline void append_byte(std::string& out, const std::uint32_t b) {
  out.push_back(static_cast<char>(b));
}

void check_utf16(bytes data);
std::string utf16_to_utf8(bytes data);
std::string decode_codepage(const value& v);
std::string money_text(std::int64_t v);
std::string sql_decimal_text(const value& v);
std::string float_text(double v, bool single);
std::string datetime_text(const value& v);
const qname& qname_value(const reader& r, const value& v);

}  // namespace binxml::detail

#endif
