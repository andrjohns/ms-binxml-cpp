"""Writes MS-BINXML reader fixtures (FILE.bin) into a directory; test/oracle produces the expected FILE.txt."""
import struct
import sys
from pathlib import Path

XMLNS = "http://www.w3.org/2000/xmlns/"


def mb(n: int) -> bytes:
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def utf16(s: str) -> bytes:
    raw = s.encode("utf-16-le", "surrogatepass")
    return mb(len(raw) // 2) + raw


def units16(units: list) -> bytes:
    return mb(len(units)) + b"".join(struct.pack("<H", u) for u in units)


# ---- value tokens -------------------------------------------------------------------------
def nvarchar(s: str) -> bytes:
    return b"\x11" + utf16(s)


def nchar(s: str) -> bytes:
    return b"\x0e" + utf16(s)


def ntext(s: str) -> bytes:
    return b"\x18" + utf16(s)


def fixed(tok: int, fmt: str, v) -> bytes:
    return bytes([tok]) + struct.pack(fmt, v)


def decimal(tok: int, prec: int, scale: int, value: int, nlen: int = 0) -> bytes:
    mag = abs(value)
    words = []
    while mag:
        words.append(mag & 0xFFFFFFFF)
        mag >>= 32
    n = max(len(words), 1, nlen)
    words += [0] * (n - len(words))
    # The length byte doubles as the mb32 size of the token payload.
    length = {1: 7, 2: 11, 3: 15, 4: 19}[n]
    body = bytes([length, prec, scale, 0 if value < 0 else 1]) + b"".join(struct.pack("<I", w) for w in words)
    return bytes([tok]) + body


def blob(tok: int, data: bytes) -> bytes:
    return bytes([tok]) + mb(len(data)) + data


def cptext(tok: int, codepage: int, data: bytes) -> bytes:
    return bytes([tok]) + mb(len(data) + 4) + struct.pack("<i", codepage) + data


def sqldatetime(days: int, ticks300: int) -> bytes:
    return b"\x12" + struct.pack("<iI", days, ticks300)


def smalldatetime(days: int, minutes: int) -> bytes:
    return b"\x13" + struct.pack("<hH", days, minutes)


def xsd_datetime(y, mo, d, h, mi, s, ms) -> bytes:
    v = (((((((y + 9999) * 12 + (mo - 1)) * 31 + (d - 1)) * 24 + h) * 60 + mi) * 60 + s) * 1000 + ms) * 4
    return b"\x82" + struct.pack("<q", v)


def xsd_date_days(days: int, zone_adj: int) -> bytes:
    """zone_adj is MS-BINXML's TimeZoneAdj: the UTC offset in minutes negated, so 600 encodes -10:00."""
    return b"\x83" + struct.pack("<q", (days * (29 * 60) + (zone_adj + 14 * 60)) * 4)


def xsd_date(y, mo, d, zone_adj) -> bytes:
    return xsd_date_days(((y + 9999) * 12 + (mo - 1)) * 31 + (d - 1), zone_adj)


def xsd_time(h, mi, s, ms) -> bytes:
    return b"\x81" + struct.pack("<q", (((h * 60 + mi) * 60 + s) * 1000 + ms) * 4)


def ktime(scale: int, units: int) -> bytes:
    n = 3 if scale <= 2 else (4 if scale <= 4 else 5)
    return bytes([scale]) + units.to_bytes(n, "little")


def kdate(days: int) -> bytes:
    return days.to_bytes(3, "little")


def katmai(tok: int, scale: int, units: int, days: int, zone=None) -> bytes:
    out = bytes([tok]) + ktime(scale, units) + kdate(days)
    return out if zone is None else out + struct.pack("<h", zone)


# ---- document writer ----------------------------------------------------------------------
class Doc:
    def __init__(self, version: int = 2, header: bool = True):
        self.b = bytearray(b"\xdf\xff" + bytes([version]) + b"\xb0\x04" if header else b"")
        self.names = {"": 0}
        self.qnames = {}

    def name(self, s: str) -> int:
        if s not in self.names:
            self.b += b"\xf0" + utf16(s)
            self.names[s] = len(self.names)
        return self.names[s]

    def qname(self, ns: str, prefix: str, local: str) -> int:
        key = (ns, prefix, local)
        if key not in self.qnames:
            a = self.name(ns)
            p = self.name(prefix)
            c = self.name(local)
            self.b += b"\xef" + mb(a) + mb(p) + mb(c)
            self.qnames[key] = len(self.qnames) + 1
        return self.qnames[key]

    def flush(self) -> None:
        self.b += b"\xe9"
        self.names = {"": 0}
        self.qnames = {}

    def decl(self, prefix: str):
        """Attribute key for a namespace declaration (qname with empty local name)."""
        return ("", "xmlns" if prefix == "" else "xmlns:" + prefix, "")

    def start(self, ns: str, prefix: str, local: str, attrs=()) -> None:
        """attrs: (qname key, value bytes or None), qname keys as (ns, prefix, local)."""
        q = self.qname(ns, prefix, local)
        keys = [self.qname(*key) for key, _ in attrs]
        self.b += b"\xf8" + mb(q)
        if attrs:
            for k, (_, value) in zip(keys, attrs):
                self.b += b"\xf6" + mb(k)
                if value is not None:
                    self.b += value
            self.b += b"\xf5"

    def leaf(self, local: str, value: bytes, ns: str = "", prefix: str = "") -> None:
        self.start(ns, prefix, local)
        self.b += value
        self.end()

    def end(self) -> None:
        self.b += b"\xf7"

    def raw(self, data: bytes) -> None:
        self.b += data


def values_doc(tokens: list, version: int = 2) -> bytes:
    d = Doc(version)
    d.start("", "", "r")
    for t in tokens:
        d.leaf("v", t)
    d.end()
    return bytes(d.b)


FLOATS = [0.0, -0.0, 1.5, -2.25, 0.1, 1 / 3, 1e15, 1e16, 1e17, 123456789012345680.0, 1e-5, 1e-4, 1.5e-5,
          5e-324, 2.2250738585072014e-308, 1.7976931348623157e308, float("inf"), float("-inf"),
          float("nan"), 100.0, 1e21, 12345.678]
REAL_BITS = [0x3DCCCCCD, 0x3F800000, 0x4B189680, 0x4B18967F, 0x7F7FFFFF, 0x00000001, 0x7F800000,
             0xFF800000, 0x7FC00000, 0xFFC00001, 0x80000000, 0x3EAAAAAB, 0x49742400, 0x4CBEBC20, 0x358637BD]


def fixtures() -> dict:
    fx = {}
    fx["numeric"] = values_doc(
        [fixed(0x04, "<d", v) for v in FLOATS] + [fixed(0x03, "<I", b) for b in REAL_BITS] + [
            fixed(0x01, "<h", -32768), fixed(0x02, "<i", -2147483648), fixed(0x02, "<i", 2147483647),
            fixed(0x08, "<q", -(2 ** 63)), fixed(0x08, "<q", 2 ** 63 - 1), fixed(0x06, "<B", 1),
            fixed(0x06, "<B", 2), fixed(0x07, "<B", 255), fixed(0x88, "<b", -128), fixed(0x89, "<H", 65535),
            fixed(0x8A, "<I", 4294967295), fixed(0x8B, "<Q", 2 ** 64 - 1), fixed(0x86, "<B", 0), fixed(0x86, "<B", 7),
            fixed(0x05, "<q", 0), fixed(0x05, "<q", -1), fixed(0x05, "<q", 12340000), fixed(0x05, "<q", 12345678),
            fixed(0x05, "<q", -(2 ** 63)), fixed(0x14, "<i", -2147483648), fixed(0x14, "<i", 5),
            decimal(0x0A, 10, 4, 123456789), decimal(0x0A, 10, 0, 0), decimal(0x0A, 5, 5, -12345),
            decimal(0x0A, 38, 10, 10 ** 37 + 1), decimal(0x0A, 38, 38, 10 ** 38 - 1), decimal(0x0B, 18, 2, 1000),
            decimal(0x87, 18, 4, 1234500), decimal(0x87, 18, 4, 0), decimal(0x87, 18, 3, -5000),
            decimal(0x0A, 28, 2, 12345, nlen=4), decimal(0x87, 38, 6, 2 ** 96, nlen=4),
        ])
    fx["decimal_bad_length"] = values_doc([b"\x0a" + bytes([5, 10, 0, 1, 0, 0])])
    fx["decimal_bad_scale"] = values_doc([decimal(0x0A, 38, 39, 1)])
    fx["dates"] = values_doc([
        xsd_datetime(2024, 1, 2, 3, 4, 5, 0), xsd_datetime(2024, 2, 29, 23, 59, 59, 999),
        xsd_datetime(1, 1, 1, 0, 0, 0, 0), xsd_datetime(9999, 12, 31, 23, 59, 59, 999),
        xsd_datetime(2023, 2, 31, 12, 0, 0, 7), xsd_datetime(-5, 3, 4, 0, 0, 0, 0),
        sqldatetime(0, 0), sqldatetime(45000, 300 * 3600 + 1), sqldatetime(-53690, 0), sqldatetime(45000, 25919999),
        sqldatetime(45000, 2), sqldatetime(2958463, 0), sqldatetime(-53691, 0),
        smalldatetime(30000, 61), smalldatetime(-1, 1439),
        xsd_date(2024, 1, 2, 0), xsd_date(2024, 1, 2, 600), xsd_date(2024, 1, 2, -330), xsd_date(2023, 2, 31, 0),
        xsd_date(1, 1, 1, 60), xsd_date(1, 1, 1, -60), xsd_date(9999, 12, 31, -840),
        xsd_date_days(12 * (2 ** 32 + 12024), 0),
        xsd_time(0, 0, 0, 0), xsd_time(23, 59, 59, 999), xsd_time(12, 0, 0, 50),
        b"\x81" + struct.pack("<q", ((((2 ** 32 + 5) * 60 + 1) * 60 + 2) * 1000 + 3) * 4),
        b"\x7f" + kdate(738886), b"\x7f" + kdate(3652058), b"\x7f" + kdate(3652059), b"\x7f" + kdate(2 ** 24 - 1),
        katmai(0x7E, 7, 123456789, 738886), katmai(0x7E, 0, 3661, 738886), katmai(0x7E, 3, 45296789, 738886),
        katmai(0x7E, 7, 864000000000 - 1, 3652058), katmai(0x7E, 5, 1, 738886), katmai(0x7E, 7, 864000000000, 3652058),
        katmai(0x7D, 7, 123456789, 0), katmai(0x7D, 2, 360000, 5), katmai(0x7D, 4, 0, 0),
        katmai(0x7B, 7, 123456789, 738886, 600), katmai(0x7B, 0, 3600, 738886, -330), katmai(0x7B, 3, 0, 738886, 0),
        katmai(0x7C, 0, 0, 738886, 600), katmai(0x7A, 7, 1, 1, 60), katmai(0x7B, 7, 0, 0, -60),
        katmai(0x7B, 7, 0, 738886, 1000),
    ])
    fx["dates_bad_xsd_time"] = values_doc([b"\x81" + struct.pack("<q", (24 * 3600 * 1000) * 4)])
    fx["dates_bad_negative"] = values_doc([b"\x82" + struct.pack("<q", -4)])
    fx["dates_bad_year"] = values_doc([b"\x82" + struct.pack("<q", (20000 * 12 * 31 * 24 * 3600 * 1000) * 4)])
    fx["katmai_scale_bad"] = values_doc([b"\x7e\x08" + bytes(8)])
    fx["katmai_version1"] = values_doc([katmai(0x7E, 7, 1, 1)], version=1)
    fx["strings"] = values_doc([
        nvarchar("plain"), nvarchar("tab\there\r\nnew"), nvarchar("\U0001F600 é ü"), nchar("x"), ntext("y"),
        nvarchar(" \t\r\n"), nvarchar("  a  "), b"\x11" + units16([0xD83D, 0xDE00]),
        cptext(0x10, 65001, "héllo".encode()), cptext(0x0D, 28591, bytes([0x41, 0xE9, 0xFF])),
        cptext(0x16, 20127, bytes([0x41, 0x80, 0x7F])), cptext(0x10, 1200, "wide".encode("utf-16-le")),
        cptext(0x10, 65001, b""),
    ])
    fx["string_bad_surrogate"] = values_doc([b"\x11" + units16([0x41, 0xD800, 0x42])])
    fx["string_bad_lone_low"] = values_doc([b"\x11" + units16([0xDC00])])
    fx["string_bad_char"] = values_doc([b"\x11" + units16([0x41, 0x1F])])
    fx["string_bad_fffe"] = values_doc([b"\x11" + units16([0xFFFE])])
    fx["cp_utf8_replacement"] = values_doc([cptext(0x10, 65001, b) for b in [
        b"\xc3\x28", b"a\xe0\xa0", b"\xf0\x90\x80z", b"\xed\xa0\x80", b"\xff\xfe", b"\xf4\x90\x80\x80", b"\xc0\xaf",
        b"\xe2\x82", b"\xef\xbf\xbd", b"\xf0\x9f\x98\x80"]])
    fx["cp_bad_char"] = values_doc([cptext(0x10, 65001, b"a\x01")])
    fx["cp_unsupported"] = values_doc([cptext(0x10, 1252, b"abc")])
    fx["cp_other_builtin"] = values_doc([
        cptext(0x10, 0, "dflt é".encode()), cptext(0x10, 0, b"\xff"),
        cptext(0x10, 1201, "BE é".encode("utf-16-be")), cptext(0x10, 1201, b"\xd8\x3d\x00A"), cptext(0x10, 1201, b"\x00A\x00"),
        cptext(0x10, 12000, "LE32 😀".encode("utf-32-le")), cptext(0x10, 12000, b"\x00\xd8\x00\x00\x00\x00\x11\x00AB"),
        cptext(0x10, 12001, "BE32 😀".encode("utf-32-be")), cptext(0x10, 12001, b"\x00\x00\x11\x00abcde"),
    ])
    fx["cp_utf16_replacement"] = values_doc([cptext(0x10, 1200, b) for b in [
        b"abc", b"\x3d\xd8", b"\x3d\xd8x", b"\x00\xdc", b"\x3d\xd8\x00\xde"]])
    fx["binary"] = values_doc([
        blob(0x0F, bytes(range(10))), blob(0x0C, b"\xff\xfe"), blob(0x17, b"x"), blob(0x1B, b"udt!"),
        blob(0x85, b"base64 payload"), blob(0x84, bytes([0x00, 0xAB, 0xCD, 0xEF])), blob(0x0F, b""),
        fixed(0x09, "<16s", bytes(range(0x10, 0x20))),
    ])

    d = Doc()
    d.start("", "", "r")
    d.leaf("a", nvarchar(""))
    d.start("", "", "b")
    d.raw(nvarchar(""))
    d.leaf("c", nvarchar("x"))
    d.end()
    d.start("", "", "e")
    d.end()
    d.start("", "", "f", attrs=[(("", "", "k"), nvarchar(""))])
    d.raw(nvarchar(" "))
    d.end()
    d.end()
    fx["empty_strings"] = bytes(d.b)

    d = Doc()
    q = d.qname("urn:a", "a", "v")
    d.start("", "", "r", attrs=[(d.decl("a"), nvarchar("urn:a"))])
    d.leaf("q", b"\x8c" + mb(q))
    d.leaf("pad", nvarchar("enough bytes to cover the stale token length"))
    d.end()
    fx["qname_value"] = bytes(d.b)
    fx["qname_value_bad"] = values_doc([b"\x8c" + mb(40)])
    fx["qname_value_zero"] = values_doc([b"\x8c" + mb(0)])
    fx["qname_bad_element_zero"] = bytes(Doc().b) + b"\xf8" + mb(0) + b"\xf7"
    d = Doc()
    root = d.qname("", "", "root")
    fx["qname_bad_attribute_zero"] = bytes(d.b) + b"\xf8" + mb(root) + b"\xf6" + mb(0) + nvarchar("v") + b"\xf5\xf7"

    # Namespaces: implied declarations, rebinding checks, scope ends.
    d = Doc()
    d.start("urn:root", "", "root")
    d.start("urn:p", "p", "child", attrs=[(("urn:q", "q", "at"), nvarchar("1")), (("", "", "plain"), nvarchar("2"))])
    d.start("urn:p", "p", "grand")
    d.end()
    d.end()
    d.start("urn:other", "p", "rebound")
    d.end()
    d.start("", "", "unqualified")
    d.end()
    d.end()
    fx["ns_implied"] = bytes(d.b)

    d = Doc()
    d.start("urn:a", "a", "root", attrs=[(d.decl("a"), nvarchar("urn:a")), (d.decl(""), nvarchar("urn:default")),
                                         (d.decl("z"), nvarchar("urn:z"))])
    d.start("urn:z", "z", "inner", attrs=[(d.decl("a"), nvarchar("urn:a2"))])
    d.end()
    d.start("urn:default", "", "dflt")
    d.end()
    d.end()
    fx["ns_explicit"] = bytes(d.b)

    d = Doc()
    d.start("urn:a", "a", "root", attrs=[(d.decl("a"), nvarchar("urn:a2"))])
    d.end()
    fx["ns_bad_remap_element"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root", attrs=[(("urn:a", "a", "x"), nvarchar("1")), (d.decl("a"), nvarchar("urn:b"))])
    d.end()
    fx["ns_bad_remap_attribute"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root", attrs=[(d.decl("a"), nvarchar("urn:b")), (("urn:a", "a", "x"), nvarchar("1"))])
    d.end()
    fx["ns_rebind_before_attribute"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root", attrs=[(d.decl("e"), None), (("", "", "k"), nvarchar("v")), (d.decl("f"), None)])
    d.start("", "", "child", attrs=[(d.decl(""), None)])
    d.end()
    d.end()
    fx["ns_decl_without_value"] = bytes(d.b)

    for name, value in [("int", fixed(0x02, "<i", 42)), ("ulong", fixed(0x8B, "<Q", 1)),
                        ("datetime", xsd_datetime(2024, 1, 2, 3, 4, 5, 0)), ("katmai_dto", katmai(0x7B, 0, 0, 1, 0))]:
        d = Doc()
        d.start("", "", "root", attrs=[(d.decl("n"), value)])
        d.end()
        fx[f"ns_decl_typed_{name}"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root", attrs=[(d.decl("a"), fixed(0x86, "<B", 1)), (d.decl("b"), fixed(0x03, "<f", 1.5)),
                                   (d.decl("c"), fixed(0x04, "<d", 0.1)), (d.decl("d"), decimal(0x0A, 10, 2, 12345)),
                                   (d.decl("e"), fixed(0x05, "<q", 10000)), (d.decl("f"), blob(0x85, b"ns")),
                                   (d.decl("g"), fixed(0x09, "<16s", bytes(16))), (d.decl("h"), cptext(0x10, 65001, b"urn:h"))])
    d.end()
    fx["ns_decl_typed_ok"] = bytes(d.b)

    d = Doc()
    d.start("urn:x", "", "root", attrs=[(("", "xmlns:xmlns", ""), nvarchar("urn:x")),
                                        (("http://www.w3.org/XML/1998/namespace", "xml", "lang"), nvarchar("en"))])
    d.start("http://www.w3.org/XML/1998/namespace", "xml", "el")
    d.end()
    d.start("urn:y", "xml", "odd")
    d.end()
    d.end()
    fx["ns_xmlns_xmlns_and_xml_prefix"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root", attrs=[(("", "", "k"), nvarchar("1")), (("", "", "k"), nvarchar("2"))])
    d.end()
    fx["attr_bad_duplicate"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root", attrs=[(("", "p", "k"), nvarchar("1"))])
    d.end()
    fx["attr_bad_prefix_no_ns"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root", attrs=[(("urn:a", "", "k"), nvarchar("1"))])
    d.end()
    fx["attr_bad_ns_no_prefix"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root", attrs=[(("", "", "k"), nvarchar("1") + nvarchar("2"))])
    d.end()
    fx["attr_bad_value_list"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root", attrs=[(("", "", "k"), fixed(0x02, "<i", 5)), (("", "", "d"), xsd_datetime(2024, 1, 2, 3, 4, 5, 6)),
                                   (("", "", "n"), None)])
    d.end()
    fx["attr_typed_values"] = bytes(d.b)

    # Structure.
    d = Doc()
    d.raw(b"\xfe" + utf16("1.0") + b"\xfd" + utf16("utf-16") + b"\x01")
    d.raw(b"\xf3" + utf16("lead comment"))
    d.start("", "", "root")
    d.raw(b"\xf4" + mb(d.name("pi")) + utf16("data"))
    d.raw(b"\xf2" + utf16("cdata 1") + b"\xf2" + utf16("cdata 2") + b"\xf1")
    d.raw(b"\xea" + mb(3) + b"abc")
    d.leaf("v", nvarchar("after"))
    d.end()
    d.raw(b"\xf3" + utf16("trail"))
    fx["structure"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root")
    d.raw(b"\xec\xdf\xff\x02\xb0\x04")
    inner = Doc(header=False)
    inner.start("urn:in", "i", "nested")
    inner.leaf("v", nvarchar("in"))
    inner.end()
    d.raw(bytes(inner.b) + b"\xeb")
    d.leaf("v", nvarchar("out"))
    d.end()
    fx["nest"] = bytes(d.b)

    d = Doc()
    root = d.qname("", "", "root")
    d.raw(b"\xf8" + mb(root) + b"\xe9")
    d.names = {"": 0}
    d.qnames = {}
    k2 = d.qname("urn:z", "z", "k")
    d.raw(b"\xf6" + mb(k2) + nvarchar("after flush") + b"\xf5")
    d.leaf("v", nvarchar("x"))
    d.end()
    fx["flush_between_element_and_attrs"] = bytes(d.b)

    d = Doc()
    d.start("", "", "a")
    d.end()
    d.start("", "", "b")
    d.end()
    d.raw(nvarchar("top-level text"))
    fx["fragment"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root")
    d.raw(nvarchar("a") + fixed(0x02, "<i", 1))
    d.end()
    fx["value_list_bad"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root")
    d.raw(nvarchar("a") + b"\xf3" + utf16("c") + nvarchar("b"))
    d.end()
    fx["values_around_comment"] = bytes(d.b)

    d = Doc()
    d.raw(b"\xfc" + utf16("root"))
    d.start("", "", "root")
    d.end()
    fx["doctype_bad"] = bytes(d.b)

    d = Doc()
    d.start("", "", "root")
    d.leaf("v", nvarchar("x"))
    fx["truncated_open"] = bytes(d.b)
    fx["truncated_value"] = bytes(d.b) + b"\x11" + mb(10) + b"ab"
    fx["end_without_start"] = bytes(Doc().b) + b"\xf7"
    fx["bad_signature"] = b"\xdf\xfe\x01\xb0\x04"
    fx["bad_version"] = b"\xdf\xff\x03\xb0\x04"
    fx["bad_codepage"] = b"\xdf\xff\x01\xe4\x04"
    fx["header_only"] = bytes(Doc(version=1).b)
    fx["empty_input"] = b""
    fx["cdata_bad_unterminated"] = bytes(Doc().b) + b"\xf2" + utf16("x")
    fx["name_bad_ref"] = bytes(Doc().b) + b"\xef" + mb(5) + mb(0) + mb(0)
    return fx


def xpress_frame(orig_size: int, comp_size: int, payload: bytes) -> bytes:
    return struct.pack("<II", orig_size, comp_size) + payload


def xpress_fixtures() -> dict:
    """name -> (FILE.xpr, FILE.bin it decompresses to, or None if it must fail)."""
    doc = values_doc([nvarchar("stored frames")])
    fx = {}
    # comp 0, an empty frame, and comp == orig are all stored raw.
    fx["xpress_stored"] = (xpress_frame(7, 0, doc[:7]) + xpress_frame(0, 0, b"") +
                           xpress_frame(len(doc) - 7, len(doc) - 7, doc[7:]), doc)
    fx["xpress_bad_header"] = (xpress_frame(len(doc), 0, doc) + b"\x00\x00\x00", None)
    fx["xpress_bad_overrun"] = (xpress_frame(len(doc) + 1, 0, doc), None)
    # ADOMD.NET reads only the low 16 bits of each size.
    fx["xpress_high_bytes"] = (xpress_frame(0xABCD0000 | len(doc), 0xABCD0000, doc), doc)
    fx["xpress_bad_block"] = (xpress_frame(64, 8, b"\xff" * 8), None)
    return fx


def main() -> None:
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for name, data in fixtures().items():
        (out / f"{name}.bin").write_bytes(data)
    # No oracle reads .xpr: valid ones share FILE.bin's expected output, failures are written here.
    for name, (framed, plain) in xpress_fixtures().items():
        (out / f"{name}.xpr").write_bytes(framed)
        if plain is None:
            (out / f"{name}.txt").write_bytes(b"#error\n")
        else:
            (out / f"{name}.bin").write_bytes(plain)


if __name__ == "__main__":
    main()
