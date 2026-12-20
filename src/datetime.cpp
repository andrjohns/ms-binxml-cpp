#include "internal.hpp"

#include <array>
#include <chrono>

namespace binxml {

namespace detail {

using ticks = std::chrono::duration<std::int64_t, std::ratio<1, 10000000>>;

constexpr std::chrono::sys_days epoch = std::chrono::year{1} / 1 / 1;
constexpr std::int64_t ticks_per_minute = 600000000;
constexpr std::int64_t ticks_per_day = 864000000000;
constexpr std::int64_t max_ticks = 3155378975999999999;
constexpr std::int64_t sql_epoch_ticks = ticks{std::chrono::sys_days{std::chrono::year{1900} / 1 / 1} - epoch}.count();
constexpr std::array<std::int64_t, 8> katmai_scale_multiplier = {10000000, 1000000, 100000, 10000, 1000, 100, 10, 1};

static void check_ticks(const std::int64_t ticks) {
  if (ticks < 0 || ticks > max_ticks) {
    detail::fail("DateTime value out of range");
  }
}

static std::int64_t datetime_ticks(const int y, const int mo, const int d, const int h, const int mi, const int s, const int ms) {
  const std::chrono::year_month_day date = std::chrono::year{y} / mo / d;
  if (y < 1 || y > 9999 || !date.ok() || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59 || ms < 0 || ms > 999) {
    detail::fail("Un-representable DateTime");
  }
  return ticks{std::chrono::sys_days{date} + std::chrono::hours{h} + std::chrono::minutes{mi} + std::chrono::seconds{s} +
               std::chrono::milliseconds{ms} - epoch}
      .count();
}

// C# unchecked long arithmetic.
static std::int64_t wrap_mul(const std::int64_t a, const std::int64_t b) {
  return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b));
}

static std::int64_t wrap_add(const std::int64_t a, const std::int64_t b) {
  return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b));
}

// SqlDateTimeToDateTime: new DateTime(1900, 1, 1).Add(new TimeSpan(days * TicksPerDay + ms * TicksPerMillisecond)).
static std::int64_t sql_datetime_ticks(const std::int32_t days, const std::uint32_t time) {
  const std::int64_t ms = static_cast<std::int64_t>(time / 0.3 + 0.5);
  const std::int64_t delta = detail::wrap_add(detail::wrap_mul(days, ticks_per_day), ms * 10000);
  if (delta > max_ticks - sql_epoch_ticks || delta < -sql_epoch_ticks) {
    detail::fail("DateTime value out of range");
  }
  return sql_epoch_ticks + delta;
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

// Takes the next mixed-radix digit off v.
static int take(std::int64_t& v, const int radix) {
  const int digit = static_cast<int>(v % radix);
  v /= radix;
  return digit;
}

static xsd_parts xsd_datetime_parts(const bytes data) {
  std::int64_t val = detail::le<std::int64_t>(data);
  if (val < 0) {
    detail::fail("Arithmetic overflow in xsd:dateTime value");
  }
  val /= 4;
  xsd_parts p{};
  p.ms = detail::take(val, 1000);
  p.second = detail::take(val, 60);
  p.minute = detail::take(val, 60);
  p.hour = detail::take(val, 24);
  p.day = detail::take(val, 31) + 1;
  p.month = detail::take(val, 12) + 1;
  p.year = static_cast<std::int32_t>(val - 9999);
  if (p.year < -9999 || p.year > 9999) {
    detail::fail("Arithmetic overflow in xsd:dateTime value");
  }
  return p;
}

static xsd_parts xsd_date_parts(const bytes data) {
  std::int64_t val = detail::le<std::int64_t>(data);
  if (val < 0) {
    detail::fail("Arithmetic overflow in xsd:date value");
  }
  val /= 4;
  xsd_parts p{};
  p.zone_minutes = detail::take(val, 29 * 60) - 60 * 14;
  p.day = detail::take(val, 31) + 1;
  p.month = detail::take(val, 12) + 1;
  p.year = static_cast<std::int32_t>(val - 9999);
  if (p.year < -9999 || p.year > 9999) {
    detail::fail("Arithmetic overflow in xsd:date value");
  }
  return p;
}

static xsd_parts xsd_time_parts(const bytes data) {
  std::int64_t val = detail::le<std::int64_t>(data);
  if (val < 0) {
    detail::fail("Arithmetic overflow in xsd:time value");
  }
  val /= 4;
  xsd_parts p{};
  p.ms = detail::take(val, 1000);
  p.second = detail::take(val, 60);
  p.minute = detail::take(val, 60);
  p.hour = static_cast<std::int32_t>(val);
  if (p.hour < 0 || p.hour > 23) {
    detail::fail("Arithmetic overflow in xsd:time value");
  }
  return p;
}

static std::int64_t xsd_date_ticks(const xsd_parts& p) {
  // .NET applies the encoded zone with its sign reversed; kept for parity.
  const std::int64_t ticks = detail::datetime_ticks(p.year, p.month, p.day, 0, 0, 0, 0) + p.zone_minutes * ticks_per_minute;
  detail::check_ticks(ticks);
  return ticks;
}

static std::int64_t katmai_time_ticks(const bytes p) {
  const std::uint8_t scale = p[0];
  return static_cast<std::int64_t>(detail::le_n(p.subspan(1, detail::katmai_time_length[scale]))) * katmai_scale_multiplier[scale];
}

static std::int64_t katmai_date_ticks(const bytes p) {
  return detail::wrap_mul(static_cast<std::int64_t>(detail::le_n(p.first(3))), ticks_per_day);
}

static std::size_t katmai_date_offset(const bytes p) {
  return 1 + detail::katmai_time_length[p[0]];
}

// Exactly n digits, written directly: chrono's std::format costs ~1 µs a call.
static void append_digits(std::string& out, std::int64_t v, const std::size_t n) {
  const std::size_t end = out.size() + n;
  out.resize(end);
  for (std::size_t i = end; i > end - n; --i) {
    out[i - 1] = static_cast<char>('0' + v % 10);
    v /= 10;
  }
}

// [-]yyyy-MM-dd, with sep between the fields.
static void append_date(std::string& out, const std::int64_t year, const std::int64_t month, const std::int64_t day, const char sep) {
  if (year < 0) {
    out.push_back('-');
  }
  detail::append_digits(out, year < 0 ? -year : year, 4);
  out.push_back(sep);
  detail::append_digits(out, month, 2);
  out.push_back(sep);
  detail::append_digits(out, day, 2);
}

static void append_time(std::string& out, const std::int64_t hour, const std::int64_t minute, const std::int64_t second) {
  detail::append_digits(out, hour, 2);
  out.push_back(':');
  detail::append_digits(out, minute, 2);
  out.push_back(':');
  detail::append_digits(out, second, 2);
}

static void append_tick_date(std::string& out, const std::int64_t t, const char sep) {
  const std::chrono::year_month_day d{std::chrono::floor<std::chrono::days>(epoch + ticks{t})};
  detail::append_date(out, static_cast<int>(d.year()), static_cast<unsigned>(d.month()), static_cast<unsigned>(d.day()), sep);
}

// HH:mm:ss, returning the sub-second ticks.
static std::int64_t append_tick_time(std::string& out, const std::int64_t t) {
  const std::chrono::sys_time<ticks> tp = epoch + ticks{t};
  const std::chrono::hh_mm_ss<ticks> hms{tp - std::chrono::floor<std::chrono::days>(tp)};
  detail::append_time(out, hms.hours().count(), hms.minutes().count(), hms.seconds().count());
  return hms.subseconds().count();
}

// HH:mm:ss.FFFFFFF: .NET drops the fraction's trailing zeros, and its point when none remain.
static void append_katmai_time(std::string& out, const std::int64_t t) {
  std::int64_t frac = detail::append_tick_time(out, t);
  if (frac == 0) {
    return;
  }
  std::size_t n = 7;
  while (frac % 10 == 0) {
    frac /= 10;
    --n;
  }
  out.push_back('.');
  detail::append_digits(out, frac, n);
}

static void append_zone(std::string& out, const int zone_minutes) {
  if (zone_minutes == 0) {
    out.push_back('Z');
    return;
  }
  const int z = zone_minutes < 0 ? -zone_minutes : zone_minutes;
  out.push_back(zone_minutes > 0 ? '+' : '-');
  detail::append_digits(out, z / 60 % 24, 2);
  out.push_back(':');
  detail::append_digits(out, z % 60, 2);
}

static void append_katmai_offset(std::string& out, const value& v) {
  const bytes p = v.data();
  const std::size_t date_at = detail::katmai_date_offset(p);
  const std::int64_t utc = detail::wrap_add(detail::katmai_time_ticks(p), detail::katmai_date_ticks(p.subspan(date_at)));
  const int zone = detail::le<std::int16_t>(p.subspan(date_at + 3));
  if (zone < -14 * 60 || zone > 14 * 60) {
    detail::fail("DateTimeOffset offset out of range");
  }
  detail::check_ticks(utc);
  const std::int64_t local = utc + zone * ticks_per_minute;
  detail::check_ticks(local);
  if (v.token() != tok::xsd_katmai_timeoffset) {
    detail::append_tick_date(out, local, '-');
  }
  if (v.token() == tok::xsd_katmai_datetimeoffset) {
    out.push_back('T');
  }
  if (v.token() != tok::xsd_katmai_dateoffset) {
    detail::append_katmai_time(out, local);
  }
  detail::append_zone(out, zone);
}

static void append_xsd_time(std::string& out, const xsd_parts& p) {
  detail::append_time(out, p.hour, p.minute, p.second);
  if (p.ms != 0) {
    out.push_back('.');
    detail::append_digits(out, p.ms, 3);
  }
}

// SqlDateTimeToString: DateTime.ToString("yyyy/MM/dd'T'HH:mm:ss[.ffff]"), fraction only when Millisecond != 0.
static void append_sql_datetime(std::string& out, const std::int64_t t, const bool fraction) {
  detail::append_tick_date(out, t, '/');
  out.push_back('T');
  const std::int64_t frac = detail::append_tick_time(out, t);
  if (fraction && frac / 10000 != 0) {
    out.push_back('.');
    detail::append_digits(out, frac / 1000, 4);
  }
}

}  // namespace detail

std::optional<std::int64_t> value_datetime_ticks(const value& v) {
  switch (v.token()) {
    case tok::sql_datetime:
      return detail::sql_datetime_ticks(detail::le<std::int32_t>(v.data()), detail::le<std::uint32_t>(v.data().subspan(4)));
    case tok::sql_smalldatetime:
      return detail::sql_datetime_ticks(detail::le<std::int16_t>(v.data()), detail::le<std::uint16_t>(v.data().subspan(2)) * 18000U);
    case tok::xsd_datetime: {
      const detail::xsd_parts p = detail::xsd_datetime_parts(v.data());
      return detail::datetime_ticks(p.year, p.month, p.day, p.hour, p.minute, p.second, p.ms);
    }
    case tok::xsd_date:
      return detail::xsd_date_ticks(detail::xsd_date_parts(v.data()));
    case tok::xsd_time: {
      const detail::xsd_parts p = detail::xsd_time_parts(v.data());
      return detail::datetime_ticks(1, 1, 1, p.hour, p.minute, p.second, p.ms);
    }
    case tok::xsd_katmai_date: {
      const std::int64_t ticks = detail::katmai_date_ticks(v.data());
      detail::check_ticks(ticks);
      return ticks;
    }
    case tok::xsd_katmai_datetime:
    case tok::xsd_katmai_time: {
      const std::int64_t ticks = detail::wrap_add(detail::katmai_time_ticks(v.data()), detail::katmai_date_ticks(v.data().subspan(detail::katmai_date_offset(v.data()))));
      detail::check_ticks(ticks);
      return ticks;
    }
    default:
      return std::nullopt;
  }
}

std::string detail::datetime_text(const value& v) {
  std::string out;
  switch (v.token()) {
    case tok::xsd_katmai_dateoffset:
    case tok::xsd_katmai_datetimeoffset:
    case tok::xsd_katmai_timeoffset:
      detail::append_katmai_offset(out, v);
      break;
    case tok::sql_datetime:
    case tok::sql_smalldatetime:
      detail::append_sql_datetime(out, *binxml::value_datetime_ticks(v), v.token() == tok::sql_datetime);
      break;
    case tok::xsd_datetime: {
      const xsd_parts p = detail::xsd_datetime_parts(v.data());
      detail::append_date(out, p.year, p.month, p.day, '-');
      out.push_back('T');
      detail::append_xsd_time(out, p);
      out.push_back('Z');
      break;
    }
    case tok::xsd_date: {
      const xsd_parts p = detail::xsd_date_parts(v.data());
      detail::append_date(out, p.year, p.month, p.day, '-');
      // .NET writes the zone with its sign reversed.
      detail::append_zone(out, -p.zone_minutes);
      break;
    }
    case tok::xsd_time:
      detail::append_xsd_time(out, detail::xsd_time_parts(v.data()));
      out.push_back('Z');
      break;
    case tok::xsd_katmai_date:
      detail::append_tick_date(out, *binxml::value_datetime_ticks(v), '-');
      break;
    case tok::xsd_katmai_datetime: {
      const std::int64_t t = *binxml::value_datetime_ticks(v);
      detail::append_tick_date(out, t, '-');
      out.push_back('T');
      detail::append_katmai_time(out, t);
      break;
    }
    case tok::xsd_katmai_time:
      detail::append_katmai_time(out, *binxml::value_datetime_ticks(v));
      break;
    default:
      detail::fail("Token 0x{:02X} has no text value", v.token());
  }
  return out;
}

}  // namespace binxml
