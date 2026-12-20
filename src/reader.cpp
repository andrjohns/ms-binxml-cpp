#include "internal.hpp"

#include <utility>

namespace binxml {

namespace detail {

constexpr std::string_view xml_uri = "http://www.w3.org/XML/1998/namespace";

static std::string_view view(const std::variant<std::string_view, std::string>& s) {
  return std::visit([](const auto& x) { return std::string_view(x); }, s);
}

// Unprefixed xsd:QName values view the name, so repeated declarations do not copy it.
static std::variant<std::string_view, std::string> declared_uri(const reader& r, const value& v) {
  if (v.token() == tok::xsd_qname) {
    const qname& q = detail::qname_value(r, v);
    if (q.prefix.empty()) {
      return q.local;
    }
  }
  return binxml::value_text(r, v);
}

[[noreturn]] static void fail_token(const std::uint8_t token, const std::size_t offset) {
  detail::fail("Unexpected binary XML token 0x{:02X} at offset {}", token, offset);
}

static bool is_value_token(const std::uint8_t token) {
  return token_table[token].kind != value_kind::none;
}

}  // namespace detail

error::error(const std::string& message) : std::runtime_error(message) {}

reader::reader(const std::span<const std::uint8_t> data)
  : data_(data),
    pos_(0),
    version_(0),
    arena_(1, qname{}),
    tables_(empty_tables()),
    depth_(0),
    pending_end_(false),
    pop_pending_(false),
    cdata_pending_(false),
    element_(&arena_.front()),
    empty_(false),
    text_{},
    namespaces_{ns_decl{.prefix = "", .uri = std::string_view(), .depth = 0, .implied = true},
                ns_decl{.prefix = "xml", .uri = detail::xml_uri, .depth = 0, .implied = true},
                ns_decl{.prefix = "xmlns", .uri = detail::xmlns_uri, .depth = 0, .implied = true}},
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

std::optional<std::string_view> reader::lookup_namespace(const std::string_view prefix) const {
  for (std::size_t i = namespaces_.size(); i > 0; --i) {
    if (namespaces_[i - 1].prefix == prefix) {
      return detail::view(namespaces_[i - 1].uri);
    }
  }
  return std::nullopt;
}

const qname* reader::xmlns_name(const std::string_view prefix) {
  for (const qname* const q : xmlns_names_) {
    if (q->prefix.empty() ? prefix.empty() : q->local == prefix) {
      return q;
    }
  }
  arena_.push_back(qname{.ns = detail::xmlns_uri,
                         .prefix = prefix.empty() ? "" : "xmlns",
                         .local = prefix.empty() ? "xmlns" : prefix,
                         .serial = arena_.size()});
  xmlns_names_.push_back(&arena_.back());
  return &arena_.back();
}

// PushNamespace: a rebinding must not contradict the element or attributes read so far.
void reader::push_namespace(const std::string_view prefix, std::variant<std::string_view, std::string> uri, const bool implied) {
  if (prefix == "xml") {
    return;
  }
  const std::string_view u = detail::view(uri);
  for (std::size_t i = namespaces_.size(); i > 0; --i) {
    ns_decl& cur = namespaces_[i - 1];
    if (cur.prefix != prefix) {
      continue;
    }
    if (detail::view(cur.uri) == u) {
      if (!implied && cur.implied && cur.depth == depth_) {
        cur.implied = false;
      }
      return;
    }
    if (element_->prefix == prefix && element_->ns != u) {
      detail::fail("Prefix '{}' cannot be remapped to '{}'", prefix, u);
    }
    if (!prefix.empty()) {
      for (const attribute& a : attributes_) {
        if (a.name->prefix == prefix && a.name->ns != u) {
          detail::fail("Prefix '{}' cannot be remapped to '{}'", prefix, u);
        }
      }
    }
    break;
  }
  namespaces_.push_back(ns_decl{.prefix = prefix, .uri = std::move(uri), .depth = depth_, .implied = implied});
  ++ns_generation_;
}

// Repeated element names stay no-ops until a declaration is pushed or popped.
void reader::push_element_namespace() {
  const std::size_t serial = element_->serial;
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
    const std::optional<std::uint8_t> t = next_token();
    if (!t) {
      if (depth_ > 0) {
        detail::fail("Unexpected end of binary XML data inside an element");
      }
      return event::end_document;
    }
    switch (*t) {
      case tok::element:
        read_element();
        return event::start_element;
      case tok::end_elem:
        if (depth_ == 0) {
          detail::fail("Unexpected end tag at offset {}", at);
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
          detail::fail_token(*t, at);
        }
        tables_ = std::move(nested_.back());
        nested_.pop_back();
        break;
      case tok::xml_text:
        detail::fail("Embedded text XML (token 0xED) is not supported");
      default:
        if (!detail::is_value_token(*t)) {
          detail::fail_token(*t, at);
        }
        text_ = scan_value(*t);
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
  std::optional<std::uint8_t> t = peek_token();
  if (t == tok::attr) {
    scan_attributes();
    t = peek_token();
  }
  for (std::size_t i = namespaces_.size(); i > 0 && namespaces_[i - 1].depth == depth_; --i) {
    const ns_decl& d = namespaces_[i - 1];
    if (d.implied) {
      attributes_.push_back(attribute{.name = xmlns_name(d.prefix), .has_value = false, .val = {}, .implied = std::get<std::string_view>(d.uri)});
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
  std::string_view decl_prefix;
  for (;;) {
    const std::size_t at = pos_;
    const std::optional<std::uint8_t> t = next_token();
    if (!t) {
      detail::fail("Unexpected end of binary XML data at offset {}", at);
    }
    if (*t == tok::end_attrs) {
      break;
    }
    if (*t == tok::attr) {
      if (pending_decl) {
        push_namespace(decl_prefix, {}, false);
        pending_decl = false;
      }
      const qname* const n = tables_.qnames[read_qname_ref()];
      if (n->prefix != "xml") {
        if (n->ns == detail::xmlns_uri) {
          decl_prefix = n->local == "xmlns" ? std::string_view() : n->local;
          pending_decl = true;
        } else if (!n->prefix.empty()) {
          if (n->ns.empty()) {
            detail::fail("Attribute prefix '{}' is bound to an empty namespace", n->prefix);
          }
          push_namespace(n->prefix, n->ns, true);
        } else if (!n->ns.empty()) {
          detail::fail("Attribute '{}' has a namespace but no prefix", n->local);
        }
      }
      attributes_.push_back(attribute{.name = n, .has_value = false, .val = {}, .implied = std::nullopt});
      last_was_value = false;
      continue;
    }
    if (!detail::is_value_token(*t)) {
      detail::fail_token(*t, at);
    }
    const value v = scan_value(*t);
    if (last_was_value) {
      detail::fail("Lists of BinaryXml value tokens not supported.");
    }
    if (attributes_.empty()) {
      detail::fail_token(*t, at);
    }
    attributes_.back().has_value = true;
    attributes_.back().val = v;
    if (pending_decl) {
      // ScanAttributes formats the value while the current token is still Element; the integer and date/time
      // formatters dispatch on that token and throw.
      const detail::value_kind k = detail::token_table[v.token()].kind;
      if (k == detail::value_kind::integer || k == detail::value_kind::datetime || k == detail::value_kind::katmai) {
        detail::fail("Unexpected binary XML token 0x{:02X} as a namespace declaration value", v.token());
      }
      push_namespace(decl_prefix, detail::declared_uri(*this, v), false);
      pending_decl = false;
    }
    last_was_value = true;
  }
  for (std::size_t i = 0; i < attributes_.size(); ++i) {
    const qname& a = *attributes_[i].name;
    for (std::size_t j = i + 1; j < attributes_.size(); ++j) {
      const qname& b = *attributes_[j].name;
      if (a.local == b.local && a.ns == b.ns) {
        detail::fail("Duplicate attribute '{}'", a.local);
      }
    }
  }
}

value reader::scan_value(const std::uint8_t token) {
  const detail::token_info& info = detail::token_table[token];
  const std::size_t start = pos_;
  std::size_t n = info.size;
  switch (info.kind) {
    case detail::value_kind::none:
      detail::fail_token(token, pos_ - 1);
    case detail::value_kind::decimal:
      n = read_mb32();
      need(n);
      pos_ += n;
      if (pos_ - start < 4) {
        detail::fail("Truncated SqlDecimal value in binary XML");
      }
      return value{token, data_.subspan(start, pos_ - start)};
    case detail::value_kind::qname:
      read_mb32();
      return value{token, data_.subspan(start, pos_ - start)};
    case detail::value_kind::binary:
    case detail::value_kind::binhex:
    case detail::value_kind::codepage:
      n = read_mb32();
      break;
    case detail::value_kind::utf16:
      n = read_mb32();
      n *= 2;
      break;
    case detail::value_kind::katmai:
      if (version_ < 2) {
        detail::fail_token(token, pos_ - 1);
      }
      if (token != tok::xsd_katmai_date) {
        need(1);
        const std::uint8_t scale = data_[pos_];
        if (scale > 7) {
          detail::fail("Arithmetic overflow: invalid date/time scale in binary XML");
        }
        n += detail::katmai_time_length[scale];
      }
      break;
    case detail::value_kind::integer:
    case detail::value_kind::boolean:
    case detail::value_kind::floating:
    case detail::value_kind::money:
    case detail::value_kind::uuid:
    case detail::value_kind::datetime:
      break;
  }
  need(n);
  const value v{token, data_.subspan(pos_, n)};
  if (info.kind == detail::value_kind::codepage) {
    detail::decode_codepage(v);
  } else if (info.kind == detail::value_kind::utf16) {
    detail::check_utf16(v.data());
  }
  pos_ += n;
  return v;
}

void reader::check_no_value_list() {
  const std::optional<std::uint8_t> t = peek_token();
  if (t && detail::is_value_token(*t)) {
    detail::fail("Lists of BinaryXml value tokens not supported.");
  }
}

void reader::finish_cdata() {
  for (;;) {
    if (pos_ >= data_.size()) {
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
