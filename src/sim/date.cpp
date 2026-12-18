#include "pat/sim/date.hpp"

#include <algorithm>

namespace pat::sim {

Date date_plus_months(Date date, int months) noexcept {
    const YearMonthDay ymd = date.ymd();
    const int index = ymd.year * 12 + (ymd.month - 1) + months;
    int year = index / 12;
    int month = index % 12;
    if (month < 0) {
        --year;
        month += 12;
    }
    ++month;
    return Date::from_ymd(year, month, std::min(ymd.day, Date::days_in_month(year, month)));
}

std::string to_string(Date date) {
    const YearMonthDay v = date.ymd();
    return std::format("{:04}-{:02}-{:02}", v.year, v.month, v.day);
}

}  // namespace pat::sim
