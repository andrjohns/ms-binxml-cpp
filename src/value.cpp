#include "internal.h"

#include <cstdio>
#include <cstring>
#include <limits>

namespace binxml {

namespace {

std::string base64(const std::uint8_t* p, const std::size_t n) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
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

std::string hex_upper(const std::uint8_t* p, const std::size_t n) {
    static const char digits[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(2 * n);
    for (std::size_t i = 0; i < n; ++i) {
        out.push_back(digits[p[i] >> 4]);
        out.push_back(digits[p[i] & 15]);
    }
    return out;
}

std::string guid_text(const std::uint8_t* p) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", detail::le32(p), detail::le16(p + 4), detail::le16(p + 6),
                  p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15]);
    return std::string(buf);
}

}  // namespace

bool value_int64(const value& v, std::int64_t& out) {
    switch (v.token) {
        case tok::sql_bit:
        case tok::sql_tinyint:
            out = v.data[0];
            return true;
        case tok::xsd_byte:
            out = static_cast<std::int8_t>(v.data[0]);
            return true;
        case tok::sql_smallint:
            out = static_cast<std::int16_t>(detail::le16(v.data));
            return true;
        case tok::xsd_unsignedshort:
            out = detail::le16(v.data);
            return true;
        case tok::sql_int:
            out = static_cast<std::int32_t>(detail::le32(v.data));
            return true;
        case tok::xsd_unsignedint:
            out = detail::le32(v.data);
            return true;
        case tok::sql_bigint:
            out = static_cast<std::int64_t>(detail::le64(v.data));
            return true;
        case tok::xsd_unsignedlong: {
            const std::uint64_t u = detail::le64(v.data);
            if (u > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                return false;
            }
            out = static_cast<std::int64_t>(u);
            return true;
        }
        default:
            return false;
    }
}

bool value_is_unsigned_long(const value& v) {
    return v.token == tok::xsd_unsignedlong;
}

std::uint64_t value_uint64(const value& v) {
    return detail::le64(v.data);
}

double value_double(const value& v) {
    const std::uint64_t bits = detail::le64(v.data);
    double d = 0;
    std::memcpy(&d, &bits, sizeof d);
    return d;
}

float value_float(const value& v) {
    const std::uint32_t bits = detail::le32(v.data);
    float f = 0;
    std::memcpy(&f, &bits, sizeof f);
    return f;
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
    for (std::size_t i = 0; i < v.size; i += 2) {
        const std::uint16_t c = detail::le16(v.data + i);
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
    return a.has_value ? value_text(r, a.val) : std::string();
}

std::string value_text(const reader& r, const value& v) {
    switch (v.token) {
        case tok::sql_nchar:
        case tok::sql_nvarchar:
        case tok::sql_ntext:
            return utf16_to_utf8(v.data, v.size / 2);
        case tok::xsd_boolean:
            return v.data[0] == 0 ? "false" : "true";
        case tok::sql_bit:
        case tok::sql_tinyint:
        case tok::sql_smallint:
        case tok::sql_int:
        case tok::sql_bigint:
        case tok::xsd_byte:
        case tok::xsd_unsignedshort:
        case tok::xsd_unsignedint: {
            std::int64_t x = 0;
            value_int64(v, x);
            return std::to_string(x);
        }
        case tok::xsd_unsignedlong:
            return std::to_string(detail::le64(v.data));
        case tok::sql_real:
            return format_float(value_float(v));
        case tok::sql_float:
            return format_double(value_double(v));
        case tok::sql_uuid:
            return guid_text(v.data);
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
            return base64(v.data, v.size);
        case tok::xsd_binhex:
            return hex_upper(v.data, v.size);
        case tok::xsd_qname: {
            std::uint32_t id = 0;
            std::size_t shift = 0;
            for (std::size_t i = 0; i < v.size; ++i) {
                id |= static_cast<std::uint32_t>(v.data[i] & 0x7FU) << shift;
                shift += 7;
            }
            const qname* q = r.name(id);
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
            detail::fail("Token " + detail::hex2(v.token) + " has no text value");
    }
}

}  // namespace binxml
