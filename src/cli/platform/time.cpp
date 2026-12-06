#include "platform/platform.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace platform {
namespace {

struct DateParts {
  std::int64_t year;
  unsigned int month;
  unsigned int day;
  unsigned int hour;
  unsigned int minute;
  unsigned int second;
  unsigned int millisecond;
};

constexpr std::int64_t kMillisecondsPerDay = 86400000;

std::int64_t floor_div(std::int64_t value, std::int64_t divisor) {
  const std::int64_t quotient = value / divisor;
  const std::int64_t remainder = value % divisor;
  return remainder < 0 ? quotient - 1 : quotient;
}

std::int64_t floor_mod(std::int64_t value, std::int64_t divisor) {
  const std::int64_t remainder = value % divisor;
  return remainder < 0 ? remainder + divisor : remainder;
}

DateParts civil_from_millis(std::int64_t epoch_millis) {
  const std::int64_t days = floor_div(epoch_millis, kMillisecondsPerDay);
  const std::int64_t millis_of_day = floor_mod(epoch_millis, kMillisecondsPerDay);
  const std::int64_t shifted = days + 719468;
  const std::int64_t era = floor_div(shifted, 146097);
  const std::int64_t day_of_era = shifted - era * 146097;
  const std::int64_t year_of_era =
      (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
  const std::int64_t zero_based_year = year_of_era + era * 400;
  const std::int64_t day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
  const std::int64_t month_prime = (5 * day_of_year + 2) / 153;
  const std::int64_t day = day_of_year - (153 * month_prime + 2) / 5 + 1;
  const std::int64_t month = month_prime < 10 ? month_prime + 3 : month_prime - 9;
  const std::int64_t year = zero_based_year + (month <= 2 ? 1 : 0);
  DateParts parts;
  parts.year = year;
  parts.month = static_cast<unsigned int>(month);
  parts.day = static_cast<unsigned int>(day);
  parts.hour = static_cast<unsigned int>(millis_of_day / 3600000);
  parts.minute = static_cast<unsigned int>((millis_of_day / 60000) % 60);
  parts.second = static_cast<unsigned int>((millis_of_day / 1000) % 60);
  parts.millisecond = static_cast<unsigned int>(millis_of_day % 1000);
  return parts;
}

std::int64_t days_from_civil(std::int64_t year, unsigned int month, unsigned int day) {
  const std::int64_t adjusted_year = year - (month <= 2 ? 1 : 0);
  const std::int64_t era = floor_div(adjusted_year, 400);
  const std::int64_t year_of_era = adjusted_year - era * 400;
  const std::int64_t month_prime = month > 2 ? static_cast<std::int64_t>(month) - 3 : static_cast<std::int64_t>(month) + 9;
  const std::int64_t day_of_year = (153 * month_prime + 2) / 5 + static_cast<std::int64_t>(day) - 1;
  const std::int64_t day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
  return era * 146097 + day_of_era - 719468;
}

void append_digits(std::string& out, std::int64_t value, int width) {
  char buffer[24];
  int index = 0;
  std::int64_t remaining = value < 0 ? -value : value;
  do {
    buffer[index] = static_cast<char>('0' + (remaining % 10));
    remaining /= 10;
    ++index;
  } while (remaining > 0);
  for (int count = index; count < width; ++count) out += '0';
  for (int position = index - 1; position >= 0; --position) out += buffer[position];
}

bool parse_fixed(std::string_view text, std::size_t offset, std::size_t length, int& out) {
  if (offset + length > text.size()) return false;
  int value = 0;
  for (std::size_t index = 0; index < length; ++index) {
    const char ch = text[offset + index];
    if (ch < '0' || ch > '9') return false;
    value = value * 10 + (ch - '0');
  }
  out = value;
  return true;
}

}  // namespace

std::int64_t clock_now_millis() {
  const auto now = std::chrono::system_clock::now();
  const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch());
  return static_cast<std::int64_t>(millis.count());
}

std::int64_t clock_monotonic_millis() {
  const auto now = std::chrono::steady_clock::now();
  const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch());
  return static_cast<std::int64_t>(millis.count());
}

std::string clock_format_iso_millis(std::int64_t epoch_millis) {
  const DateParts parts = civil_from_millis(epoch_millis);
  std::string out;
  out.reserve(24);
  append_digits(out, parts.year, 4);
  out += '-';
  append_digits(out, parts.month, 2);
  out += '-';
  append_digits(out, parts.day, 2);
  out += 'T';
  append_digits(out, parts.hour, 2);
  out += ':';
  append_digits(out, parts.minute, 2);
  out += ':';
  append_digits(out, parts.second, 2);
  out += '.';
  append_digits(out, parts.millisecond, 3);
  out += 'Z';
  return out;
}

bool clock_parse_iso_millis(std::string_view text, std::int64_t& epoch_millis) {
  if (text.size() < 20) return false;
  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;
  if (!parse_fixed(text, 0, 4, year)) return false;
  if (text[4] != '-' || !parse_fixed(text, 5, 2, month)) return false;
  if (text[7] != '-' || !parse_fixed(text, 8, 2, day)) return false;
  if (text[10] != 'T' || !parse_fixed(text, 11, 2, hour)) return false;
  if (text[13] != ':' || !parse_fixed(text, 14, 2, minute)) return false;
  if (text[16] != ':' || !parse_fixed(text, 17, 2, second)) return false;
  if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) return false;
  int millisecond = 0;
  std::size_t cursor = 19;
  if (cursor < text.size() && text[cursor] == '.') {
    cursor += 1;
    if (!parse_fixed(text, cursor, 3, millisecond)) return false;
    cursor += 3;
  }
  if (cursor < text.size() && text[cursor] == 'Z') cursor += 1;
  if (cursor != text.size()) return false;
  const std::int64_t days = days_from_civil(year, static_cast<unsigned int>(month), static_cast<unsigned int>(day));
  epoch_millis = days * kMillisecondsPerDay + static_cast<std::int64_t>(hour) * 3600000 +
                 static_cast<std::int64_t>(minute) * 60000 + static_cast<std::int64_t>(second) * 1000 +
                 millisecond;
  return true;
}

}  // namespace platform
}  // namespace cli
}  // namespace gda
