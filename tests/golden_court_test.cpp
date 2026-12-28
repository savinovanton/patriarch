// E10-T20. Protect the court's own parts on the first M1 anniversary. The
// neighbouring feud and influence parts have separate acceptance contracts.
#include "pat/content/campaign.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/court/invariants.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>

TEST_CASE("court campaign: the second-day regional scan uses the twenty opening districts") {
    namespace sim = pat::sim;
    namespace content = pat::content;
    const auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, 7, std::nullopt, nullptr);
    REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
    const auto& start = prepared.value();
    REQUIRE(start.definition != nullptr);
    REQUIRE(start.definition->registry != nullptr);
    REQUIRE(start.session.court_rules != nullptr);
    const auto& registry = *start.definition->registry;
    const auto& provinces = start.world.provinces();
    const auto key_of = [&](sim::ProvinceId province) {
        return registry.ids().view(provinces.name[province.index()]);
    };
    const auto region = content::campaign_start_region(*start.definition, start.world);
    constexpr std::array<std::string_view, 20> expected_region{"ru_borovsk",
                                                               "ru_dmitrov",
                                                               "ru_iaroslavl",
                                                               "ru_iurev_polskii",
                                                               "ru_kashira",
                                                               "ru_klin",
                                                               "ru_kolomna",
                                                               "ru_maloiaroslavets",
                                                               "ru_moskva",
                                                               "ru_mozhaisk",
                                                               "ru_pereslavl_zalesskii",
                                                               "ru_rostov",
                                                               "ru_ruza",
                                                               "ru_serpukhov",
                                                               "ru_suzdal",
                                                               "ru_tver",
                                                               "ru_vereia",
                                                               "ru_vladimir",
                                                               "ru_volok_lamskii",
                                                               "ru_zvenigorod"};
    REQUIRE(region.size() == expected_region.size());
    std::set<std::string_view> actual_region;
    std::size_t estates = 0;
    for (const auto province : region) {
        actual_region.insert(key_of(province));
        estates += provinces.owner[province.index()].valid();
    }
    CHECK(actual_region == std::set<std::string_view>(expected_region.begin(), expected_region.end()));
    CHECK(estates == 16);
    CHECK(actual_region.contains("ru_moskva"));
    REQUIRE(start.definition->foundable_provinces.size() == 3);
    for (const auto& key : start.definition->foundable_provinces) {
        CHECK(actual_region.contains(key));
    }

    REQUIRE(start.world.court().offices.size() == 5);
    REQUIRE(start.world.court().vacancies.empty());
    auto live = content::assemble_session(start.session, start.world);
    REQUIRE(live.tick().date == sim::Date::from_ymd(1703, 1, 1));
    REQUIRE(live.tick().date == sim::Date::from_ymd(1703, 1, 2));
    const auto& world = live.world();
    CHECK(world.court().offices == start.world.court().offices);
    using RegionalSeat = std::pair<sim::court::OfficeTypeId, std::string_view>;
    const std::set<RegionalSeat> expected_seats{{5, "ru_maloiaroslavets"},
                                                {5, "ru_moskva"},
                                                {5, "ru_tver"},
                                                {5, "ru_vladimir"},
                                                {7, "ru_moskva"},
                                                {7, "ru_tver"},
                                                {7, "ru_vladimir"}};
    std::set<RegionalSeat> actual_seats;
    for (const auto& vacancy : world.court().vacancies) {
        const auto* office = start.session.court_rules->find_office(vacancy.type);
        REQUIRE(office != nullptr);
        if (office->seats.rule == sim::SeatRule::Fixed)
            continue;
        const sim::ProvinceId province(vacancy.locus);
        CHECK(std::ranges::find(region, province) != region.end());
        actual_seats.emplace(vacancy.type, key_of(province));
    }
    CHECK(actual_seats == expected_seats);
    CHECK(world.court().vacancies.size() == 22);
    CHECK(sim::check_court_invariants(world, *start.session.court_rules).empty());
}

TEST_CASE("golden court: monthly petitions through the first M1 anniversary") {
    namespace sim = pat::sim;
    namespace content = pat::content;
    constexpr std::uint64_t seed = 7;
    const auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, seed, std::nullopt, nullptr);
    REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
    const auto& start = prepared.value();
    REQUIRE(start.commands.empty());
    REQUIRE(start.session.campaign != nullptr);
    REQUIRE(start.session.court_rules != nullptr);
    const auto& rules = *start.session.court_rules;
    CHECK(rules.balance.ai_gift_permille == 50);
    CHECK(rules.balance.ai_gift_cap_kop == 30'000);
    auto live = content::assemble_session(start.session, start.world);
    const auto opening = start.world.today();
    const auto finish = sim::anniversary_in_year(opening, opening.year() + 1);
    std::set<std::tuple<int, int, sim::DynastyId>> submitted;
    for (int day = 0; day <= finish - opening; ++day) {
        const auto& tick = live.tick();
        REQUIRE(tick.date == opening + day);
        for (const auto& order : live.pending_internal()) {
            const auto* bid = std::get_if<sim::cmd::PetitionForOffice>(&order.payload);
            if (!bid)
                continue;
            const auto house = order.actor;
            REQUIRE(house.valid());
            CHECK(sim::is_monthly_slot(house.value(), tick.date));
            const bool first = submitted.emplace(tick.date.year(), tick.date.month(), house).second;
            CHECK(first);
            CHECK(bid->gift_kop >= 0);
            CHECK(bid->gift_kop <= rules.balance.ai_gift_cap_kop);
            // The treasury and debts can change after the monthly slot. The
            // court AI tests check those limits at the actual decision point.
        }
    }
    const auto& world = live.world();
    REQUIRE(world.today() == finish);
    REQUIRE(world.check_invariants().empty());
    REQUIRE(sim::check_court_invariants(world, rules).empty());
    const auto hash = world.compute_hash();
    constexpr std::array parts{sim::ExtPart::CourtMeta,
                               sim::ExtPart::CourtOffice,
                               sim::ExtPart::CourtVacancy,
                               sim::ExtPart::CourtPetition,
                               sim::ExtPart::CourtServant,
                               sim::ExtPart::CourtFavor,
                               sim::ExtPart::CourtPortfolio};
    std::ifstream input(std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "court_m1_golden.txt");
    for (const auto part : parts) {
        const auto index = static_cast<std::size_t>(part);
        CAPTURE(index);
        std::string expected;
        REQUIRE(static_cast<bool>(input >> expected));
        CHECK(std::format("{:016x}", hash.ext[index]) == expected);
    }
    std::string extra;
    CHECK_FALSE(static_cast<bool>(input >> extra));
}
