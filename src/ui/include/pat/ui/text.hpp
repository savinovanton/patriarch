#pragma once

#include "pat/loc/localizer.hpp"

#include <cstdint>
#include <string>
#include <string_view>

// Small helpers that turn numbers into text through the string table (ui.fmt.*). Windows and the code
// that builds their snapshots share them, so "12 480" and "94 т" look the same everywhere.

namespace pat::ui {

/// "12 480": the number with group separators (ui.fmt.number).
[[nodiscard]] std::string format_number(const loc::Localizer& loc, std::int64_t n);

/// "94 т": the number in thousands (ui.fmt.thousands).
[[nodiscard]] std::string format_thousands(const loc::Localizer& loc, std::int64_t n);

/// "+84", "0" or "-12": a change with an explicit plus sign and a true minus sign U+2212 (the sign decides
/// the colour in the HUD).
[[nodiscard]] std::string format_delta(const loc::Localizer& loc, std::int64_t n);

enum class HundredthsStyle {
    Compact,    ///< "2,5" or "-0,01".
    TwoDigits,  ///< "2,50" or "−0,01".
    Roubles,    ///< Roubles and kopecks, such as "1 200 ₽" or "1 200,50 ₽".
};

/// Format an amount stored in hundredths. Whole amounts omit the decimal part.
[[nodiscard]] std::string format_hundredths(const loc::Localizer& loc,
                                            std::int64_t amount,
                                            HundredthsStyle style = HundredthsStyle::Compact);

/// Compact decimal with a point and no digit grouping, as used on the gift board.
[[nodiscard]] std::string format_hundredths(std::int64_t amount);

/// Upper case for Latin and Cyrillic letters in UTF-8 ("Голицыных" -> "ГОЛИЦЫНЫХ"): RmlUi's
/// `text-transform: uppercase` works for Latin only. Used for names that come from the world and sit in
/// upper-case captions ("РОД ГОЛИЦЫНЫХ"); fixed captions are written upper case in the string table.
[[nodiscard]] std::string upper_text(std::string_view text);

/// One uppercase letter for the live house crest, or an empty string for a blank name.
[[nodiscard]] std::string house_initial(std::string_view house);

/// Upper-case initials of the first two words, shared by family and character cards.
[[nodiscard]] std::string monogram(std::string_view name);

}  // namespace pat::ui
