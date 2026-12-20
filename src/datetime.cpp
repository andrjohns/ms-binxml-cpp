#include "internal.h"

#include <array>
#include <cstdio>

namespace binxml {

namespace {

constexpr std::int64_t ticks_per_second = 10000000;
constexpr std::int64_t ticks_per_minute = 600000000;
constexpr std::int64_t ticks_per_day = 864000000000;
constexpr std::int64_t max_ticks = 3155378975999999999;
constexpr std::array<std::int64_t, 8> katmai_scale_multiplier = {10000000, 1000000, 100000, 10000, 1000, 100, 10, 1};

std::uint64_t le_n(const std::uint8_t* p, const std::size_t n) {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < n; ++i) {
        v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
    }
    return v;
}

void write2(std::string& out, const int v) {
    out.push_back(static_cast<char>('0' + v / 10));
    out.push_back(static_cast<char>('0' + v % 10));
}

void write4(std::string& out, int v) {
    if (v < 0) {
        out.push_back('-');
        v = -v;
    }
    write2(out, v / 100);
    write2(out, v % 100);
}

void check_ticks(const std::int64_t ticks) {
    if (ticks < 0 || ticks > max_ticks) {
        detail::fail("DateTime value out of range");
    }
}

std::int64_t datetime_ticks(const int y, const int mo, const int d, const int h, const int mi, const int s, const int ms) {
    if (!valid_date(y, mo, d) || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59 || ms < 0 || ms > 999) {
        detail::fail("Un-representable DateTime");
    }
    return date_ticks(y, mo, d) + ((static_cast<std::int64_t>(h) * 60 + mi) * 60 + s) * ticks_per_second +
           static_cast<std::int64_t>(ms) * 10000;
}

// C# unchecked long arithmetic.
std::int64_t wrap_mul(const std::int64_t a, const std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b));
}

std::int64_t wrap_add(const std::int64_t a, const std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b));
}

// SqlDateTimeToDateTime: new DateTime(1900, 1, 1).Add(new TimeSpan(days * TicksPerDay + ms * TicksPerMillisecond)).
std::int64_t sql_datetime_ticks(const std::int32_t days, const std::uint32_t time) {
    const std::int64_t ms = static_cast<std::int64_t>(static_cast<double>(time) / 0.3 + 0.5);
    const std::int64_t base = date_ticks(1900, 1, 1);
    const std::int64_t delta = wrap_add(wrap_mul(days, ticks_per_day), ms * 10000);
    if (delta > max_ticks - base || delta < -base) {
        detail::fail("DateTime value out of range");
    }
    return base + delta;
}

// C# (int) cast of a long.
std::int32_t wrap32(const std::int64_t v) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(v)));
}

struct xsd_parts {
    int year;
    int month;
    int day;
    int hour;
    int minute;
    int second;
    int ms;
    // xsd:date only: minutes the stored date is shifted by, as BreakDownXsdDate decodes them.
    int zone_minutes;
};

xsd_parts xsd_datetime_parts(const std::int64_t val) {
    if (val < 0) {
        detail::fail("Arithmetic overflow in xsd:dateTime value");
    }
    std::int64_t date = val / 4;
    xsd_parts p{};
    p.ms = static_cast<int>(date % 1000);
    date /= 1000;
    p.second = static_cast<int>(date % 60);
    date /= 60;
    p.minute = static_cast<int>(date % 60);
    date /= 60;
    p.hour = static_cast<int>(date % 24);
    date /= 24;
    p.day = static_cast<int>(date % 31) + 1;
    date /= 31;
    p.month = static_cast<int>(date % 12) + 1;
    date /= 12;
    p.year = static_cast<int>(wrap32(date - 9999));
    if (p.year < -9999 || p.year > 9999) {
        detail::fail("Arithmetic overflow in xsd:dateTime value");
    }
    return p;
}

xsd_parts xsd_date_parts(const std::int64_t raw) {
    if (raw < 0) {
        detail::fail("Arithmetic overflow in xsd:date value");
    }
    const std::int64_t val = raw / 4;
    xsd_parts p{};
    p.zone_minutes = static_cast<int>(val % (29 * 60)) - 60 * 14;
    std::int64_t total_days = val / (29 * 60);
    p.day = static_cast<int>(total_days % 31) + 1;
    total_days /= 31;
    p.month = static_cast<int>(total_days % 12) + 1;
    p.year = static_cast<int>(wrap32(static_cast<std::int64_t>(wrap32(total_days / 12)) - 9999));
    if (p.year < -9999 || p.year > 9999) {
        detail::fail("Arithmetic overflow in xsd:date value");
    }
    return p;
}

xsd_parts xsd_time_parts(const std::int64_t raw) {
    if (raw < 0) {
        detail::fail("Arithmetic overflow in xsd:time value");
    }
    std::int64_t val = raw / 4;
    xsd_parts p{};
    p.ms = static_cast<int>(val % 1000);
    val /= 1000;
    p.second = static_cast<int>(val % 60);
    val /= 60;
    p.minute = static_cast<int>(val % 60);
    p.hour = static_cast<int>(wrap32(val / 60));
    if (p.hour < 0 || p.hour > 23) {
        detail::fail("Arithmetic overflow in xsd:time value");
    }
    return p;
}

std::int64_t xsd_date_ticks(const xsd_parts& p) {
    // .NET applies the encoded zone with its sign reversed; kept for parity.
    const std::int64_t ticks = datetime_ticks(p.year, p.month, p.day, 0, 0, 0, 0) + p.zone_minutes * ticks_per_minute;
    check_ticks(ticks);
    return ticks;
}

std::int64_t katmai_time_ticks(const std::uint8_t* p) {
    const std::uint8_t scale = p[0];
    return static_cast<std::int64_t>(le_n(p + 1, detail::katmai_time_length[scale])) * katmai_scale_multiplier[scale];
}

std::int64_t katmai_date_ticks(const std::uint8_t* p) {
    return wrap_mul(static_cast<std::int64_t>(le_n(p, 3)), ticks_per_day);
}

std::size_t katmai_date_offset(const std::uint8_t* p) {
    return 1 + detail::katmai_time_length[p[0]];
}

void write_date(std::string& out, const std::int64_t ticks) {
    const civil c = civil_from_ticks(ticks);
    write4(out, c.year);
    out.push_back('-');
    write2(out, c.month);
    out.push_back('-');
    write2(out, c.day);
}

void write_time_full(std::string& out, const std::int64_t ticks) {
    const std::int64_t in_day = ticks % ticks_per_day;
    const std::int64_t secs = in_day / ticks_per_second;
    write2(out, static_cast<int>(secs / 3600));
    out.push_back(':');
    write2(out, static_cast<int>(secs / 60 % 60));
    out.push_back(':');
    write2(out, static_cast<int>(secs % 60));
    std::int64_t fraction = in_day % ticks_per_second;
    if (fraction != 0) {
        int digits = 7;
        while (fraction % 10 == 0) {
            --digits;
            fraction /= 10;
        }
        std::string buf(static_cast<std::size_t>(digits), '0');
        for (int k = digits - 1; k >= 0; --k) {
            buf[static_cast<std::size_t>(k)] = static_cast<char>('0' + fraction % 10);
            fraction /= 10;
        }
        out.push_back('.');
        out += buf;
    }
}

void write_zone(std::string& out, const int zone_minutes) {
    if (zone_minutes == 0) {
        out.push_back('Z');
        return;
    }
    const int z = zone_minutes < 0 ? -zone_minutes : zone_minutes;
    out.push_back(zone_minutes > 0 ? '+' : '-');
    write2(out, z / 60 % 24);
    out.push_back(':');
    write2(out, z % 60);
}

std::string katmai_offset_text(const value& v) {
    const std::uint8_t* p = v.data;
    const std::size_t date_at = katmai_date_offset(p);
    const std::int64_t utc = wrap_add(katmai_time_ticks(p), katmai_date_ticks(p + date_at));
    const int zone = static_cast<std::int16_t>(detail::le16(p + date_at + 3));
    if (zone < -14 * 60 || zone > 14 * 60) {
        detail::fail("DateTimeOffset offset out of range");
    }
    check_ticks(utc);
    const std::int64_t local = utc + zone * ticks_per_minute;
    check_ticks(local);
    std::string out;
    if (v.token != tok::xsd_katmai_timeoffset) {
        write_date(out, local);
    }
    if (v.token == tok::xsd_katmai_datetimeoffset) {
        out.push_back('T');
    }
    if (v.token != tok::xsd_katmai_dateoffset) {
        write_time_full(out, local);
    }
    write_zone(out, zone);
    return out;
}

void write_xsd_date(std::string& out, const xsd_parts& p) {
    write4(out, p.year);
    out.push_back('-');
    write2(out, p.month);
    out.push_back('-');
    write2(out, p.day);
}

void write_xsd_time(std::string& out, const xsd_parts& p) {
    write2(out, p.hour);
    out.push_back(':');
    write2(out, p.minute);
    out.push_back(':');
    write2(out, p.second);
    if (p.ms != 0) {
        out.push_back('.');
        out.push_back(static_cast<char>('0' + p.ms / 100));
        out.push_back(static_cast<char>('0' + p.ms / 10 % 10));
        out.push_back(static_cast<char>('0' + p.ms % 10));
    }
}

// SqlDateTimeToString: DateTime.ToString("yyyy/MM/dd'T'HH:mm:ss[.ffff]"), fraction only when Millisecond != 0.
std::string sql_datetime_text(const std::int64_t ticks, const bool fraction) {
    const civil c = civil_from_ticks(ticks);
    const std::int64_t in_day = ticks % ticks_per_day;
    const std::int64_t secs = in_day / ticks_per_second;
    char buf[40];
    std::snprintf(buf, sizeof buf, "%04d/%02d/%02dT%02d:%02d:%02d", c.year, c.month, c.day, static_cast<int>(secs / 3600),
                  static_cast<int>(secs / 60 % 60), static_cast<int>(secs % 60));
    std::string out(buf);
    const std::int64_t frac = in_day % ticks_per_second;
    if (fraction && frac / 10000 != 0) {
        std::snprintf(buf, sizeof buf, ".%04d", static_cast<int>(frac / 1000));
        out += buf;
    }
    return out;
}

}  // namespace

civil civil_from_ticks(const std::int64_t ticks) {
    const std::int64_t z = ticks / ticks_per_day - 719162 + 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const std::int64_t doe = z - era * 146097;
    const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const std::int64_t mp = (5 * doy + 2) / 153;
    const int day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
    const int month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    const int year = static_cast<int>(yoe + era * 400 + (month <= 2 ? 1 : 0));
    return civil{year, month, day};
}

bool valid_date(const int y, const int m, const int d) {
    static constexpr std::array<int, 12> days = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (y < 1 || y > 9999 || m < 1 || m > 12 || d < 1) {
        return false;
    }
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return d <= days[static_cast<std::size_t>(m - 1)] + (m == 2 && leap ? 1 : 0);
}

std::int64_t date_ticks(const int y, const int m, const int d) {
    const int yy = y - (m <= 2 ? 1 : 0);
    const int era = (yy >= 0 ? yy : yy - 399) / 400;
    const int yoe = yy - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (static_cast<std::int64_t>(era) * 146097 + doe - 719468 + 719162) * ticks_per_day;
}

bool value_is_datetime(const value& v) {
    switch (v.token) {
        case tok::sql_datetime:
        case tok::sql_smalldatetime:
        case tok::xsd_time:
        case tok::xsd_datetime:
        case tok::xsd_date:
        case tok::xsd_katmai_date:
        case tok::xsd_katmai_datetime:
        case tok::xsd_katmai_time:
            return true;
        default:
            return false;
    }
}

std::int64_t value_datetime_ticks(const value& v) {
    switch (v.token) {
        case tok::sql_datetime:
            return sql_datetime_ticks(static_cast<std::int32_t>(detail::le32(v.data)), detail::le32(v.data + 4));
        case tok::sql_smalldatetime:
            return sql_datetime_ticks(static_cast<std::int16_t>(detail::le16(v.data)), static_cast<std::uint32_t>(detail::le16(v.data + 2)) * 18000U);
        case tok::xsd_datetime: {
            const xsd_parts p = xsd_datetime_parts(static_cast<std::int64_t>(detail::le64(v.data)));
            return datetime_ticks(p.year, p.month, p.day, p.hour, p.minute, p.second, p.ms);
        }
        case tok::xsd_date:
            return xsd_date_ticks(xsd_date_parts(static_cast<std::int64_t>(detail::le64(v.data))));
        case tok::xsd_time: {
            const xsd_parts p = xsd_time_parts(static_cast<std::int64_t>(detail::le64(v.data)));
            return datetime_ticks(1, 1, 1, p.hour, p.minute, p.second, p.ms);
        }
        case tok::xsd_katmai_date: {
            const std::int64_t ticks = katmai_date_ticks(v.data);
            check_ticks(ticks);
            return ticks;
        }
        case tok::xsd_katmai_datetime:
        case tok::xsd_katmai_time: {
            const std::int64_t ticks = wrap_add(katmai_time_ticks(v.data), katmai_date_ticks(v.data + katmai_date_offset(v.data)));
            check_ticks(ticks);
            return ticks;
        }
        default:
            detail::fail("Token " + detail::hex2(v.token) + " is not a DateTime value");
    }
}

std::string detail::datetime_text(const value& v) {
    switch (v.token) {
        case tok::xsd_katmai_dateoffset:
        case tok::xsd_katmai_datetimeoffset:
        case tok::xsd_katmai_timeoffset:
            return katmai_offset_text(v);
        case tok::sql_datetime:
            return sql_datetime_text(value_datetime_ticks(v), true);
        case tok::sql_smalldatetime:
            return sql_datetime_text(value_datetime_ticks(v), false);
        case tok::xsd_datetime: {
            const xsd_parts p = xsd_datetime_parts(static_cast<std::int64_t>(detail::le64(v.data)));
            std::string out;
            write_xsd_date(out, p);
            out.push_back('T');
            write_xsd_time(out, p);
            out.push_back('Z');
            return out;
        }
        case tok::xsd_date: {
            const xsd_parts p = xsd_date_parts(static_cast<std::int64_t>(detail::le64(v.data)));
            std::string out;
            write_xsd_date(out, p);
            if (p.zone_minutes == 0) {
                out.push_back('Z');
            } else {
                const int z = p.zone_minutes < 0 ? -p.zone_minutes : p.zone_minutes;
                out.push_back(p.zone_minutes < 0 ? '+' : '-');
                write2(out, z / 60);
                out.push_back(':');
                write2(out, z % 60);
            }
            return out;
        }
        case tok::xsd_time: {
            std::string out;
            write_xsd_time(out, xsd_time_parts(static_cast<std::int64_t>(detail::le64(v.data))));
            out.push_back('Z');
            return out;
        }
        case tok::xsd_katmai_date: {
            std::string out;
            write_date(out, value_datetime_ticks(v));
            return out;
        }
        case tok::xsd_katmai_datetime: {
            const std::int64_t ticks = value_datetime_ticks(v);
            std::string out;
            write_date(out, ticks);
            out.push_back('T');
            write_time_full(out, ticks);
            return out;
        }
        case tok::xsd_katmai_time: {
            std::string out;
            write_time_full(out, value_datetime_ticks(v));
            return out;
        }
        default:
            detail::fail("Token " + detail::hex2(v.token) + " has no text value");
    }
}

}  // namespace binxml
