#include "pat/content/m1_scenario.hpp"
#include "pat/content/religion_content.hpp"
#include "pat/sim/conception.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "army_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat;
namespace rel = sim::religion;

namespace {

constexpr std::string_view kSetup = "scenarios/m1/faiths.pd";

data::MemorySource religion_definitions() {
    auto source = army_fixture::shipped_source(false);
    for (const auto* path : {"balance/religion.pd", "religion/faiths.pd"}) {
        source.add(path, court_fixture::shipped_text(path));
    }
    return source;
}

}  // namespace

TEST_CASE("religion setup: explicit seeding installs the shipped M1 starting state") {
    const auto map = mapdata::generate_map(content::m1_map_params());
    auto loaded = content::load_m1_scenario(PATRIARCH_DATA_DIR, map, 7);
    REQUIRE_MESSAGE(loaded.has_value(), (loaded.has_value() ? "" : loaded.error().message));
    auto& scenario = loaded.value();
    auto& world = scenario.world;
    CHECK_FALSE(world.religion_enabled());

    const data::DirectorySource source(PATRIARCH_DATA_DIR);
    const auto religion = content::load_religion_content(source);
    REQUIRE_MESSAGE(religion.has_value(),
                    (religion.has_value() ? "" : content::format_errors(religion.error())));
    REQUIRE(religion.value().setup.has_value());
    const auto& rules = religion.value().rules;

    sim::World incomplete(world.today(), 7);
    REQUIRE(incomplete.enable_dynasty_mode());
    const auto incomplete_hash = incomplete.compute_hash();
    auto rejected = content::seed_m1_religion(incomplete, scenario.registry, religion.value());
    CHECK_FALSE(rejected.has_value());
    CHECK_FALSE(incomplete.religion_enabled());
    CHECK(incomplete.religion() == rel::State{});
    CHECK(incomplete.compute_hash() == incomplete_hash);

    // The foundation loader creates the M1 economy. Session assembly adds the people before
    // seeding, since a house without living members is extinct by the World's definition.
    CHECK_FALSE(content::seed_m1_religion(world, scenario.registry, religion.value()).has_value());
    CHECK_FALSE(world.religion_enabled());
    for (std::uint32_t i = 0; i < world.dynasties().size(); ++i) {
        sim::CharacterInit founder;
        founder.dynasty = sim::DynastyId(i);
        founder.sex = sim::Sex::Male;
        founder.birth_date = sim::Date::from_ymd(1670, 1, 1);
        REQUIRE(world.create_character(founder).valid());
    }
    const auto seeded = content::seed_m1_religion(world, scenario.registry, religion.value());
    REQUIRE_MESSAGE(seeded.has_value(), (seeded.has_value() ? "" : seeded.error().message));
    REQUIRE(world.religion_enabled());

    const auto& state = world.religion();
    CHECK(state.meta.official_faith == 1);
    CHECK(state.log.empty());
    const auto& church = state.church;
    CHECK(church.head_form == rel::HeadForm::Locum);
    CHECK(church.head_key == 1);
    CHECK(church.head_since == world.today());
    CHECK(church.authority_x100 == 6000);
    CHECK(church.unity_x100 == 4500);
    CHECK(church.dependence_x100 == 5500);
    CHECK(church.agenda == rel::ChurchAgenda::RestorePatriarchate);
    CHECK(church.agenda_since == world.today());
    CHECK(church.policy == rel::ChurchPolicy::Normal);
    CHECK(church.policy_locked_until == sim::date_plus_months(world.today(), rules.policy_lock_months));
    CHECK(church.council_stage == rel::CouncilStage::None);
    CHECK(church.council_opened == sim::kNoDate);
    CHECK(church.council_due == sim::kNoDate);
    CHECK(church.council_ready == sim::date_plus_months(world.today(), rules.council_grace_months));

    REQUIRE(state.dynasties.size() == 4);
    for (std::uint32_t i = 0; i < state.dynasties.size(); ++i) {
        const auto& dynasty = state.dynasties[i];
        CHECK(dynasty.dynasty == sim::DynastyId(i));
        CHECK(dynasty.faith == 1);
        CHECK(dynasty.stance == rel::FaithStance::Support);
        CHECK(dynasty.favor_x100 == 5000);
        CHECK(dynasty.since == world.today());
        CHECK(dynasty.donate_ready == sim::kNoDate);
        CHECK(dynasty.pending_due == sim::kNoDate);
    }

    constexpr std::array<std::uint8_t, rel::kMaxShareSlots> mixed_faiths{
        1, 2, rel::kEmptyFaith, rel::kEmptyFaith};
    constexpr std::array<std::uint8_t, rel::kMaxShareSlots> default_faiths{
        1, rel::kEmptyFaith, rel::kEmptyFaith, rel::kEmptyFaith};
    constexpr std::array<std::uint16_t, rel::kMaxShareSlots> mixed_shares{920, 80, 0, 0};
    constexpr std::array<std::uint16_t, rel::kMaxShareSlots> default_shares{1000, 0, 0, 0};
    const auto& names = world.provinces().name;
    for (const auto& entry : religion.value().setup->provinces) {
        INFO(entry.province);
        const auto* definition = scenario.registry.find("province", entry.province);
        REQUIRE(definition != nullptr);
        const auto match = std::ranges::find(names, definition->id);
        REQUIRE(match != names.end());
        const sim::ProvinceId province(static_cast<std::uint32_t>(match - names.begin()));
        CHECK(world.find_province_faith(province) != nullptr);
    }
    std::size_t cold = 0;
    for (std::uint32_t i = 0; i < world.provinces().size(); ++i) {
        const sim::ProvinceId province(i);
        const auto row = world.province_faith(province);
        if (world.find_province_faith(province)) {
            CHECK(row.faith == mixed_faiths);
            CHECK(row.share_pm == mixed_shares);
            CHECK(row.band == 0x21);
        } else {
            ++cold;
            CHECK(row.faith == default_faiths);
            CHECK(row.share_pm == default_shares);
        }
    }
    CHECK(state.meta.ob_avg_pm > 0);
    CHECK(state.meta.ob_avg_pm < 80);
    CHECK(state.provinces.size() == 20);
    CHECK(cold == 304);
    test::require_valid(world);
}

TEST_CASE("religion setup: missing scenario data uses sparse official-faith defaults") {
    const auto religion = content::load_religion_content(religion_definitions());
    REQUIRE_MESSAGE(religion.has_value(),
                    (religion.has_value() ? "" : content::format_errors(religion.error())));
    CHECK_FALSE(religion.value().setup.has_value());

    sim::World world(sim::Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    const auto province = world.create_province(core::StringId(1), {}, core::Fixed32::from_int(100));
    REQUIRE(content::seed_m1_religion(world, data::ContentRegistry{}, religion.value()).has_value());
    REQUIRE(world.religion_enabled());
    const auto& state = world.religion();
    CHECK(state.meta.official_faith == 1);
    CHECK(state.dynasties.empty());
    CHECK(state.provinces.empty());
    CHECK(state.log.empty());
    const auto faith = world.province_faith(province);
    CHECK(faith.faith[0] == 1);
    CHECK(faith.share_pm[0] == 1000);
}

TEST_CASE("religion setup: malformed rows fail validation at the setup file") {
    auto setup = court_fixture::shipped_text(kSetup);
    using court_fixture::replace_once;
    std::string_view expected;
    SUBCASE("shares do not sum to 1000 per mille") {
        replace_once(setup,
                     "province:ru_moskva shares = [ { faith = faith:orthodox pm = 920 }",
                     "province:ru_moskva shares = [ { faith = faith:orthodox pm = 919 }");
        expected = "must sum to 1000";
    }
    SUBCASE("unknown province key") {
        replace_once(setup, "province:ru_moskva shares", "province:ru_missing shares");
        expected = "there is no province 'ru_missing'";
    }
    SUBCASE("duplicate province key") {
        replace_once(setup, "province:ru_moskva shares", "province:ru_borovsk shares");
        expected = "duplicate religion province 'ru_borovsk'";
    }
    SUBCASE("duplicate dynasty key") {
        replace_once(setup, "dynasty:naryshkin faith", "dynasty:golitsyn faith");
        expected = "duplicate religion dynasty 'golitsyn'";
    }
    auto source = religion_definitions();
    source.add(std::string(kSetup), std::move(setup));
    const auto religion = content::load_religion_content(source);
    REQUIRE_FALSE(religion.has_value());
    INFO(content::format_errors(religion.error()));
    const auto& errors = religion.error();
    const auto matching = std::ranges::find_if(errors, [&](const auto& error) {
        return error.diagnostic.message.find(expected) != std::string::npos;
    });
    REQUIRE(matching != errors.end());
    CHECK(matching->file == kSetup);
}
