#include "pat/ui/text.hpp"

#include "pat/core/utf8.hpp"

namespace pat::ui {

using loc::Arg;

namespace {

constexpr const char* kMinus = "\xE2\x88\x92";  // U+2212

std::string scaled_hundredths(const loc::Localizer* loc, std::int64_t amount, HundredthsStyle style) {
    // Divide before taking the magnitude, including when amount is INT64_MIN.
    const auto whole = amount / 100;
    const auto remainder = amount % 100;
    const auto magnitude = whole < 0 ? -whole : whole;
    const auto fraction = remainder < 0 ? -remainder : remainder;
    std::string digits;
    if (fraction != 0) {
        digits = std::to_string(100 + fraction).substr(1);
        if (style == HundredthsStyle::Compact && digits.back() == '0') {
            digits.pop_back();
        }
    }

    std::string result;
    if (loc == nullptr) {
        result = std::to_string(magnitude);
        if (!digits.empty()) {
            result += '.';
            result += digits;
        }
    } else if (digits.empty()) {
        result = style == HundredthsStyle::Roubles ? loc->format("ui.fmt.rouble", {Arg("n", magnitude)})
                                                   : format_number(*loc, magnitude);
    } else if (style == HundredthsStyle::Roubles) {
        result = loc->format("ui.fmt.rouble_kop", {Arg("n", magnitude), Arg("kop", digits)});
    } else {
        result = loc->format("ui.fmt.decimal", {Arg("whole", magnitude), Arg("frac", digits)});
    }
    if (amount < 0) {
        result.insert(0, style == HundredthsStyle::Compact ? "-" : kMinus);
    }
    return result;
}

}  // namespace

std::string format_number(const loc::Localizer& loc, std::int64_t n) {
    return loc.format("ui.fmt.number", {Arg("n", n)});
}

std::string format_thousands(const loc::Localizer& loc, std::int64_t n) {
    return loc.format("ui.fmt.thousands", {Arg("n", n)});
}

std::string format_delta(const loc::Localizer& loc, std::int64_t n) {
    // Let the localizer group the signed value: negating INT64_MIN would overflow.
    std::string text = format_number(loc, n);
    if (n < 0 && text.starts_with('-')) {
        text.replace(0, 1, kMinus);
    }
    return n > 0 ? "+" + text : text;
}

std::string format_hundredths(const loc::Localizer& loc, std::int64_t amount, HundredthsStyle style) {
    return scaled_hundredths(&loc, amount, style);
}

std::string format_hundredths(std::int64_t amount) {
    return scaled_hundredths(nullptr, amount, HundredthsStyle::Compact);
}

std::string upper_text(std::string_view text) {
    // RmlUi's text-transform handles Latin only, and names of the world are Russian.
    return core::to_upper_utf8(text);
}

std::string house_initial(std::string_view house) {
    const auto start = house.find_first_not_of(' ');
    if (start == std::string_view::npos) {
        return {};
    }
    house.remove_prefix(start);
    return monogram(house.substr(0, house.find(' ')));
}

std::string monogram(std::string_view name) {
    std::string initials;
    for (int i = 0; i < 2; ++i) {
        const auto start = name.find_first_not_of(' ');
        if (start == std::string_view::npos) {
            break;
        }
        name.remove_prefix(start);
        initials.append(name.substr(0, core::utf8_sequence_length(name)));
        const auto next = name.find(' ');
        if (next == std::string_view::npos) {
            break;
        }
        name.remove_prefix(next);
    }
    return upper_text(initials);
}

}  // namespace pat::ui
