#include "internal.h"

namespace binxml {

namespace {

void append_utf8(std::string& out, const std::uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool is_char_data(const std::uint32_t c) {
    return c == 0x9 || c == 0xA || c == 0xD || (c >= 0x20 && c <= 0xD7FF) || (c >= 0xE000 && c <= 0xFFFD) ||
           (c >= 0x10000 && c <= 0x10FFFF);
}

void check_char_data(const std::string& utf8) {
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
        if (!is_char_data(c)) {
            detail::fail("Invalid XML character in code page text");
        }
        i += n;
    }
}

std::uint32_t unit16(const std::uint8_t* p, const bool big_endian) {
    return big_endian ? static_cast<std::uint32_t>((p[0] << 8) | p[1]) : detail::le16(p);
}

// Unpaired surrogates become U+FFFD, as Encoding.Unicode.GetString does.
std::string decode_utf16(const std::uint8_t* data, const std::size_t units, const bool big_endian) {
    std::string out;
    out.reserve(units);
    for (std::size_t i = 0; i < units; ++i) {
        std::uint32_t c = unit16(data + 2 * i, big_endian);
        if (c < 0x80) {
            out.push_back(static_cast<char>(c));
            continue;
        }
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < units) {
            const std::uint32_t low = unit16(data + 2 * (i + 1), big_endian);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                ++i;
            }
        }
        if (c >= 0xD800 && c <= 0xDFFF) {
            c = 0xFFFD;
        }
        append_utf8(out, c);
    }
    return out;
}

// Encoding.UTF32.GetString: invalid scalars and a trailing partial unit each become U+FFFD.
std::string decode_utf32(const std::uint8_t* p, const std::size_t n, const bool big_endian) {
    std::string out;
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        std::uint32_t c = big_endian ? (static_cast<std::uint32_t>(p[i]) << 24) | (static_cast<std::uint32_t>(p[i + 1]) << 16) |
                                           (static_cast<std::uint32_t>(p[i + 2]) << 8) | p[i + 3]
                                     : detail::le32(p + i);
        if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) {
            c = 0xFFFD;
        }
        append_utf8(out, c);
    }
    if (i < n) {
        append_utf8(out, 0xFFFD);
    }
    return out;
}

// Encoding.UTF8.GetString: each maximal invalid subsequence becomes U+FFFD.
std::string decode_utf8(const std::uint8_t* p, const std::size_t n) {
    std::string out;
    out.reserve(n);
    std::size_t i = 0;
    while (i < n) {
        const std::uint8_t b = p[i];
        if (b < 0x80) {
            out.push_back(static_cast<char>(b));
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
            out.append(reinterpret_cast<const char*>(p + i), len);
        } else {
            append_utf8(out, 0xFFFD);
        }
        i += k;
    }
    return out;
}

}  // namespace

// XmlReaderSettings.CheckCharacters, which SqlXml.CreateReader leaves on.
void detail::check_utf16(const std::uint8_t* data, const std::size_t units) {
    for (std::size_t i = 0; i < units; ++i) {
        const std::uint32_t c = detail::le16(data + 2 * i);
        if (c >= 0xD800 && c <= 0xDBFF) {
            if (i + 1 >= units) {
                detail::fail("Invalid surrogate: missing low surrogate character");
            }
            const std::uint32_t low = detail::le16(data + 2 * (i + 1));
            if (low < 0xDC00 || low > 0xDFFF) {
                detail::fail("Invalid surrogate pair " + detail::hex2(c >> 8) + detail::hex2(c).substr(2) + ", " + detail::hex2(low >> 8) + detail::hex2(low).substr(2));
            }
            ++i;
        } else if (!is_char_data(c)) {
            detail::fail("Invalid XML character U+" + detail::hex2(c >> 8).substr(2) + detail::hex2(c).substr(2));
        }
    }
}

// Encoding.GetEncoding without CodePagesEncodingProvider supports only these code pages; 0 is the default (UTF-8).
std::string detail::decode_codepage(const value& v) {
    if (v.size < 4) {
        detail::fail("Truncated code page text value");
    }
    const std::int32_t codepage = static_cast<std::int32_t>(detail::le32(v.data));
    const std::uint8_t* p = v.data + 4;
    const std::size_t n = v.size - 4;
    std::string out;
    if (codepage == 65001 || codepage == 0) {
        out = decode_utf8(p, n);
    } else if (codepage == 28591) {
        for (std::size_t i = 0; i < n; ++i) {
            append_utf8(out, p[i]);
        }
    } else if (codepage == 20127) {
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(p[i] < 0x80 ? static_cast<char>(p[i]) : '?');
        }
    } else if (codepage == 1200 || codepage == 1201) {
        out = decode_utf16(p, n / 2, codepage == 1201);
        if (n % 2 != 0) {
            append_utf8(out, 0xFFFD);
        }
    } else if (codepage == 12000 || codepage == 12001) {
        out = decode_utf32(p, n, codepage == 12001);
    } else {
        detail::fail("Unsupported code page " + std::to_string(codepage) + " in binary XML text value");
    }
    check_char_data(out);
    return out;
}

std::string utf16_to_utf8(const std::uint8_t* data, const std::size_t units) {
    return decode_utf16(data, units, false);
}

}  // namespace binxml
