#include "internal.hpp"

#include <array>
#include <charconv>
#include <cmath>

namespace binxml {

namespace detail {

static std::uint32_t div10(std::array<std::uint32_t, 4>& words, int& len) {
  std::uint64_t carry = 0;
  for (int i = len - 1; i >= 0; --i) {
    const std::uint64_t acc = (carry << 32) + words[static_cast<std::size_t>(i)];
    words[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(acc / 10);
    carry = acc - static_cast<std::uint64_t>(words[static_cast<std::size_t>(i)]) * 10;
  }
  while (len > 1 && words[static_cast<std::size_t>(len - 1)] == 0) {
    --len;
  }
  return static_cast<std::uint32_t>(carry);
}

// Shortest round-trip digits, as .NET Core's "R" format emits them.
static std::string format_r(const double v, const bool single) {
  if (std::isinf(v)) {
    return v < 0 ? "-INF" : "INF";
  }
  if (std::isnan(v)) {
    return "NaN";
  }
  if (v == 0) {
    return std::signbit(v) ? "-0" : "0";
  }
  char buf[32];
  const double a = std::fabs(v);
  const std::to_chars_result r = single ? std::to_chars(buf, buf + sizeof buf, static_cast<float>(a), std::chars_format::scientific)
                                        : std::to_chars(buf, buf + sizeof buf, a, std::chars_format::scientific);
  std::string digits;
  const char* c = buf;
  for (; *c != 'e'; ++c) {
    if (*c != '.') {
      digits.push_back(*c);
    }
  }
  int exponent = 0;
  std::from_chars(c[1] == '+' ? c + 2 : c + 1, r.ptr, exponent);
  const int scale = exponent + 1;
  const int len = static_cast<int>(digits.size());
  std::string out = v < 0 ? "-" : "";
  if (scale > (single ? 9 : 17) || scale < -3) {
    out += digits.substr(0, 1);
    if (len > 1) {
      out += "." + digits.substr(1);
    }
    const int x = exponent < 0 ? -exponent : exponent;
    out += exponent < 0 ? "E-" : "E+";
    if (x < 10) {
      out.push_back('0');
    }
    out += std::to_string(x);
  } else if (scale <= 0) {
    out += "0." + std::string(static_cast<std::size_t>(-scale), '0') + digits;
  } else if (scale >= len) {
    out += digits + std::string(static_cast<std::size_t>(scale - len), '0');
  } else {
    out += digits.substr(0, static_cast<std::size_t>(scale)) + "." + digits.substr(static_cast<std::size_t>(scale));
  }
  return out;
}

}  // namespace detail

std::string detail::money_text(const std::int64_t v) {
  const bool negative = v < 0;
  const std::uint64_t u = negative ? 0 - static_cast<std::uint64_t>(v) : static_cast<std::uint64_t>(v);
  std::string frac = std::to_string(u % 10000);
  frac.insert(0, 4 - frac.size(), '0');
  while (frac.size() > 2 && frac.back() == '0') {
    frac.pop_back();
  }
  return (negative ? "-" : "") + std::to_string(u / 10000) + "." + frac;
}

// BinXmlSqlDecimal(data, offset, trim).ToString()
std::string detail::sql_decimal_text(const value& v) {
  const std::uint8_t* const p = v.data;
  int len = 0;
  switch (p[0]) {
    case 7:
      len = 1;
      break;
    case 11:
      len = 2;
      break;
    case 15:
      len = 3;
      break;
    case 19:
      len = 4;
      break;
    default:
      detail::fail("Invalid SqlDecimal value in binary XML");
  }
  if (v.size < static_cast<std::size_t>(4 + 4 * len)) {
    detail::fail("Truncated SqlDecimal value in binary XML");
  }
  int scale = p[2];
  const bool positive = p[3] != 0;
  std::array<std::uint32_t, 4> words = {0, 0, 0, 0};
  for (int i = 0; i < len; ++i) {
    words[static_cast<std::size_t>(i)] = detail::le32(p + 4 + 4 * i);
  }
  while (len > 1 && words[static_cast<std::size_t>(len - 1)] == 0) {
    --len;
  }
  if (v.token == tok::xsd_decimal) {
    if (len == 1 && words[0] == 0) {
      scale = 0;
    }
    int work_len = len;
    std::array<std::uint32_t, 4> work = words;
    while (scale > 0 && (work_len > 1 || work[0] != 0)) {
      if (detail::div10(work, work_len) != 0) {
        break;
      }
      words = work;
      len = work_len;
      --scale;
    }
  }
  if (scale > 38) {
    detail::fail("Invalid SqlDecimal scale");
  }
  std::string digits;
  int work_len = len;
  std::array<std::uint32_t, 4> work = words;
  while (work_len > 1 || work[0] != 0) {
    digits.push_back(static_cast<char>('0' + detail::div10(work, work_len)));
  }
  while (static_cast<int>(digits.size()) <= scale) {
    digits.push_back('0');
  }
  std::string out = positive ? "" : "-";
  for (int i = static_cast<int>(digits.size()); i > 0; --i) {
    if (i == scale) {
      out.push_back('.');
    }
    out.push_back(digits[static_cast<std::size_t>(i - 1)]);
  }
  return out;
}

std::string format_double(const double v) {
  return detail::format_r(v, false);
}

std::string format_float(const float v) {
  return detail::format_r(static_cast<double>(v), true);
}

}  // namespace binxml
