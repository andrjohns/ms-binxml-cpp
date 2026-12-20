#include "internal.h"

#include <utility>

namespace binxml {

namespace {

const std::string xml_uri = "http://www.w3.org/XML/1998/namespace";

[[noreturn]] void fail_token(const int token, const std::size_t offset) {
    detail::fail("Unexpected binary XML token " + detail::hex2(static_cast<unsigned int>(token)) + " at offset " + std::to_string(offset));
}

// ScanAttributes formats a declaration's value while the current token is still Element; the integer and
// date/time formatters dispatch on that token and throw.
bool decl_value_throws(const std::uint8_t token) {
    switch (token) {
        case tok::sql_bit:
        case tok::sql_tinyint:
        case tok::sql_smallint:
        case tok::sql_int:
        case tok::sql_bigint:
        case tok::xsd_byte:
        case tok::xsd_unsignedshort:
        case tok::xsd_unsignedint:
        case tok::xsd_unsignedlong:
        case tok::sql_datetime:
        case tok::sql_smalldatetime:
        case tok::xsd_time:
        case tok::xsd_date:
        case tok::xsd_datetime:
        case tok::xsd_katmai_date:
        case tok::xsd_katmai_datetime:
        case tok::xsd_katmai_time:
        case tok::xsd_katmai_dateoffset:
        case tok::xsd_katmai_datetimeoffset:
        case tok::xsd_katmai_timeoffset:
            return true;
        default:
            return false;
    }
}

}  // namespace

error::error(const std::string& message) : std::runtime_error(message) {}

bool is_value_token(const int token) {
    switch (token) {
        case tok::sql_bit:
        case tok::sql_tinyint:
        case tok::sql_smallint:
        case tok::sql_int:
        case tok::sql_bigint:
        case tok::sql_real:
        case tok::sql_float:
        case tok::sql_money:
        case tok::sql_smallmoney:
        case tok::sql_datetime:
        case tok::sql_smalldatetime:
        case tok::sql_decimal:
        case tok::sql_numeric:
        case tok::xsd_decimal:
        case tok::sql_uuid:
        case tok::sql_varbinary:
        case tok::sql_binary:
        case tok::sql_image:
        case tok::sql_udt:
        case tok::xsd_katmai_date:
        case tok::xsd_katmai_datetime:
        case tok::xsd_katmai_time:
        case tok::xsd_katmai_dateoffset:
        case tok::xsd_katmai_datetimeoffset:
        case tok::xsd_katmai_timeoffset:
        case tok::xsd_binhex:
        case tok::xsd_base64:
        case tok::sql_char:
        case tok::sql_varchar:
        case tok::sql_text:
        case tok::sql_nchar:
        case tok::sql_nvarchar:
        case tok::sql_ntext:
        case tok::xsd_boolean:
        case tok::xsd_time:
        case tok::xsd_datetime:
        case tok::xsd_date:
        case tok::xsd_byte:
        case tok::xsd_unsignedshort:
        case tok::xsd_unsignedint:
        case tok::xsd_unsignedlong:
        case tok::xsd_qname:
            return true;
        default:
            return false;
    }
}

reader::reader(const std::uint8_t* data, const std::size_t size)
    : data_(data),
      size_(size),
      pos_(0),
      version_(0),
      arena_(1, qname{std::string(), std::string(), std::string(), 0}),
      tables_(empty_tables()),
      depth_(0),
      pending_end_(false),
      pop_pending_(false),
      cdata_pending_(false),
      element_(&arena_.front()),
      empty_(false),
      text_{0, nullptr, 0},
      namespaces_{ns_decl{std::string(), std::string(), 0, true}, ns_decl{"xml", xml_uri, 0, true},
                  ns_decl{"xmlns", detail::xmlns_uri, 0, true}},
      ns_generation_(1) {
    read_header();
}

const qname& reader::element() const {
    return *element_;
}

bool reader::element_is_empty() const {
    return empty_;
}

const std::vector<attribute>& reader::attributes() const {
    return attributes_;
}

const value& reader::text() const {
    return text_;
}

const qname* reader::name(const std::uint32_t id) const {
    return id < tables_.qnames.size() ? tables_.qnames[id] : nullptr;
}

std::size_t reader::offset() const {
    return pos_;
}

const std::string* reader::lookup_namespace(const std::string& prefix) const {
    for (std::size_t i = namespaces_.size(); i > 0; --i) {
        if (namespaces_[i - 1].prefix == prefix) {
            return &namespaces_[i - 1].uri;
        }
    }
    return nullptr;
}

const qname* reader::xmlns_name(const std::string& prefix) {
    for (const qname* q : xmlns_names_) {
        if (q->prefix.empty() ? prefix.empty() : q->local == prefix) {
            return q;
        }
    }
    qname q;
    q.ns = detail::xmlns_uri;
    if (prefix.empty()) {
        q.local = "xmlns";
    } else {
        q.prefix = "xmlns";
        q.local = prefix;
    }
    q.serial = static_cast<std::uint32_t>(arena_.size());
    arena_.push_back(std::move(q));
    xmlns_names_.push_back(&arena_.back());
    return &arena_.back();
}

// PushNamespace: a rebinding must not contradict the element or attributes read so far.
void reader::push_namespace(const std::string& prefix, const std::string& uri, const bool implied) {
    if (prefix == "xml") {
        return;
    }
    for (std::size_t i = namespaces_.size(); i > 0; --i) {
        ns_decl& cur = namespaces_[i - 1];
        if (cur.prefix != prefix) {
            continue;
        }
        if (cur.uri == uri) {
            if (!implied && cur.implied && cur.depth == depth_) {
                cur.implied = false;
            }
            return;
        }
        if (element_->prefix == prefix && element_->ns != uri) {
            detail::fail("Prefix '" + prefix + "' cannot be remapped to '" + uri + "'");
        }
        if (!prefix.empty()) {
            for (const attribute& a : attributes_) {
                if (a.name->prefix == prefix && a.name->ns != uri) {
                    detail::fail("Prefix '" + prefix + "' cannot be remapped to '" + uri + "'");
                }
            }
        }
        break;
    }
    namespaces_.push_back(ns_decl{prefix, uri, depth_, implied});
    ++ns_generation_;
}

// Repeated element names stay no-ops until a declaration is pushed or popped.
void reader::push_element_namespace() {
    const std::uint32_t serial = element_->serial;
    if (serial < ns_checked_.size() && ns_checked_[serial] == ns_generation_) {
        return;
    }
    const std::uint64_t before = ns_generation_;
    push_namespace(element_->prefix, element_->ns, true);
    if (ns_generation_ == before) {
        if (serial >= ns_checked_.size()) {
            ns_checked_.resize(arena_.size(), 0);
        }
        ns_checked_[serial] = ns_generation_;
    }
}

void reader::pop_namespaces() {
    while (namespaces_.back().depth > depth_) {
        namespaces_.pop_back();
        ++ns_generation_;
    }
}

event reader::next() {
    if (pop_pending_) {
        pop_pending_ = false;
        pop_namespaces();
    }
    if (cdata_pending_) {
        cdata_pending_ = false;
        finish_cdata();
    }
    if (pending_end_) {
        pending_end_ = false;
        --depth_;
        pop_pending_ = true;
        return event::end_element;
    }
    for (;;) {
        const std::size_t at = pos_;
        const int t = next_token();
        switch (t) {
            case -1:
                if (depth_ > 0) {
                    detail::fail("Unexpected end of binary XML data inside an element");
                }
                return event::end_document;
            case tok::element:
                read_element();
                return event::start_element;
            case tok::end_elem:
                if (depth_ == 0) {
                    detail::fail("Unexpected end tag at offset " + std::to_string(at));
                }
                --depth_;
                pop_pending_ = true;
                return event::end_element;
            case tok::doc_type:
                detail::fail("DTD is prohibited in this XML document");
            case tok::pi:
                read_name_ref();
                skip_text();
                return event::other;
            case tok::comment:
                skip_text();
                return event::other;
            case tok::cdata:
                skip_text();
                cdata_pending_ = true;
                return event::cdata;
            case tok::nest:
                nested_.push_back(std::move(tables_));
                tables_ = empty_tables();
                read_header();
                break;
            case tok::end_nest:
                if (nested_.empty()) {
                    fail_token(t, at);
                }
                tables_ = std::move(nested_.back());
                nested_.pop_back();
                break;
            case tok::xml_text:
                detail::fail("Embedded text XML (token 0xED) is not supported");
            default:
                if (!is_value_token(t)) {
                    fail_token(t, at);
                }
                text_ = scan_value(static_cast<std::uint8_t>(t));
                check_no_value_list();
                return event::text;
        }
    }
}

void reader::read_element() {
    ++depth_;
    element_ = tables_.qnames[read_qname_ref()];
    attributes_.clear();
    empty_ = false;
    push_element_namespace();
    int t = peek_token();
    if (t == tok::attr) {
        scan_attributes();
        t = peek_token();
    }
    for (std::size_t i = namespaces_.size(); i > 0 && namespaces_[i - 1].depth == depth_; --i) {
        const ns_decl& d = namespaces_[i - 1];
        if (d.implied) {
            attributes_.push_back(attribute{xmlns_name(d.prefix), false, value{0, nullptr, 0}, &d.uri});
        }
    }
    if (t == tok::end_elem) {
        ++pos_;
        empty_ = true;
        pending_end_ = true;
    } else if (t == tok::sql_nvarchar) {
        // A zero-length string before EndElem only marks the element as non-empty.
        need(2);
        if (data_[pos_ + 1] == 0) {
            need(3);
            if (data_[pos_ + 2] == tok::end_elem) {
                pos_ += 2;
            }
        }
    }
}

// ScanAttributes; a declaration without a value binds the empty namespace unless it is the last attribute.
void reader::scan_attributes() {
    bool last_was_value = false;
    bool pending_decl = false;
    std::string decl_prefix;
    for (;;) {
        const std::size_t at = pos_;
        const int t = next_token();
        if (t == tok::end_attrs) {
            break;
        }
        if (t == tok::attr) {
            if (pending_decl) {
                push_namespace(decl_prefix, std::string(), false);
                pending_decl = false;
            }
            const qname* n = tables_.qnames[read_qname_ref()];
            if (n->prefix != "xml") {
                if (n->ns == detail::xmlns_uri) {
                    decl_prefix = n->local == "xmlns" ? std::string() : n->local;
                    pending_decl = true;
                } else if (!n->prefix.empty()) {
                    if (n->ns.empty()) {
                        detail::fail("Attribute prefix '" + n->prefix + "' is bound to an empty namespace");
                    }
                    push_namespace(n->prefix, n->ns, true);
                } else if (!n->ns.empty()) {
                    detail::fail("Attribute '" + n->local + "' has a namespace but no prefix");
                }
            }
            attributes_.push_back(attribute{n, false, value{0, nullptr, 0}, nullptr});
            last_was_value = false;
            continue;
        }
        if (!is_value_token(t)) {
            fail_token(t, at);
        }
        const value v = scan_value(static_cast<std::uint8_t>(t));
        if (last_was_value) {
            detail::fail("Lists of BinaryXml value tokens not supported.");
        }
        if (attributes_.empty()) {
            fail_token(t, at);
        }
        attributes_.back().has_value = true;
        attributes_.back().val = v;
        if (pending_decl) {
            if (decl_value_throws(v.token)) {
                detail::fail("Unexpected binary XML token " + detail::hex2(v.token) + " as a namespace declaration value");
            }
            push_namespace(decl_prefix, value_text(*this, v), false);
            pending_decl = false;
        }
        last_was_value = true;
    }
    for (std::size_t i = 0; i < attributes_.size(); ++i) {
        const qname& a = *attributes_[i].name;
        for (std::size_t j = i + 1; j < attributes_.size(); ++j) {
            const qname& b = *attributes_[j].name;
            if (a.local == b.local && a.ns == b.ns) {
                detail::fail("Duplicate attribute '" + a.local + "'");
            }
        }
    }
}

value reader::scan_value(const std::uint8_t token) {
    std::size_t fixed = 0;
    switch (token) {
        case tok::sql_bit:
        case tok::sql_tinyint:
        case tok::xsd_boolean:
        case tok::xsd_byte:
            fixed = 1;
            break;
        case tok::sql_smallint:
        case tok::xsd_unsignedshort:
            fixed = 2;
            break;
        case tok::sql_int:
        case tok::xsd_unsignedint:
        case tok::sql_real:
        case tok::sql_smallmoney:
        case tok::sql_smalldatetime:
            fixed = 4;
            break;
        case tok::sql_bigint:
        case tok::xsd_unsignedlong:
        case tok::sql_float:
        case tok::sql_money:
        case tok::sql_datetime:
        case tok::xsd_time:
        case tok::xsd_datetime:
        case tok::xsd_date:
            fixed = 8;
            break;
        case tok::sql_uuid:
            fixed = 16;
            break;
        case tok::sql_decimal:
        case tok::sql_numeric:
        case tok::xsd_decimal: {
            const std::size_t start = pos_;
            const std::size_t n = read_mb32();
            need(n);
            pos_ += n;
            if (pos_ - start < 4) {
                detail::fail("Truncated SqlDecimal value in binary XML");
            }
            return value{token, data_ + start, pos_ - start};
        }
        case tok::sql_varbinary:
        case tok::sql_binary:
        case tok::sql_image:
        case tok::sql_udt:
        case tok::xsd_binhex:
        case tok::xsd_base64:
        case tok::sql_char:
        case tok::sql_varchar:
        case tok::sql_text: {
            const std::size_t n = read_mb32();
            need(n);
            const value v{token, data_ + pos_, n};
            pos_ += n;
            if (token == tok::sql_char || token == tok::sql_varchar || token == tok::sql_text) {
                detail::decode_codepage(v);
            }
            return v;
        }
        case tok::sql_nvarchar:
        case tok::sql_nchar:
        case tok::sql_ntext: {
            const std::size_t units = read_mb32();
            need(2 * units);
            detail::check_utf16(data_ + pos_, units);
            const value v{token, data_ + pos_, 2 * units};
            pos_ += 2 * units;
            return v;
        }
        case tok::xsd_qname: {
            const std::size_t start = pos_;
            read_mb32();
            return value{token, data_ + start, pos_ - start};
        }
        case tok::xsd_katmai_date:
        case tok::xsd_katmai_datetime:
        case tok::xsd_katmai_time:
        case tok::xsd_katmai_dateoffset:
        case tok::xsd_katmai_datetimeoffset:
        case tok::xsd_katmai_timeoffset: {
            if (version_ < 2) {
                fail_token(token, pos_ - 1);
            }
            std::size_t n = 3;
            if (token != tok::xsd_katmai_date) {
                need(1);
                const std::uint8_t scale = data_[pos_];
                if (scale > 7) {
                    detail::fail("Arithmetic overflow: invalid date/time scale in binary XML");
                }
                const bool offset = token == tok::xsd_katmai_dateoffset || token == tok::xsd_katmai_datetimeoffset ||
                                    token == tok::xsd_katmai_timeoffset;
                n = (offset ? 6 : 4) + detail::katmai_time_length[scale];
            }
            need(n);
            const value v{token, data_ + pos_, n};
            pos_ += n;
            return v;
        }
        default:
            fail_token(token, pos_ - 1);
    }
    need(fixed);
    const value v{token, data_ + pos_, fixed};
    pos_ += fixed;
    return v;
}

void reader::check_no_value_list() {
    if (is_value_token(peek_token())) {
        detail::fail("Lists of BinaryXml value tokens not supported.");
    }
}

void reader::finish_cdata() {
    for (;;) {
        if (pos_ >= size_) {
            detail::fail("Missing EndCDATA token in binary XML");
        }
        const std::uint8_t t = data_[pos_];
        if (t == tok::cdata) {
            ++pos_;
            skip_text();
        } else if (t == tok::end_cdata) {
            ++pos_;
            return;
        } else {
            detail::fail("Missing EndCDATA token in binary XML");
        }
    }
}

}  // namespace binxml
