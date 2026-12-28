#pragma once

#include <cstdint>
#include <string>

namespace pat::ui {

struct CourtDenialView {
    std::uint16_t code = 0;
    std::int32_t a = 0;
    std::int32_t b = 0;
    std::string text;
};

}  // namespace pat::ui
