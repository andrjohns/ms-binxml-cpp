#include "internal.hpp"

#include <bit>
#include <limits>

namespace binxml {

namespace detail {

static std::string base64(const bytes p) {
  const std::size_t n = p.size();
  static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((n + 2) / 3 * 4);
  std::size_t i = 0;
  while (i + 2 < n) {
    const std::uint32_t t = (static_cast<std::uint32_t>(p[i]) << 16) | (static_cast<std::uint32_t>(p[i + 1]) << 8) | p[i + 2];
    out.push_back(alphabet[(t >> 18) & 63]);
    out.push_back(alphabet[(t >> 12) & 63]);
    out.push_back(alphabet[(t >> 6) & 63]);
    out.push_back(alphabet[t & 63]);
    i += 3;
  }
  if (i + 1 == n) {
    const std::uint32_t t = static_cast<std::uint32_t>(p[i]) << 16;
    out.push_back(alphabet[(t >> 18) & 63]);
    out.push_back(alphabet[(t >> 12) & 63]);
    out += "==";
  } else if (i + 2 == n) {
    const std::uint32_t t = (static_cast<std::uint32_t>(p[i]) << 16) | (static_cast<std::uint32_t>(p[i + 1]) << 8);
    out.push_back(alphabet[(t >> 18) & 63]);
    out.push_back(alphabet[(t >> 12) & 63]);
    out.push_back(alphabet[(t >> 6) & 63]);
    out.push_back('=');
  }
  return out;
}

static std::string hex_upper(const bytes p) {
  static constexpr char digits[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(2 * p.size());
  for (std::size_t i = 0; i < p.size(); ++i) {
    out.push_back(digits[p[i] >> 4]);
    out.push_back(digits[p[i] & 15]);
  }
  return out;
}

static std::string guid_text(const bytes p) {
  return std::format("{:08x}-{:04x}-{:04x}-{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}", detail::le32(p), detail::le16(p.subspan(4)),
                     detail::le16(p.subspan(6)), p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15]);
}

}  // namespace detail

std::optional<std::int64_t> value_int64(const value& v) {
  switch (v.token) {
    case tok::sql_bit:
    case tok::sql_tinyint:
      return v.data[0];
    case tok::xsd_byte:
      return static_cast<std::int8_t>(v.data[0]);
    case tok::sql_smallint:
      return static_cast<std::int16_t>(detail::le16(v.data));
    case tok::xsd_unsignedshort:
      return detail::le16(v.data);
    case tok::sql_int:
      return static_cast<std::int32_t>(detail::le32(v.data));
    case tok::xsd_unsignedint:
      return detail::le32(v.data);
    case tok::sql_bigint:
      return static_cast<std::int64_t>(detail::le64(v.data));
    case tok::xsd_unsignedlong: {
      const std::uint64_t u = detail::le64(v.data);
      if (u > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        return std::nullopt;
      }
      return static_cast<std::int64_t>(u);
    }
    default:
      return std::nullopt;
  }
}

std::optional<std::uint64_t> value_uint64(const value& v) {
  if (v.token != tok::xsd_unsignedlong) {
    return std::nullopt;
  }
  return detail::le64(v.data);
}

std::optional<double> value_double(const value& v) {
  if (v.token != tok::sql_float) {
    return std::nullopt;
  }
  return std::bit_cast<double>(detail::le64(v.data));
}

std::optional<float> value_float(const value& v) {
  if (v.token != tok::sql_real) {
    return std::nullopt;
  }
  return std::bit_cast<float>(detail::le32(v.data));
}

bool value_is_binary(const value& v) {
  switch (v.token) {
    case tok::sql_varbinary:
    case tok::sql_binary:
    case tok::sql_image:
    case tok::sql_udt:
    case tok::xsd_base64:
      return true;
    default:
      return false;
  }
}

bool value_is_whitespace(const value& v) {
  if (v.token != tok::sql_nvarchar && v.token != tok::sql_nchar && v.token != tok::sql_ntext) {
    return false;
  }
  for (std::size_t i = 0; i < v.data.size(); i += 2) {
    const std::uint16_t c = detail::le16(v.data.subspan(i));
    if (c != 0x20 && c != 0x09 && c != 0x0A && c != 0x0D) {
      return false;
    }
  }
  return true;
}

std::string attribute_text(const reader& r, const attribute& a) {
  if (a.implied != nullptr) {
    return *a.implied;
  }
  return a.has_value ? binxml::value_text(r, a.val) : std::string();
}

std::string value_text(const reader& r, const value& v) {
  switch (v.token) {
    case tok::sql_nchar:
    case tok::sql_nvarchar:
    case tok::sql_ntext:
      return detail::utf16_to_utf8(v.data);
    case tok::xsd_boolean:
      return v.data[0] == 0 ? "false" : "true";
    case tok::sql_bit:
    case tok::sql_tinyint:
    case tok::sql_smallint:
    case tok::sql_int:
    case tok::sql_bigint:
    case tok::xsd_byte:
    case tok::xsd_unsignedshort:
    case tok::xsd_unsignedint:
      return std::to_string(*binxml::value_int64(v));
    case tok::xsd_unsignedlong:
      return std::to_string(*binxml::value_uint64(v));
    case tok::sql_real:
      return detail::float_text(*binxml::value_float(v), true);
    case tok::sql_float:
      return detail::float_text(*binxml::value_double(v), false);
    case tok::sql_uuid:
      return detail::guid_text(v.data);
    case tok::sql_smallmoney:
      return detail::money_text(static_cast<std::int32_t>(detail::le32(v.data)));
    case tok::sql_money:
      return detail::money_text(static_cast<std::int64_t>(detail::le64(v.data)));
    case tok::xsd_decimal:
    case tok::sql_decimal:
    case tok::sql_numeric:
      return detail::sql_decimal_text(v);
    case tok::sql_char:
    case tok::sql_varchar:
    case tok::sql_text:
      return detail::decode_codepage(v);
    case tok::sql_varbinary:
    case tok::sql_binary:
    case tok::sql_image:
    case tok::sql_udt:
    case tok::xsd_base64:
      return detail::base64(v.data);
    case tok::xsd_binhex:
      return detail::hex_upper(v.data);
    case tok::xsd_qname: {
      std::uint32_t id = 0;
      std::size_t shift = 0;
      for (std::size_t i = 0; i < v.data.size(); ++i) {
        id |= static_cast<std::uint32_t>(v.data[i] & 0x7FU) << shift;
        shift += 7;
      }
      const qname* const q = r.name(id);
      if (q == nullptr) {
        detail::fail("Invalid binary XML qname id in xsd:QName value");
      }
      return q->prefix.empty() ? q->local : q->prefix + ":" + q->local;
    }
    case tok::sql_datetime:
    case tok::sql_smalldatetime:
    case tok::xsd_datetime:
    case tok::xsd_date:
    case tok::xsd_time:
    case tok::xsd_katmai_date:
    case tok::xsd_katmai_datetime:
    case tok::xsd_katmai_time:
    case tok::xsd_katmai_dateoffset:
    case tok::xsd_katmai_datetimeoffset:
    case tok::xsd_katmai_timeoffset:
      return detail::datetime_text(v);
    default:
      detail::fail("Token 0x{:02X} has no text value", v.token);
  }
}

}  // namespace binxml
