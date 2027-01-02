#include "pat/game/character_portraits.hpp"

#include "pat/content/scenario_content.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace pat::game {
namespace {

constexpr std::array<const char*, 5> kStageNames{"child", "adolescent", "prime", "mature", "elder"};
constexpr std::array<std::size_t, 5> kPortraitCounts{8, 8, 50, 8, 8};

}  // namespace

CharacterPortraitIndex::CharacterPortraitIndex(const sim::World& world,
                                               const content::ScenarioDefinition* campaign,
                                               const sim::DemographyRules& demography) {
    if (!world.dynasty_mode())
        return;
    const auto& rules = campaign && campaign->people_rules ? campaign->people_rules->demography : demography;
    // A prepared campaign has no GameSetup yet. Both its preview and the running game must use
    // the same authored date. The calendar fallback serves standalone prototype worlds.
    const auto start = campaign ? campaign->start_date
                       : world.game().setup.present
                           ? world.game().setup.start_date
                           : sim::Date::from_days(static_cast<std::int32_t>(world.today().days() -
                                                                            world.calendar().tick_count()));
    const auto& people = world.characters();
    files_.resize(people.ids.capacity());
    const auto starting_stage = [&](std::size_t i) {
        return static_cast<std::size_t>(sim::life_stage(rules, sim::age_years(people.birth_date[i], start)));
    };
    std::array<std::array<std::size_t, 5>, 2> counts{};
    for (std::size_t i = 0; i < files_.size(); ++i) {
        const sim::CharacterId person(static_cast<sim::CharacterId::value_type>(i));
        if (world.exists(person))
            ++counts[people.sex[i] == sim::Sex::Male ? 0 : 1][starting_stage(i)];
    }
    std::array<std::array<std::size_t, 5>, 2> next{};
    for (std::size_t i = 0; i < files_.size(); ++i) {
        const sim::CharacterId person(static_cast<sim::CharacterId::value_type>(i));
        if (!world.exists(person))
            continue;
        const bool male = people.sex[i] == sim::Sex::Male;
        const auto initial_stage = starting_stage(i);
        auto ordinal = next[male ? 0 : 1][initial_stage]++;
        if (people.portrait[i] == 0)
            continue;
        const auto age_on = world.is_alive(person) ? world.today() : people.death_date[i];
        const auto stage =
            static_cast<std::size_t>(sim::life_stage(rules, sim::age_years(people.birth_date[i], age_on)));
        // Keep the destination's original identities first, then reserve blocks for each
        // younger starting cohort. Only the final child cohort can grow through later births,
        // so neither arrivals into a stage nor deaths can renumber another person's block.
        for (auto cohort = stage; cohort > initial_stage; --cohort)
            ordinal += counts[male ? 0 : 1][cohort];
        files_[i] = std::string("portraits/") + (male ? "m_" : "f_") + kStageNames[stage] + "_" +
                    std::to_string(ordinal % kPortraitCounts[stage]) + ".jpg";
    }
}

const std::string& CharacterPortraitIndex::file(sim::CharacterId person) const noexcept {
    static const std::string empty;
    return person.valid() && person.index() < files_.size() ? files_[person.index()] : empty;
}

}  // namespace pat::game
