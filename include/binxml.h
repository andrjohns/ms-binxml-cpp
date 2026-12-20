#ifndef MS_BINXML_H
#define MS_BINXML_H

// Port of System.Xml.XmlSqlBinaryReader and SqlUtils.cs (dotnet/runtime, MIT), with SqlXml.CreateReader settings.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <stdexcept>
#include <string>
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

struct qname {
    std::string ns;
    std::string prefix;
    std::string local;
    // Unique per definition for the reader's lifetime; ids in the token stream are not (NmFlush, Nest).
    std::uint32_t serial;
};

// Token payload; for decimals it starts at the length byte, as in .NET.
struct value {
    std::uint8_t token;
    const std::uint8_t* data;
    std::size_t size;
};

struct attribute {
    const qname* name;
    bool has_value;
    value val;
    // Set for the xmlns attributes XmlSqlBinaryReader synthesises for undeclared prefixes.
    const std::string* implied;
};

enum class event { start_element, end_element, text, cdata, other, end_document };

class reader {
public:
    reader(const std::uint8_t* data, std::size_t size);

    event next();
    const qname& element() const;
    bool element_is_empty() const;
    const std::vector<attribute>& attributes() const;
    const value& text() const;
    // Current qname table entry (as xsd:QName values resolve), or null if the id is unset or out of range.
    const qname* name(std::uint32_t id) const;
    std::size_t offset() const;
    // XmlReader.LookupNamespace: null when the prefix is unbound. Scopes close on the call after end_element.
    // Like element(), attributes() and text(), the result is valid until the next call to next().
    const std::string* lookup_namespace(const std::string& prefix) const;

private:
    struct tables {
        std::vector<std::string> names;
        std::vector<const qname*> qnames;
    };

    struct ns_decl {
        std::string prefix;
        std::string uri;
        std::size_t depth;
        bool implied;
    };

    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t pos_;
    int version_;
    // Resolved names stay valid after the tables that defined them are flushed.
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
    void skip_text();
    std::uint32_t read_name_ref();
    std::uint32_t read_qname_ref();
    void add_name();
    void add_qname();
    const qname* xmlns_name(const std::string& prefix);
    void push_namespace(const std::string& prefix, const std::string& uri, bool implied);
    void push_element_namespace();
    void pop_namespaces();
    void flush_names();
    tables empty_tables() const;
    int next_token();
    int peek_token();
    void read_header();
    void read_element();
    void scan_attributes();
    value scan_value(std::uint8_t token);
    void check_no_value_list();
    void finish_cdata();
};

bool is_value_token(int token);

std::string utf16_to_utf8(const std::uint8_t* data, std::size_t units);

// XmlSqlBinaryReader.Value.
std::string value_text(const reader& r, const value& v);
std::string attribute_text(const reader& r, const attribute& a);

// Integer tokens that fit int64 (everything but xsd:unsignedLong above INT64_MAX).
bool value_int64(const value& v, std::int64_t& out);
bool value_is_unsigned_long(const value& v);
std::uint64_t value_uint64(const value& v);
double value_double(const value& v);
float value_float(const value& v);
// Tokens whose ValueType is DateTime; the ticks are ValueAsDateTime with the local zone taken as UTC.
bool value_is_datetime(const value& v);
std::int64_t value_datetime_ticks(const value& v);
bool value_is_binary(const value& v);
// XmlNodeType.Whitespace: Unicode string tokens holding only space, tab, CR or LF (or nothing).
bool value_is_whitespace(const value& v);

std::string format_double(double v);
std::string format_float(float v);

// Proleptic Gregorian dates as .NET DateTime ticks (100 ns since 0001-01-01).
struct civil {
    int year;
    int month;
    int day;
};

bool valid_date(int y, int m, int d);
std::int64_t date_ticks(int y, int m, int d);
civil civil_from_ticks(std::int64_t ticks);

}  // namespace binxml

#endif
