#pragma once

#include <I18n.h>

#include <cstddef>
#include <ctime>

#include "components/DateFormat.h"

// Short day and month names, indexed as struct tm counts them (tm_wday from Sunday, tm_mon from
// January), and a date written with them in the interface language's order.
namespace DateNames {

inline constexpr StrId kShortDays[] = {
    StrId::STR_WEATHER_DAY_SUN, StrId::STR_WEATHER_DAY_MON, StrId::STR_WEATHER_DAY_TUE, StrId::STR_WEATHER_DAY_WED,
    StrId::STR_WEATHER_DAY_THU, StrId::STR_WEATHER_DAY_FRI, StrId::STR_WEATHER_DAY_SAT};
inline constexpr StrId kShortMonths[] = {
    StrId::STR_WEATHER_MONTH_JAN, StrId::STR_WEATHER_MONTH_FEB, StrId::STR_WEATHER_MONTH_MAR,
    StrId::STR_WEATHER_MONTH_APR, StrId::STR_WEATHER_MONTH_MAY, StrId::STR_WEATHER_MONTH_JUN,
    StrId::STR_WEATHER_MONTH_JUL, StrId::STR_WEATHER_MONTH_AUG, StrId::STR_WEATHER_MONTH_SEP,
    StrId::STR_WEATHER_MONTH_OCT, StrId::STR_WEATHER_MONTH_NOV, StrId::STR_WEATHER_MONTH_DEC};

// "Thu 24 Dec" as the language writes it, with the year when asked for.
inline void format(char* out, const size_t size, const struct tm& date, const bool withYear = false) {
  DateFormat::fill(
      out, size, withYear ? tr(STR_DATE_FORMAT_YEAR) : tr(STR_DATE_FORMAT),
      {I18N.get(kShortDays[date.tm_wday]), date.tm_mday, I18N.get(kShortMonths[date.tm_mon]), date.tm_year + 1900});
}

}  // namespace DateNames
