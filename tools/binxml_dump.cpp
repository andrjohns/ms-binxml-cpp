// Prints the node stream of an MS-BINXML document in the format of test/oracle (XmlSqlBinaryReader).

#include "binxml.hpp"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace binxml_dump {

constexpr std::string_view xmlns_uri = "http://www.w3.org/2000/xmlns/";

static std::string esc(const std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (const char c : s) {
    switch (c) {
      case '\\':
        out += "\\\\";
        break;
      case '\t':
        out += "\\t";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      default:
        out.push_back(c);
    }
  }
  return out;
}

static std::string element_block(const binxml::reader& r, const std::size_t depth) {
  const binxml::qname& q = r.element();
  std::string out = "S\t" + std::to_string(depth) + "\t" + binxml_dump::esc(q.prefix) + "\t" + binxml_dump::esc(q.local) + "\t" + binxml_dump::esc(q.ns) + "\t" +
                    (r.element_is_empty() ? "1" : "0") + "\n";
  std::set<std::string_view> prefixes;
  prefixes.insert(q.prefix);
  for (const binxml::attribute& a : r.attributes()) {
    const binxml::qname& n = a.name;
    out += "A\t" + binxml_dump::esc(n.prefix) + "\t" + binxml_dump::esc(n.local) + "\t" + binxml_dump::esc(n.ns) + "\t" + binxml_dump::esc(binxml::attribute_text(r, a)) + "\n";
    if (n.ns == xmlns_uri) {
      prefixes.insert(n.local == "xmlns" ? std::string_view() : n.local);
    } else if (!n.prefix.empty()) {
      prefixes.insert(n.prefix);
    }
  }
  for (const std::string_view p : prefixes) {
    const std::optional<std::string_view> uri = r.lookup_namespace(p);
    out += "N\t" + binxml_dump::esc(p) + "\t" + (uri ? binxml_dump::esc(*uri) : std::string("\\N")) + "\n";
  }
  return out;
}

static std::string text_block(const binxml::reader& r, const std::size_t depth) {
  const binxml::value& v = r.text();
  std::string out = (binxml::value_is_whitespace(v) ? "W\t" : "T\t") + std::to_string(depth) + "\t" + binxml_dump::esc(binxml::value_text(r, v));
  try {
    const std::optional<std::int64_t> ticks = binxml::value_datetime_ticks(v);
    if (ticks) {
      out += "\t" + std::to_string(*ticks);
    }
  } catch (const binxml::error&) {
    out += "\t!";
  }
  return out + "\n";
}

static std::string dump(const std::vector<std::uint8_t>& data, const bool xpress) {
  std::string out;
  try {
    const std::vector<std::uint8_t> plain = xpress ? binxml::decompress_xpress(data) : std::vector<std::uint8_t>();
    binxml::reader r(xpress ? plain : data);
    std::size_t depth = 0;
    bool skip_end = false;
    for (;;) {
      const binxml::event e = r.next();
      if (e == binxml::event::end_document) {
        break;
      }
      switch (e) {
        case binxml::event::start_element:
          out += binxml_dump::element_block(r, depth);
          if (r.element_is_empty()) {
            skip_end = true;
          } else {
            ++depth;
          }
          break;
        case binxml::event::end_element:
          if (skip_end) {
            skip_end = false;
          } else {
            --depth;
            out += "E\t" + std::to_string(depth) + "\n";
          }
          break;
        case binxml::event::text:
          out += binxml_dump::text_block(r, depth);
          break;
        case binxml::event::cdata:
          out += "C\t" + std::to_string(depth) + "\n";
          break;
        default:
          out += "O\t" + std::to_string(depth) + "\n";
          break;
      }
    }
  } catch (const binxml::error& e) {
    out += "#error\n";
    std::fprintf(stderr, "binxml_dump: %s\n", e.what());
  }
  return out;
}

}  // namespace binxml_dump

int main(const int argc, char** const argv) {
  const bool xpress = argc == 3 && std::string_view(argv[1]) == "-x";
  if (argc != 2 && !xpress) {
    std::fprintf(stderr, "usage: binxml_dump [-x] FILE   (-x: input has XMLA transport compression)\n");
    return 2;
  }
  const char* const path = argv[argc - 1];
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    std::fprintf(stderr, "binxml_dump: cannot open %s\n", path);
    return 2;
  }
  const std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const std::string out = binxml_dump::dump(data, xpress);
#ifdef _WIN32
  _setmode(_fileno(stdout), _O_BINARY);  // keep LF line endings, as the oracle writes
#endif
  std::fwrite(out.data(), 1, out.size(), stdout);
  return 0;
}
