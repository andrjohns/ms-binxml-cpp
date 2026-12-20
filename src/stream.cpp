#include "internal.hpp"

namespace binxml {

void reader::need(const std::size_t n) const {
  if (data_.size() - pos_ < n) {
    detail::fail("Unexpected end of binary XML data at offset {}", pos_);
  }
}

std::uint8_t reader::read_byte() {
  need(1);
  return data_[pos_++];
}

// .NET ParseMB32: at most 31 bits; MB64 is read the same way.
std::uint32_t reader::read_mb32() {
  std::uint8_t b = read_byte();
  std::uint32_t u = b & 0x7FU;
  if (b < 0x80) {
    return u;
  }
  b = read_byte();
  u += (b & 0x7FU) << 7;
  if (b > 0x7F) {
    b = read_byte();
    u += (b & 0x7FU) << 14;
    if (b > 0x7F) {
      b = read_byte();
      u += (b & 0x7FU) << 21;
      if (b > 0x7F) {
        b = read_byte();
        if (b > 7) {
          detail::fail("Binary XML length value too big at offset {}", pos_);
        }
        u += (b & 0x07U) << 28;
      }
    }
  }
  return u;
}

std::string reader::read_name_text() {
  const std::size_t units = read_mb32();
  need(2 * units);
  const std::string s = detail::utf16_to_utf8(data_.subspan(pos_, 2 * units));
  pos_ += 2 * units;
  return s;
}

std::string_view reader::intern(const std::string_view s) {
  const auto it = strings_.find(s);
  return it != strings_.end() ? *it : *strings_.emplace(s).first;
}

void reader::skip_text() {
  const std::size_t units = read_mb32();
  need(2 * units);
  pos_ += 2 * units;
}

std::uint32_t reader::read_name_ref() {
  const std::uint32_t id = read_mb32();
  if (id >= tables_.names.size()) {
    detail::fail("Invalid binary XML name id at offset {}", pos_);
  }
  return id;
}

// Id 0 and (0, 0, 0) definitions pass .NET's range check but index an unset QName, which then throws.
std::uint32_t reader::read_qname_ref() {
  const std::uint32_t id = read_mb32();
  if (name(id) == nullptr) {
    detail::fail("Invalid binary XML qname id at offset {}", pos_);
  }
  return id;
}

void reader::add_name() {
  tables_.names.push_back(intern(read_name_text()));
}

void reader::add_qname() {
  const std::uint32_t ns = read_name_ref();
  const std::uint32_t prefix = read_name_ref();
  const std::uint32_t local = read_name_ref();
  if (local == 0 && prefix == 0 && ns == 0) {
    // .NET leaves the entry unset; any use of it throws.
    tables_.qnames.emplace_back();
    return;
  }
  if (local == 0) {
    const std::string_view p = tables_.names[prefix];
    const bool prefixed = p.starts_with("xmlns:") && p.size() > 6;
    if (p != "xmlns" && !prefixed) {
      detail::fail("Invalid namespace declaration in binary XML");
    }
    tables_.qnames.push_back(qname{.ns = detail::xmlns_uri, .prefix = prefixed ? "xmlns" : "", .local = prefixed ? p.substr(6) : p});
  } else {
    tables_.qnames.push_back(qname{.ns = tables_.names[ns], .prefix = tables_.names[prefix], .local = tables_.names[local]});
  }
}

reader::tables reader::empty_tables() {
  return tables{.names = std::vector<std::string_view>(1, intern("")), .qnames = std::vector<std::optional<qname>>(1)};
}

void reader::flush_names() {
  tables_.names.resize(1);
  tables_.qnames.resize(1);
}

std::optional<std::uint8_t> reader::next_token() {
  for (;;) {
    if (pos_ >= data_.size()) {
      return std::nullopt;
    }
    const std::uint8_t t = data_[pos_++];
    switch (t) {
      case tok::name_def:
        add_name();
        break;
      case tok::qname_def:
        add_qname();
        break;
      case tok::nm_flush:
        flush_names();
        break;
      case tok::extn: {
        const std::size_t n = read_mb32();
        need(n);
        pos_ += n;
        break;
      }
      default:
        return t;
    }
  }
}

std::optional<std::uint8_t> reader::peek_token() {
  const std::optional<std::uint8_t> t = next_token();
  if (t) {
    --pos_;
  }
  return t;
}

void reader::read_header() {
  need(2);
  if (data_[pos_] != 0xDF || data_[pos_ + 1] != 0xFF) {
    detail::fail("Invalid binary XML signature at offset {}", pos_);
  }
  pos_ += 2;
  version_ = read_byte();
  if (version_ != 1 && version_ != 2) {
    detail::fail("Unsupported binary XML protocol version {}", version_);
  }
  need(2);
  const std::uint16_t codepage = detail::le<std::uint16_t>(data_.subspan(pos_));
  pos_ += 2;
  if (codepage != 1200) {
    detail::fail("Unsupported binary XML code page {}", codepage);
  }
  if (pos_ < data_.size() && data_[pos_] == tok::xml_decl) {
    ++pos_;
    skip_text();
    if (pos_ < data_.size() && data_[pos_] == tok::encoding) {
      ++pos_;
      skip_text();
    }
    if (read_byte() > 2) {
      detail::fail("Invalid standalone value in binary XML declaration");
    }
  }
}

}  // namespace binxml
