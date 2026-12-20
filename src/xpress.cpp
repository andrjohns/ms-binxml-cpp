#include "internal.hpp"
#include "xpress8_compat.h"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

namespace binxml {

namespace detail {

static void* xpress_alloc(void*, const int size) {
  return std::malloc(static_cast<std::size_t>(size));
}

static void xpress_free(void*, void* const p) {
  std::free(p);
}

static std::uint16_t read_u16(const bytes data, const std::size_t pos) {
  return static_cast<std::uint16_t>(data[pos] | data[pos + 1] << 8);
}

}  // namespace detail

std::vector<std::uint8_t> decompress_xpress(const std::span<const std::uint8_t> data) {
  const std::unique_ptr<XpressDecodeDummyStruct, void (*)(XpressDecodeStream)> stream(
      XpressDecodeCreate(nullptr, detail::xpress_alloc), [](const XpressDecodeStream s) {
        XpressDecodeClose(s, nullptr, detail::xpress_free);
      });
  if (!stream) {
    throw std::bad_alloc();
  }
  std::vector<std::uint8_t> out;
  std::size_t pos = 0;
  while (pos < data.size()) {
    if (data.size() - pos < 8) {
      detail::fail("Truncated XPRESS frame header at offset {}", pos);
    }
    // As ADOMD.NET's CompressedStream: 16-bit sizes in 32-bit fields; a payload no smaller than the original is stored raw.
    const std::uint16_t orig = detail::read_u16(data, pos);
    const std::uint16_t comp = detail::read_u16(data, pos + 4);
    const bool packed = comp > 0 && comp < orig;
    const std::size_t stored = packed ? comp : orig;
    if (data.size() - pos - 8 < stored) {
      detail::fail("XPRESS frame at offset {} overruns the data", pos);
    }
    const std::size_t at = out.size();
    out.resize(at + orig);
    if (packed) {
      const int decoded = XpressDecode(stream.get(), out.data() + at, static_cast<int>(orig), static_cast<int>(orig), data.data() + pos + 8,
                                       static_cast<int>(comp));
      if (decoded != static_cast<int>(orig)) {
        detail::fail("Corrupt XPRESS block at offset {}", pos);
      }
    } else if (orig > 0) {
      std::memcpy(out.data() + at, data.data() + pos + 8, orig);
    }
    pos += 8 + stored;
  }
  return out;
}

}  // namespace binxml
