#include "internal.hpp"

#include <array>
#include <bit>
#include <utility>

namespace binxml {

namespace detail {

static std::string base64(const bytes p) {
  const std::size_t n = p.size();
  static constexpr std::array<char, 65> alphabet = std::to_array("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");
  std::string out;
  out.reserve((n + 2) / 3 * 4);
  std::size_t i = 0;
  while (i + 2 < n) {
    const std::uint64_t t = detail::be_n(p.subspan(i, 3));
    out.push_back(alphabet[(t >> 18) & 63]);
    out.push_back(alphabet[(t >> 12) & 63]);
    out.push_back(alphabet[(t >> 6) & 63]);
    out.push_back(alphabet[t & 63]);
    i += 3;
  }
  if (i + 1 == n) {
    const std::uint64_t t = detail::be_n(p.subspan(i, 1)) << 16;
    out.push_back(alphabet[(t >> 18) & 63]);
    out.push_back(alphabet[(t >> 12) & 63]);
    out += "==";
  } else if (i + 2 == n) {
    const std::uint64_t t = detail::be_n(p.subspan(i, 2)) << 8;
    out.push_back(alphabet[(t >> 18) & 63]);
    out.push_back(alphabet[(t >> 12) & 63]);
    out.push_back(alphabet[(t >> 6) & 63]);
    out.push_back('=');
  }
  return out;
}

static std::string hex_upper(const bytes p) {
  static constexpr std::array<char, 17> digits = std::to_array("0123456789ABCDEF");
  std::string out;
  out.reserve(2 * p.size());
  for (std::size_t i = 0; i < p.size(); ++i) {
    out.push_back(digits[p[i] >> 4]);
    out.push_back(digits[p[i] & 15]);
  }
  return out;
}

// Two's complement integer in the first `size` bytes.
static std::int64_t signed_le(const bytes p, const std::size_t size) {
  const std::size_t shift = 64 - 8 * size;
  return static_cast<std::int64_t>(detail::le_n(p.first(size)) << shift) >> shift;
}

static std::string guid_text(const bytes p) {
  return std::format("{:08x}-{:04x}-{:04x}-{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}", detail::le<std::uint32_t>(p),
                     detail::le<std::uint16_t>(p.subspan(4)), detail::le<std::uint16_t>(p.subspan(6)), p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15]);
}

const qname& qname_value(const reader& r, const value& v) {
  std::uint32_t id = 0;
  std::size_t shift = 0;
  for (std::size_t i = 0; i < v.data().size(); ++i) {
    id |= (v.data()[i] & 0x7FU) << shift;
    shift += 7;
  }
  const qname* const q = r.name(id);
  if (q == nullptr) {
    detail::fail("Invalid binary XML qname id in xsd:QName value");
  }
  return *q;
}

}  // namespace detail

std::optional<std::int64_t> value_int64(const value& v) {
  const detail::token_info& info = detail::token_table[v.token()];
  if (info.kind != detail::value_kind::integer) {
    return std::nullopt;
  }
  if (info.is_signed) {
    return detail::signed_le(v.data(), info.size);
  }
  const std::uint64_t u = detail::le_n(v.data().first(info.size));
  if (!std::in_range<std::int64_t>(u)) {
    return std::nullopt;
  }
  return static_cast<std::int64_t>(u);
}

std::optional<std::uint64_t> value_uint64(const value& v) {
  if (v.token() != tok::xsd_unsignedlong) {
    return std::nullopt;
  }
  return detail::le<std::uint64_t>(v.data());
}

std::optional<double> value_double(const value& v) {
  if (v.token() != tok::sql_float) {
    return std::nullopt;
  }
  return std::bit_cast<double>(detail::le<std::uint64_t>(v.data()));
}

std::optional<float> value_float(const value& v) {
  if (v.token() != tok::sql_real) {
    return std::nullopt;
  }
  return std::bit_cast<float>(detail::le<std::uint32_t>(v.data()));
}

bool value_is_binary(const value& v) {
  const detail::value_kind k = detail::token_table[v.token()].kind;
  return k == detail::value_kind::binary || k == detail::value_kind::binhex;
}

bool value_is_whitespace(const value& v) {
  if (detail::token_table[v.token()].kind != detail::value_kind::utf16) {
    return false;
  }
  for (std::size_t i = 0; i < v.data().size(); i += 2) {
    const std::uint16_t c = detail::le<std::uint16_t>(v.data().subspan(i));
    if (c != 0x20 && c != 0x09 && c != 0x0A && c != 0x0D) {
      return false;
    }
  }
  return true;
}

std::string attribute_text(const reader& r, const attribute& a) {
  if (a.implied) {
    return std::string(*a.implied);
  }
  return a.has_value ? binxml::value_text(r, a.val) : std::string();
}

std::string value_text(const reader& r, const value& v) {
  const detail::token_info& info = detail::token_table[v.token()];
  switch (info.kind) {
    case detail::value_kind::utf16:
      return detail::utf16_to_utf8(v.data());
    case detail::value_kind::boolean:
      return v.data()[0] == 0 ? "false" : "true";
    case detail::value_kind::integer:
      return info.is_signed ? std::to_string(detail::signed_le(v.data(), info.size)) : std::to_string(detail::le_n(v.data().first(info.size)));
    case detail::value_kind::floating:
      return info.size == 4 ? detail::float_text(*binxml::value_float(v), true) : detail::float_text(*binxml::value_double(v), false);
    case detail::value_kind::uuid:
      return detail::guid_text(v.data());
    case detail::value_kind::money:
      return detail::money_text(detail::signed_le(v.data(), info.size));
    case detail::value_kind::decimal:
      return detail::sql_decimal_text(v);
    case detail::value_kind::codepage:
      return detail::decode_codepage(v);
    case detail::value_kind::binary:
      return detail::base64(v.data());
    case detail::value_kind::binhex:
      return detail::hex_upper(v.data());
    case detail::value_kind::qname: {
      const qname& q = detail::qname_value(r, v);
      return q.prefix.empty() ? std::string(q.local) : std::format("{}:{}", q.prefix, q.local);
    }
    case detail::value_kind::datetime:
    case detail::value_kind::katmai:
      return detail::datetime_text(v);
    case detail::value_kind::none:
      break;
  }
  detail::fail("Token 0x{:02X} has no text value", v.token());
}

}  // namespace binxml
