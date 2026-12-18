#include "pat/ui/text.hpp"

#include "pat/core/utf8.hpp"

namespace pat::ui {

using loc::Arg;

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
        text.replace(0, 1, "\xE2\x88\x92");  // U+2212
    }
    return n > 0 ? "+" + text : text;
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
