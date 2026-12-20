#include "internal.h"

#include <utility>

namespace binxml {

void reader::need(const std::size_t n) const {
    if (size_ - pos_ < n) {
        detail::fail("Unexpected end of binary XML data at offset " + std::to_string(pos_));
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
    u += static_cast<std::uint32_t>(b & 0x7FU) << 7;
    if (b > 0x7F) {
        b = read_byte();
        u += static_cast<std::uint32_t>(b & 0x7FU) << 14;
        if (b > 0x7F) {
            b = read_byte();
            u += static_cast<std::uint32_t>(b & 0x7FU) << 21;
            if (b > 0x7F) {
                b = read_byte();
                if (b > 7) {
                    detail::fail("Binary XML length value too big at offset " + std::to_string(pos_));
                }
                u += static_cast<std::uint32_t>(b & 0x07U) << 28;
            }
        }
    }
    return u;
}

std::string reader::read_name_text() {
    const std::size_t units = read_mb32();
    need(2 * units);
    const std::string s = utf16_to_utf8(data_ + pos_, units);
    pos_ += 2 * units;
    return s;
}

void reader::skip_text() {
    const std::size_t units = read_mb32();
    need(2 * units);
    pos_ += 2 * units;
}

std::uint32_t reader::read_name_ref() {
    const std::uint32_t id = read_mb32();
    if (id >= tables_.names.size()) {
        detail::fail("Invalid binary XML name id at offset " + std::to_string(pos_));
    }
    return id;
}

// Id 0 and (0, 0, 0) definitions pass .NET's range check but index an unset QName, which then throws.
std::uint32_t reader::read_qname_ref() {
    const std::uint32_t id = read_mb32();
    if (name(id) == nullptr) {
        detail::fail("Invalid binary XML qname id at offset " + std::to_string(pos_));
    }
    return id;
}

void reader::add_name() {
    tables_.names.push_back(read_name_text());
}

void reader::add_qname() {
    const std::uint32_t ns = read_name_ref();
    const std::uint32_t prefix = read_name_ref();
    const std::uint32_t local = read_name_ref();
    if (local == 0 && prefix == 0 && ns == 0) {
        // .NET leaves the entry unset; any use of it throws.
        tables_.qnames.push_back(nullptr);
        return;
    }
    qname q;
    if (local == 0) {
        const std::string& p = tables_.names[prefix];
        if (p.compare(0, 5, "xmlns") != 0 || (p.size() > 5 && (p.size() == 6 || p[5] != ':'))) {
            detail::fail("Invalid namespace declaration in binary XML");
        }
        if (p.size() > 5) {
            q.local = p.substr(6);
            q.prefix = "xmlns";
        } else {
            q.local = p;
        }
        q.ns = detail::xmlns_uri;
    } else {
        q.ns = tables_.names[ns];
        q.prefix = tables_.names[prefix];
        q.local = tables_.names[local];
    }
    q.serial = static_cast<std::uint32_t>(arena_.size());
    arena_.push_back(std::move(q));
    tables_.qnames.push_back(&arena_.back());
}

reader::tables reader::empty_tables() const {
    return tables{std::vector<std::string>(1), std::vector<const qname*>(1, nullptr)};
}

void reader::flush_names() {
    tables_ = empty_tables();
}

int reader::next_token() {
    for (;;) {
        if (pos_ >= size_) {
            return -1;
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

int reader::peek_token() {
    const int t = next_token();
    if (t != -1) {
        --pos_;
    }
    return t;
}

void reader::read_header() {
    need(2);
    if (data_[pos_] != 0xDF || data_[pos_ + 1] != 0xFF) {
        detail::fail("Invalid binary XML signature at offset " + std::to_string(pos_));
    }
    pos_ += 2;
    version_ = read_byte();
    if (version_ != 1 && version_ != 2) {
        detail::fail("Unsupported binary XML protocol version " + std::to_string(version_));
    }
    need(2);
    const std::uint16_t codepage = detail::le16(data_ + pos_);
    pos_ += 2;
    if (codepage != 1200) {
        detail::fail("Unsupported binary XML code page " + std::to_string(codepage));
    }
    if (pos_ < size_ && data_[pos_] == tok::xml_decl) {
        ++pos_;
        skip_text();
        if (pos_ < size_ && data_[pos_] == tok::encoding) {
            ++pos_;
            skip_text();
        }
        if (read_byte() > 2) {
            detail::fail("Invalid standalone value in binary XML declaration");
        }
    }
}

}  // namespace binxml
