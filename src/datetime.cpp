#include "internal.hpp"

#include <array>
#include <chrono>

namespace binxml {

namespace detail {

using ticks = std::chrono::duration<std::int64_t, std::ratio<1, 10000000>>;

constexpr std::chrono::sys_days epoch = std::chrono::year{1} / 1 / 1;
constexpr std::int64_t ticks_per_second = 10000000;
constexpr std::int64_t ticks_per_minute = 600000000;
constexpr std::int64_t ticks_per_day = 864000000000;
constexpr std::int64_t max_ticks = 3155378975999999999;
constexpr std::int64_t sql_epoch_ticks = ticks{std::chrono::sys_days{std::chrono::year{1900} / 1 / 1} - epoch}.count();
constexpr std::array<std::int64_t, 8> katmai_scale_multiplier = {10000000, 1000000, 100000, 10000, 1000, 100, 10, 1};

static std::uint64_t le_n(const bytes p) {
  std::uint64_t v = 0;
  for (std::size_t i = 0; i < p.size(); ++i) {
    v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
  }
  return v;
}

static void check_ticks(const std::int64_t ticks) {
  if (ticks < 0 || ticks > max_ticks) {
    detail::fail("DateTime value out of range");
  }
}

static std::int64_t datetime_ticks(const int y, const int mo, const int d, const int h, const int mi, const int s, const int ms) {
  const std::chrono::year_month_day date{std::chrono::year{y}, std::chrono::month{static_cast<unsigned>(mo)}, std::chrono::day{static_cast<unsigned>(d)}};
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
  const std::int64_t ms = static_cast<std::int64_t>(static_cast<double>(time) / 0.3 + 0.5);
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

static xsd_parts xsd_datetime_parts(const std::int64_t val) {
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
  p.year = static_cast<std::int32_t>(date - 9999);
  if (p.year < -9999 || p.year > 9999) {
    detail::fail("Arithmetic overflow in xsd:dateTime value");
  }
  return p;
}

static xsd_parts xsd_date_parts(const std::int64_t raw) {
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
  p.year = static_cast<std::int32_t>(total_days / 12 - 9999);
  if (p.year < -9999 || p.year > 9999) {
    detail::fail("Arithmetic overflow in xsd:date value");
  }
  return p;
}

static xsd_parts xsd_time_parts(const std::int64_t raw) {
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
  p.hour = static_cast<std::int32_t>(val / 60);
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

// yyyy-MM-dd
static std::string date_text(const std::int64_t t) {
  return std::format("{:%F}", std::chrono::floor<std::chrono::days>(epoch + ticks{t}));
}

// HH:mm:ss.FFFFFFF: %T gives all seven fraction digits, of which .NET drops the trailing zeros.
static std::string time_text(const std::int64_t t) {
  std::string out = std::format("{:%T}", epoch + ticks{t});
  while (out.back() == '0') {
    out.pop_back();
  }
  if (out.back() == '.') {
    out.pop_back();
  }
  return out;
}

static std::string zone_text(const int zone_minutes) {
  if (zone_minutes == 0) {
    return "Z";
  }
  const int z = zone_minutes < 0 ? -zone_minutes : zone_minutes;
  return std::format("{}{:02}:{:02}", zone_minutes > 0 ? '+' : '-', z / 60 % 24, z % 60);
}

static std::string katmai_offset_text(const value& v) {
  const bytes p = v.data;
  const std::size_t date_at = detail::katmai_date_offset(p);
  const std::int64_t utc = detail::wrap_add(detail::katmai_time_ticks(p), detail::katmai_date_ticks(p.subspan(date_at)));
  const int zone = static_cast<std::int16_t>(detail::le16(p.subspan(date_at + 3)));
  if (zone < -14 * 60 || zone > 14 * 60) {
    detail::fail("DateTimeOffset offset out of range");
  }
  detail::check_ticks(utc);
  const std::int64_t local = utc + zone * ticks_per_minute;
  detail::check_ticks(local);
  std::string out;
  if (v.token != tok::xsd_katmai_timeoffset) {
    out += detail::date_text(local);
  }
  if (v.token == tok::xsd_katmai_datetimeoffset) {
    out.push_back('T');
  }
  if (v.token != tok::xsd_katmai_dateoffset) {
    out += detail::time_text(local);
  }
  return out + detail::zone_text(zone);
}

static std::string xsd_date_text(const xsd_parts& p) {
  return std::format("{}{:04}-{:02}-{:02}", p.year < 0 ? "-" : "", p.year < 0 ? -p.year : p.year, p.month, p.day);
}

static std::string xsd_time_text(const xsd_parts& p) {
  std::string out = std::format("{:02}:{:02}:{:02}", p.hour, p.minute, p.second);
  if (p.ms != 0) {
    out += std::format(".{:03}", p.ms);
  }
  return out;
}

// SqlDateTimeToString: DateTime.ToString("yyyy/MM/dd'T'HH:mm:ss[.ffff]"), fraction only when Millisecond != 0.
static std::string sql_datetime_text(const std::int64_t t, const bool fraction) {
  std::string out = std::format("{:%Y/%m/%dT%H:%M:%S}", std::chrono::floor<std::chrono::seconds>(epoch + ticks{t}));
  const std::int64_t frac = t % ticks_per_second;
  if (fraction && frac / 10000 != 0) {
    out += std::format(".{:04}", frac / 1000);
  }
  return out;
}

}  // namespace detail

std::optional<std::int64_t> value_datetime_ticks(const value& v) {
  switch (v.token) {
    case tok::sql_datetime:
      return detail::sql_datetime_ticks(static_cast<std::int32_t>(detail::le32(v.data)), detail::le32(v.data.subspan(4)));
    case tok::sql_smalldatetime:
      return detail::sql_datetime_ticks(static_cast<std::int16_t>(detail::le16(v.data)), static_cast<std::uint32_t>(detail::le16(v.data.subspan(2))) * 18000U);
    case tok::xsd_datetime: {
      const detail::xsd_parts p = detail::xsd_datetime_parts(static_cast<std::int64_t>(detail::le64(v.data)));
      return detail::datetime_ticks(p.year, p.month, p.day, p.hour, p.minute, p.second, p.ms);
    }
    case tok::xsd_date:
      return detail::xsd_date_ticks(detail::xsd_date_parts(static_cast<std::int64_t>(detail::le64(v.data))));
    case tok::xsd_time: {
      const detail::xsd_parts p = detail::xsd_time_parts(static_cast<std::int64_t>(detail::le64(v.data)));
      return detail::datetime_ticks(1, 1, 1, p.hour, p.minute, p.second, p.ms);
    }
    case tok::xsd_katmai_date: {
      const std::int64_t ticks = detail::katmai_date_ticks(v.data);
      detail::check_ticks(ticks);
      return ticks;
    }
    case tok::xsd_katmai_datetime:
    case tok::xsd_katmai_time: {
      const std::int64_t ticks = detail::wrap_add(detail::katmai_time_ticks(v.data), detail::katmai_date_ticks(v.data.subspan(detail::katmai_date_offset(v.data))));
      detail::check_ticks(ticks);
      return ticks;
    }
    default:
      return std::nullopt;
  }
}

std::string detail::datetime_text(const value& v) {
  switch (v.token) {
    case tok::xsd_katmai_dateoffset:
    case tok::xsd_katmai_datetimeoffset:
    case tok::xsd_katmai_timeoffset:
      return detail::katmai_offset_text(v);
    case tok::sql_datetime:
      return detail::sql_datetime_text(*binxml::value_datetime_ticks(v), true);
    case tok::sql_smalldatetime:
      return detail::sql_datetime_text(*binxml::value_datetime_ticks(v), false);
    case tok::xsd_datetime: {
      const xsd_parts p = detail::xsd_datetime_parts(static_cast<std::int64_t>(detail::le64(v.data)));
      return detail::xsd_date_text(p) + "T" + detail::xsd_time_text(p) + "Z";
    }
    case tok::xsd_date: {
      const xsd_parts p = detail::xsd_date_parts(static_cast<std::int64_t>(detail::le64(v.data)));
      // .NET writes the zone with its sign reversed.
      return detail::xsd_date_text(p) + detail::zone_text(-p.zone_minutes);
    }
    case tok::xsd_time:
      return detail::xsd_time_text(detail::xsd_time_parts(static_cast<std::int64_t>(detail::le64(v.data)))) + "Z";
    case tok::xsd_katmai_date:
      return detail::date_text(*binxml::value_datetime_ticks(v));
    case tok::xsd_katmai_datetime: {
      const std::int64_t t = *binxml::value_datetime_ticks(v);
      return detail::date_text(t) + "T" + detail::time_text(t);
    }
    case tok::xsd_katmai_time:
      return detail::time_text(*binxml::value_datetime_ticks(v));
    default:
      detail::fail("Token 0x{:02X} has no text value", v.token);
  }
}

}  // namespace binxml
