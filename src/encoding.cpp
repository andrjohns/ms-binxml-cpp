#include "internal.hpp"

namespace binxml {

namespace detail {

// Writes cp at o, returning the end.
static char* put_utf8(char* o, const std::uint32_t cp) {
  if (cp < 0x80) {
    *o++ = static_cast<char>(cp);
  } else if (cp < 0x800) {
    *o++ = static_cast<char>(0xC0 | (cp >> 6));
    *o++ = static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    *o++ = static_cast<char>(0xE0 | (cp >> 12));
    *o++ = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    *o++ = static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    *o++ = static_cast<char>(0xF0 | (cp >> 18));
    *o++ = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    *o++ = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    *o++ = static_cast<char>(0x80 | (cp & 0x3F));
  }
  return o;
}

static void append_utf8(std::string& out, const std::uint32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
    return;
  }
  std::array<char, 4> buf;
  out.append(buf.data(), static_cast<std::size_t>(detail::put_utf8(buf.data(), cp) - buf.data()));
}

static bool is_char_data(const std::uint32_t c) {
  return c == 0x9 || c == 0xA || c == 0xD || (c >= 0x20 && c <= 0xD7FF) || (c >= 0xE000 && c <= 0xFFFD) ||
         (c >= 0x10000 && c <= 0x10FFFF);
}

static void check_char_data(const std::string_view utf8) {
  std::size_t i = 0;
  while (i < utf8.size()) {
    const unsigned char b = static_cast<unsigned char>(utf8[i]);
    std::uint32_t c = b;
    std::size_t n = 1;
    if (b >= 0xF0) {
      c = b & 0x07U;
      n = 4;
    } else if (b >= 0xE0) {
      c = b & 0x0FU;
      n = 3;
    } else if (b >= 0xC0) {
      c = b & 0x1FU;
      n = 2;
    }
    for (std::size_t k = 1; k < n && i + k < utf8.size(); ++k) {
      c = (c << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3FU);
    }
    if (!detail::is_char_data(c)) {
      detail::fail("Invalid XML character in code page text");
    }
    i += n;
  }
}

static std::uint32_t unit16(const bytes p, const bool big_endian) {
  return big_endian ? detail::be<std::uint16_t>(p) : detail::le<std::uint16_t>(p);
}

// Unpaired surrogates become U+FFFD, as Encoding.Unicode.GetString does.
static std::string decode_utf16(const bytes data, const bool big_endian) {
  const std::size_t units = data.size() / 2;
  // Written in place: push_back per byte doubled the cost. Sized for ASCII, then once for three bytes a unit left.
  std::string out(units, '\0');
  char* o = out.data();
  for (std::size_t i = 0; i < units; ++i) {
    std::uint32_t c = detail::unit16(data.subspan(2 * i), big_endian);
    if (c < 0x80) {
      *o++ = static_cast<char>(c);
      continue;
    }
    const std::size_t at = static_cast<std::size_t>(o - out.data());
    if (out.size() < at + 3 * (units - i)) {
      out.resize(at + 3 * (units - i));
      o = out.data() + at;
    }
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < units) {
      const std::uint32_t low = detail::unit16(data.subspan(2 * (i + 1)), big_endian);
      if (low >= 0xDC00 && low <= 0xDFFF) {
        c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
        ++i;
      }
    }
    if (c >= 0xD800 && c <= 0xDFFF) {
      c = 0xFFFD;
    }
    o = detail::put_utf8(o, c);
  }
  out.resize(static_cast<std::size_t>(o - out.data()));
  return out;
}

// Encoding.UTF32.GetString: invalid scalars and a trailing partial unit each become U+FFFD.
static std::string decode_utf32(const bytes p, const bool big_endian) {
  const std::size_t n = p.size();
  std::string out;
  std::size_t i = 0;
  for (; i + 4 <= n; i += 4) {
    std::uint32_t c = big_endian ? detail::be<std::uint32_t>(p.subspan(i)) : detail::le<std::uint32_t>(p.subspan(i));
    if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) {
      c = 0xFFFD;
    }
    detail::append_utf8(out, c);
  }
  if (i < n) {
    detail::append_utf8(out, 0xFFFD);
  }
  return out;
}

// Encoding.UTF8.GetString: each maximal invalid subsequence becomes U+FFFD.
static std::string decode_utf8(const bytes p) {
  const std::size_t n = p.size();
  std::string out;
  out.reserve(n);
  std::size_t i = 0;
  while (i < n) {
    const std::uint8_t b = p[i];
    if (b < 0x80) {
      detail::append_byte(out, b);
      ++i;
      continue;
    }
    std::size_t len = 0;
    std::uint8_t lo = 0x80;
    std::uint8_t hi = 0xBF;
    if (b >= 0xC2 && b <= 0xDF) {
      len = 2;
    } else if (b >= 0xE0 && b <= 0xEF) {
      len = 3;
      lo = b == 0xE0 ? 0xA0 : 0x80;
      hi = b == 0xED ? 0x9F : 0xBF;
    } else if (b >= 0xF0 && b <= 0xF4) {
      len = 4;
      lo = b == 0xF0 ? 0x90 : 0x80;
      hi = b == 0xF4 ? 0x8F : 0xBF;
    }
    std::size_t k = 1;
    while (k < len && i + k < n && p[i + k] >= (k == 1 ? lo : 0x80) && p[i + k] <= (k == 1 ? hi : 0xBF)) {
      ++k;
    }
    if (len != 0 && k == len) {
      out.append(reinterpret_cast<const char*>(p.subspan(i, len).data()), len);
    } else {
      detail::append_utf8(out, 0xFFFD);
    }
    i += k;
  }
  return out;
}

}  // namespace detail

// XmlReaderSettings.CheckCharacters, which SqlXml.CreateReader leaves on.
void detail::check_utf16(const bytes data) {
  const std::size_t units = data.size() / 2;
  for (std::size_t i = 0; i < units; ++i) {
    const std::uint32_t c = detail::le<std::uint16_t>(data.subspan(2 * i));
    if (c >= 0xD800 && c <= 0xDBFF) {
      if (i + 1 >= units) {
        detail::fail("Invalid surrogate: missing low surrogate character");
      }
      const std::uint32_t low = detail::le<std::uint16_t>(data.subspan(2 * (i + 1)));
      if (low < 0xDC00 || low > 0xDFFF) {
        detail::fail("Invalid surrogate pair 0x{:04X}, 0x{:04X}", c, low);
      }
      ++i;
    } else if (!detail::is_char_data(c)) {
      detail::fail("Invalid XML character U+{:04X}", c);
    }
  }
}

// Encoding.GetEncoding without CodePagesEncodingProvider supports only these code pages; 0 is the default (UTF-8).
std::string detail::decode_codepage(const value& v) {
  if (v.data().size() < 4) {
    detail::fail("Truncated code page text value");
  }
  const std::int32_t codepage = detail::le<std::int32_t>(v.data());
  const bytes p = v.data().subspan(4);
  const std::size_t n = p.size();
  std::string out;
  if (codepage == 65001 || codepage == 0) {
    out = detail::decode_utf8(p);
  } else if (codepage == 28591) {
    for (std::size_t i = 0; i < n; ++i) {
      detail::append_utf8(out, p[i]);
    }
  } else if (codepage == 20127) {
    for (std::size_t i = 0; i < n; ++i) {
      detail::append_byte(out, p[i] < 0x80 ? p[i] : '?');
    }
  } else if (codepage == 1200 || codepage == 1201) {
    out = detail::decode_utf16(p, codepage == 1201);
    if (n % 2 != 0) {
      detail::append_utf8(out, 0xFFFD);
    }
  } else if (codepage == 12000 || codepage == 12001) {
    out = detail::decode_utf32(p, codepage == 12001);
  } else {
    detail::fail("Unsupported code page {} in binary XML text value", codepage);
  }
  detail::check_char_data(out);
  return out;
}

std::string detail::utf16_to_utf8(const bytes data) {
  return detail::decode_utf16(data, false);
}

}  // namespace binxml
