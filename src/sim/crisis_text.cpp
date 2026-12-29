#include "pat/sim/crisis_text.hpp"

#include "pat/sim/economy/breakdown.hpp"

#include <array>
#include <cstddef>

namespace pat::sim::crisis {

namespace {

constexpr std::array<economy::TermKey, 137> kTerms{{
    {16000, "crisis.term.id16000"}, {16001, "crisis.term.id16001"}, {16002, "crisis.term.id16002"},
    {16003, "crisis.term.id16003"}, {16004, "crisis.term.id16004"}, {16005, "crisis.term.id16005"},
    {16006, "crisis.term.id16006"}, {16007, "crisis.term.id16007"}, {16008, "crisis.term.id16008"},
    {16009, "crisis.term.id16009"}, {16010, "crisis.term.id16010"}, {16011, "crisis.term.id16011"},
    {16012, "crisis.term.id16012"}, {16013, "crisis.term.id16013"}, {16014, "crisis.term.id16014"},
    {16015, "crisis.term.id16015"}, {16016, "crisis.term.id16016"}, {16017, "crisis.term.id16017"},
    {16018, "crisis.term.id16018"}, {16019, "crisis.term.id16019"}, {16020, "crisis.term.id16020"},
    {16021, "crisis.term.id16021"}, {16100, "crisis.term.id16100"}, {16101, "crisis.term.id16101"},
    {16102, "crisis.term.id16102"}, {16103, "crisis.term.id16103"}, {16104, "crisis.term.id16104"},
    {16105, "crisis.term.id16105"}, {16106, "crisis.term.id16106"}, {16107, "crisis.term.id16107"},
    {16108, "crisis.term.id16108"}, {16109, "crisis.term.id16109"}, {16110, "crisis.term.id16110"},
    {16111, "crisis.term.id16111"}, {16120, "crisis.term.id16120"}, {16121, "crisis.term.id16121"},
    {16122, "crisis.term.id16122"}, {16123, "crisis.term.id16123"}, {16124, "crisis.term.id16124"},
    {16125, "crisis.term.id16125"}, {16200, "crisis.term.id16200"}, {16201, "crisis.term.id16201"},
    {16202, "crisis.term.id16202"}, {16203, "crisis.term.id16203"}, {16204, "crisis.term.id16204"},
    {16205, "crisis.term.id16205"}, {16206, "crisis.term.id16206"}, {16207, "crisis.term.id16207"},
    {16210, "crisis.term.id16210"}, {16211, "crisis.term.id16211"}, {16212, "crisis.term.id16212"},
    {16213, "crisis.term.id16213"}, {16214, "crisis.term.id16214"}, {16215, "crisis.term.id16215"},
    {16216, "crisis.term.id16216"}, {16300, "crisis.term.id16300"}, {16301, "crisis.term.id16301"},
    {16302, "crisis.term.id16302"}, {16303, "crisis.term.id16303"}, {16304, "crisis.term.id16304"},
    {16305, "crisis.term.id16305"}, {16310, "crisis.term.id16310"}, {16311, "crisis.term.id16311"},
    {16312, "crisis.term.id16312"}, {16313, "crisis.term.id16313"}, {16314, "crisis.term.id16314"},
    {16315, "crisis.term.id16315"}, {16316, "crisis.term.id16316"}, {16317, "crisis.term.id16317"},
    {16400, "crisis.term.id16400"}, {16401, "crisis.term.id16401"}, {16402, "crisis.term.id16402"},
    {16403, "crisis.term.id16403"}, {16404, "crisis.term.id16404"}, {16405, "crisis.term.id16405"},
    {16406, "crisis.term.id16406"}, {16407, "crisis.term.id16407"}, {16408, "crisis.term.id16408"},
    {16409, "crisis.term.id16409"}, {16410, "crisis.term.id16410"}, {16411, "crisis.term.id16411"},
    {16412, "crisis.term.id16412"}, {16413, "crisis.term.id16413"}, {16414, "crisis.term.id16414"},
    {16415, "crisis.term.id16415"}, {16416, "crisis.term.id16416"}, {16417, "crisis.term.id16417"},
    {16420, "crisis.term.id16420"}, {16421, "crisis.term.id16421"}, {16422, "crisis.term.id16422"},
    {16423, "crisis.term.id16423"}, {16500, "crisis.term.id16500"}, {16501, "crisis.term.id16501"},
    {16502, "crisis.term.id16502"}, {16503, "crisis.term.id16503"}, {16504, "crisis.term.id16504"},
    {16510, "crisis.term.id16510"}, {16511, "crisis.term.id16511"}, {16512, "crisis.term.id16512"},
    {16513, "crisis.term.id16513"}, {16514, "crisis.term.id16514"}, {16515, "crisis.term.id16515"},
    {16516, "crisis.term.id16516"}, {16517, "crisis.term.id16517"}, {16518, "crisis.term.id16518"},
    {16519, "crisis.term.id16519"}, {17000, "crisis.term.id17000"}, {17001, "crisis.term.id17001"},
    {17002, "crisis.term.id17002"}, {17003, "crisis.term.id17003"}, {17009, "crisis.term.id17009"},
    {17010, "crisis.term.id17010"}, {17011, "crisis.term.id17011"}, {17019, "crisis.term.id17019"},
    {17020, "crisis.term.id17020"}, {17021, "crisis.term.id17021"}, {17022, "crisis.term.id17022"},
    {17029, "crisis.term.id17029"}, {17030, "crisis.term.id17030"}, {17031, "crisis.term.id17031"},
    {17039, "crisis.term.id17039"}, {17040, "crisis.term.id17040"}, {17041, "crisis.term.id17041"},
    {17042, "crisis.term.id17042"}, {17043, "crisis.term.id17043"}, {17044, "crisis.term.id17044"},
    {17049, "crisis.term.id17049"}, {17050, "crisis.term.id17050"}, {17051, "crisis.term.id17051"},
    {17059, "crisis.term.id17059"}, {17060, "crisis.term.id17060"}, {17061, "crisis.term.id17061"},
    {17062, "crisis.term.id17062"}, {17069, "crisis.term.id17069"}, {17070, "crisis.term.id17070"},
    {17071, "crisis.term.id17071"}, {17079, "crisis.term.id17079"},
}};
static_assert(economy::is_sorted_term_table(kTerms));

constexpr std::array<std::string_view, kComponentCount> kComponents{"crisis.component.fiscal",
                                                                    "crisis.component.war",
                                                                    "crisis.component.recruit",
                                                                    "crisis.component.mood",
                                                                    "crisis.component.court",
                                                                    "crisis.component.church",
                                                                    "crisis.component.clarity",
                                                                    "crisis.component.authority"};

constexpr std::array<std::string_view, kStabilityReasonCount> kReasons{
    "crisis.reason.taxes_heavy",       "crisis.reason.arrears",
    "crisis.reason.deficit",           "crisis.reason.war_fatigue",
    "crisis.reason.recruit_heavy",     "crisis.reason.recruit_short",
    "crisis.reason.estates_unhappy",   "crisis.reason.court_opposition",
    "crisis.reason.known_plots",       "crisis.reason.purge_heat",
    "crisis.reason.church_conflict",   "crisis.reason.throne_vacant",
    "crisis.reason.throne_disputed",   "crisis.reason.heir_appointed",
    "crisis.reason.heir_lawful",       "crisis.reason.heir_minor",
    "crisis.reason.no_heirs",          "crisis.reason.rival_claims",
    "crisis.reason.emperor_authority", "crisis.reason.legacy"};

constexpr std::array<std::string_view, kPhaseCount> kPhaseNames{"crisis.phase.smoulder.name",
                                                                "crisis.phase.unrest.name",
                                                                "crisis.phase.plots.name",
                                                                "crisis.phase.coup_window.name"};
constexpr std::array<std::string_view, kPhaseCount> kPhaseHints{"crisis.phase.smoulder.hint",
                                                                "crisis.phase.unrest.hint",
                                                                "crisis.phase.plots.hint",
                                                                "crisis.phase.coup_window.hint"};
constexpr std::array<std::string_view, 4> kBands{
    "crisis.band.order", "crisis.band.tension", "crisis.band.crisis", "crisis.band.collapse"};

}  // namespace

std::string_view component_key(Component component) noexcept {
    const auto index = static_cast<std::size_t>(component);
    return index < kComponents.size() ? kComponents[index] : std::string_view{};
}

std::string_view legacy_component_key() noexcept {
    return "crisis.component.legacy";
}

std::string_view stability_reason_key(StabilityReason reason) noexcept {
    const auto code = static_cast<std::size_t>(reason);
    return code >= 1 && code <= kReasons.size() ? kReasons[code - 1] : std::string_view{};
}

std::string_view phase_name_key(std::uint8_t phase) noexcept {
    return phase < kPhaseNames.size() ? kPhaseNames[phase] : std::string_view{};
}

std::string_view phase_hint_key(std::uint8_t phase) noexcept {
    return phase < kPhaseHints.size() ? kPhaseHints[phase] : std::string_view{};
}

std::string_view band_key(std::uint8_t band) noexcept {
    return band < kBands.size() ? kBands[band] : std::string_view{};
}

std::string_view term_key(std::uint16_t code) noexcept {
    return economy::find_term_key(kTerms, code);
}
std::size_t term_code_count() noexcept {
    return kTerms.size();
}
std::uint16_t term_code_at(std::size_t index) noexcept {
    return index < kTerms.size() ? kTerms[index].code : 0;
}

}  // namespace pat::sim::crisis
