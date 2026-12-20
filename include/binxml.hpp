#ifndef MS_BINXML_HPP
#define MS_BINXML_HPP

// Port of System.Xml.XmlSqlBinaryReader and SqlUtils.cs (dotnet/runtime, MIT), with SqlXml.CreateReader settings.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace binxml {

class error : public std::runtime_error {
public:
  explicit error(const std::string& message);
};

namespace tok {
constexpr std::uint8_t sql_smallint = 0x01;
constexpr std::uint8_t sql_int = 0x02;
constexpr std::uint8_t sql_real = 0x03;
constexpr std::uint8_t sql_float = 0x04;
constexpr std::uint8_t sql_money = 0x05;
constexpr std::uint8_t sql_bit = 0x06;
constexpr std::uint8_t sql_tinyint = 0x07;
constexpr std::uint8_t sql_bigint = 0x08;
constexpr std::uint8_t sql_uuid = 0x09;
constexpr std::uint8_t sql_decimal = 0x0A;
constexpr std::uint8_t sql_numeric = 0x0B;
constexpr std::uint8_t sql_binary = 0x0C;
constexpr std::uint8_t sql_char = 0x0D;
constexpr std::uint8_t sql_nchar = 0x0E;
constexpr std::uint8_t sql_varbinary = 0x0F;
constexpr std::uint8_t sql_varchar = 0x10;
constexpr std::uint8_t sql_nvarchar = 0x11;
constexpr std::uint8_t sql_datetime = 0x12;
constexpr std::uint8_t sql_smalldatetime = 0x13;
constexpr std::uint8_t sql_smallmoney = 0x14;
constexpr std::uint8_t sql_text = 0x16;
constexpr std::uint8_t sql_image = 0x17;
constexpr std::uint8_t sql_ntext = 0x18;
constexpr std::uint8_t sql_udt = 0x1B;
constexpr std::uint8_t xsd_katmai_timeoffset = 0x7A;
constexpr std::uint8_t xsd_katmai_datetimeoffset = 0x7B;
constexpr std::uint8_t xsd_katmai_dateoffset = 0x7C;
constexpr std::uint8_t xsd_katmai_time = 0x7D;
constexpr std::uint8_t xsd_katmai_datetime = 0x7E;
constexpr std::uint8_t xsd_katmai_date = 0x7F;
constexpr std::uint8_t xsd_time = 0x81;
constexpr std::uint8_t xsd_datetime = 0x82;
constexpr std::uint8_t xsd_date = 0x83;
constexpr std::uint8_t xsd_binhex = 0x84;
constexpr std::uint8_t xsd_base64 = 0x85;
constexpr std::uint8_t xsd_boolean = 0x86;
constexpr std::uint8_t xsd_decimal = 0x87;
constexpr std::uint8_t xsd_byte = 0x88;
constexpr std::uint8_t xsd_unsignedshort = 0x89;
constexpr std::uint8_t xsd_unsignedint = 0x8A;
constexpr std::uint8_t xsd_unsignedlong = 0x8B;
constexpr std::uint8_t xsd_qname = 0x8C;
constexpr std::uint8_t nm_flush = 0xE9;
constexpr std::uint8_t extn = 0xEA;
constexpr std::uint8_t end_nest = 0xEB;
constexpr std::uint8_t nest = 0xEC;
constexpr std::uint8_t xml_text = 0xED;
constexpr std::uint8_t qname_def = 0xEF;
constexpr std::uint8_t name_def = 0xF0;
constexpr std::uint8_t end_cdata = 0xF1;
constexpr std::uint8_t cdata = 0xF2;
constexpr std::uint8_t comment = 0xF3;
constexpr std::uint8_t pi = 0xF4;
constexpr std::uint8_t end_attrs = 0xF5;
constexpr std::uint8_t attr = 0xF6;
constexpr std::uint8_t end_elem = 0xF7;
constexpr std::uint8_t element = 0xF8;
constexpr std::uint8_t subset = 0xF9;
constexpr std::uint8_t public_id = 0xFA;
constexpr std::uint8_t system_id = 0xFB;
constexpr std::uint8_t doc_type = 0xFC;
constexpr std::uint8_t encoding = 0xFD;
constexpr std::uint8_t xml_decl = 0xFE;
}  // namespace tok

// Views into the reader, valid for its lifetime.
struct qname {
  std::string_view ns;
  std::string_view prefix;
  std::string_view local;
  // Unique per definition for the reader's lifetime; ids in the token stream are not (NmFlush, Nest).
  std::size_t serial;
};

// Token payload, checked by the reader that made it; for decimals it starts at the length byte, as in .NET.
class value {
public:
  value() = default;
  std::uint8_t token() const { return token_; }
  std::span<const std::uint8_t> data() const { return data_; }

private:
  friend class reader;
  value(const std::uint8_t token, const std::span<const std::uint8_t> data) : token_(token), data_(data) {}
  std::uint8_t token_ = 0;
  std::span<const std::uint8_t> data_;
};

struct attribute {
  const qname* name;
  bool has_value;
  value val;
  // Set for the xmlns attributes XmlSqlBinaryReader synthesises for undeclared prefixes.
  std::optional<std::string_view> implied;
};

enum class event { start_element, end_element, text, cdata, other, end_document };

class reader {
public:
  explicit reader(std::span<const std::uint8_t> data);
  // A copy's names and attributes would point into the original.
  reader(const reader&) = delete;
  reader& operator=(const reader&) = delete;
  reader(reader&&) = default;
  reader& operator=(reader&&) = default;

  event next();
  const qname& element() const;
  bool element_is_empty() const;
  const std::vector<attribute>& attributes() const;
  const value& text() const;
  // Current qname table entry (as xsd:QName values resolve), or null if the id is unset or out of range.
  const qname* name(std::uint32_t id) const;
  std::size_t offset() const;
  // XmlReader.LookupNamespace: empty when the prefix is unbound. Scopes close on the call after end_element.
  // Like element(), attributes() and text(), the result is valid until the next call to next().
  std::optional<std::string_view> lookup_namespace(std::string_view prefix) const;

private:
  struct tables {
    std::vector<std::string_view> names;
    std::vector<const qname*> qnames;
  };

  struct ns_decl {
    std::string_view prefix;
    // A name, or the formatted value of an xmlns attribute.
    std::variant<std::string_view, std::string> uri;
    std::size_t depth;
    bool implied;
  };

  std::span<const std::uint8_t> data_;
  std::size_t pos_;
  int version_;
  // Names and resolved qnames stay valid after the tables that defined them are flushed.
  // Name blocks are never filled past their reserved capacity, so stored names never move.
  std::deque<std::vector<char>> name_blocks_;
  std::deque<qname> arena_;
  tables tables_;
  std::vector<tables> nested_;
  std::size_t depth_;
  bool pending_end_;
  bool pop_pending_;
  // As FinishCDATA: the chunks after the first are checked on the following call.
  bool cdata_pending_;
  const qname* element_;
  bool empty_;
  std::vector<attribute> attributes_;
  value text_;
  // Only read_element pushes, before it points implied attributes at the uris.
  std::vector<ns_decl> namespaces_;
  std::vector<const qname*> xmlns_names_;
  // Per qname serial: the namespaces_ generation at which its element binding was last found unchanged.
  std::vector<std::uint64_t> ns_checked_;
  std::uint64_t ns_generation_;

  void need(std::size_t n) const;
  std::uint8_t read_byte();
  std::uint32_t read_mb32();
  std::string read_name_text();
  std::string_view store_name(std::string_view s);
  void skip_text();
  std::uint32_t read_name_ref();
  std::uint32_t read_qname_ref();
  void add_name();
  void add_qname();
  const qname* xmlns_name(std::string_view prefix);
  void push_namespace(std::string_view prefix, std::variant<std::string_view, std::string> uri, bool implied);
  void push_element_namespace();
  void pop_namespaces();
  void flush_names();
  tables empty_tables() const;
  std::optional<std::uint8_t> next_token();
  std::optional<std::uint8_t> peek_token();
  void read_header();
  void read_element();
  void scan_attributes();
  value scan_value(std::uint8_t token);
  void check_no_value_list();
  void finish_cdata();
};

// XmlSqlBinaryReader.Value.
std::string value_text(const reader& r, const value& v);
std::string attribute_text(const reader& r, const attribute& a);

// Typed values are empty when the token is not of that type.
// Integer tokens that fit int64 (everything but xsd:unsignedLong above INT64_MAX).
std::optional<std::int64_t> value_int64(const value& v);
std::optional<std::uint64_t> value_uint64(const value& v);  // xsd:unsignedLong
std::optional<double> value_double(const value& v);         // SQL_FLOAT
std::optional<float> value_float(const value& v);           // SQL_REAL
// Tokens whose ValueType is DateTime: ValueAsDateTime ticks with the local zone taken as UTC; throws if unrepresentable.
std::optional<std::int64_t> value_datetime_ticks(const value& v);
bool value_is_binary(const value& v);
// XmlNodeType.Whitespace: Unicode string tokens holding only space, tab, CR or LF (or nothing).
bool value_is_whitespace(const value& v);

}  // namespace binxml

#endif
