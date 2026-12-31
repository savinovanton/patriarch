#include "pat/sim/command_changes.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/religion/commands.hpp"
#include "pat/sim/religion/favor.hpp"

#include <doctest/doctest.h>

#include <array>
#include <limits>
#include <variant>

#include "world_fixture.hpp"

using namespace pat::sim;
namespace rel = pat::sim::religion;

namespace {

constexpr DynastyId kCrown{0}, kHouse{1};
constexpr auto kPayer = economy::AccountRef::of(kHouse);
constexpr auto kDonationLine = economy::LedgerCode::ChurchDonations;
constexpr auto kStart = Date::from_ymd(1704, 1, 1);
constexpr auto kFebruary = Date::from_ymd(1704, 2, 1);
constexpr auto kCouncil = static_cast<std::uint8_t>(rel::DonationPurpose::Council);
constexpr auto kScenario = static_cast<std::uint16_t>(rel::ReligionReason::Scenario);

struct Scene {
    World world{kStart, 7};
    rel::ReligionRules religion = rel::ReligionRules::defaults();
    CourtRules court_rules = CourtRules::defaults();
    CommandLog log;
    CommandChanges command_changes;

    explicit Scene(std::int32_t cooldown = 30,
                   economy::Kopecks treasury = 1'000'000,
                   bool with_economy = true) {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kCrown, kHouse}) {
            REQUIRE(world.create_dynasty(pat::core::StringId(1 + house.value())) == house);
            CharacterInit init;
            init.dynasty = house;
            init.birth_date = Date::from_ymd(1670, 1, 1);
            init.piety = pat::core::Fixed32::from_int(50);
            const auto head = world.create_character(init);
            REQUIRE(head.valid());
            REQUIRE(world.set_dynasty_head(house, head));
        }
        if (with_economy) {
            REQUIRE(world.enable_economy(kCrown));
            REQUIRE(world.set_initial_treasury(kPayer, treasury));
        }
        religion.donation_cooldown_days = cooldown;
        REQUIRE(world.enable_religion(religion));
    }

    [[nodiscard]] CommandContent content() const { return {.court = &court_rules, .religion = &religion}; }

    void advance_to(Date date) {
        while (world.today() < date)
            (void)world.advance_day();
    }

    void execute(const Command& command, CommandSource source = CommandSource::External) {
        const std::array commands{command};
        REQUIRE(process_commands(world, commands, source, log, content(), nullptr, nullptr, &command_changes)
                    .applied == 1);
    }

    void reject(const Command& command, rel::Denial code, Date retry_on = kNoDate) const {
        auto source = CommandSource::External;
        if (std::holds_alternative<cmd::AdjustChurchFavor>(command.payload)) {
            const auto external = validate(world, command, content(), source);
            REQUIRE_FALSE(external);
            CHECK(external.error().reason == Rejection::NotAuthorized);
            CHECK(external.error().code == static_cast<std::uint16_t>(rel::Denial::InternalOnly));
            source = CommandSource::Internal;
        }
        const auto result = validate(world, command, content(), source);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == static_cast<std::uint16_t>(code));
        CHECK(result.error().retry_on == retry_on);
    }

    void open_council(rel::HeadForm form) {
        auto church = world.religion().church;
        church.council_stage = rel::CouncilStage::Convened;
        church.council_form = form;
        church.council_opened = world.today();
        church.council_due = world.today() + religion.council_duration_days;
        REQUIRE(world.set_church_state(church));
    }

    [[nodiscard]] economy::Kopecks donation_line() const {
        const auto payer = world.resolve_account(kPayer);
        REQUIRE(payer.has_value());
        return world.economy().accounts.open_line(*payer, kDonationLine);
    }
};

std::int64_t term_value(const economy::Breakdown& details, std::uint16_t code) {
    const auto term = details.find(code);
    REQUIRE(term != economy::kNoNode);
    return details.node(term).value;
}

}  // namespace

TEST_CASE("religion favor: donations use one ledger line, a 30-day cooldown and a monthly cap") {
    Scene s;
    const Command small{kHouse, cmd::DonateToChurch{kHouse, 10'000}};
    const Command large{kHouse, cmd::DonateToChurch{kHouse, 25'000}};

    s.execute(small);
    CHECK(s.world.treasury(kPayer) == 990'000);
    CHECK(s.donation_line() == -10'000);
    CHECK(s.world.treasury(economy::AccountRef::crown()) == 0);
    CHECK(s.world.religion().church.wealth_kop == 10'000);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 5400);
    CHECK(s.world.dynasty_faith(kHouse).donate_ready == kStart + 30);
    REQUIRE(s.world.religion().log.size() == 1);
    CHECK(s.world.religion().log.front().kind == rel::LogKind::Donation);

    s.advance_to(kStart + 29);
    s.reject(large, rel::Denial::DonationCooldown, kStart + 30);
    s.advance_to(kStart + 30);
    s.execute(large);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 6000);
    CHECK(s.world.dynasty_faith(kHouse).month_gain_x100 == 1000);
    CHECK(s.world.religion().church.wealth_kop == 35'000);
    CHECK(s.donation_line() == -35'000);

    s.advance_to(kStart + 60);
    s.execute(large);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 7000);
    CHECK(s.world.dynasty_faith(kHouse).month_gain_x100 == 1000);
    pat::test::require_valid(s.world);
}

TEST_CASE("religion favor: month starts before the dynasty drift slot") {
    Scene s(0);
    const Command large{kHouse, cmd::DonateToChurch{kHouse, 25'000}};
    s.advance_to(kFebruary - 1);
    s.execute(large);
    s.advance_to(kFebruary);
    CHECK(term_value(rel::favor_breakdown(s.world, s.religion, kHouse), 21003) == 0);
    s.execute(large);
    rel::tick_favor(s.world, s.religion);
    CHECK(s.world.dynasty_faith(kHouse).month_gain_x100 == 1000);
    s.advance_to(kFebruary + 1);
    rel::tick_favor(s.world, s.religion);
    const auto favor_after_drift = s.world.dynasty_faith(kHouse).favor_x100;
    CHECK(favor_after_drift < 7000);
    s.execute(large);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == favor_after_drift);
    CHECK(s.world.dynasty_faith(kHouse).month_gain_x100 == 1000);
}

TEST_CASE("religion favor: a saturated monthly counter cannot overflow on the next donation") {
    Scene s(0);
    auto row = s.world.dynasty_faith(kHouse);
    row.donate_ready = kStart;
    row.month_gain_x100 = std::numeric_limits<std::int32_t>::max();
    REQUIRE(s.world.set_dynasty_faith(row));
    s.execute({kHouse, cmd::DonateToChurch{kHouse, 10'000}});
    CHECK(s.world.dynasty_faith(kHouse).month_gain_x100 == row.month_gain_x100);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == row.favor_x100);
    CHECK(s.donation_line() == -10'000);
}

TEST_CASE("religion favor: rejected donations preserve the treasury and the Church state") {
    Scene s(30, economy::kMaxTreasuryKop);
    const Command gift{kHouse, cmd::DonateToChurch{kHouse, 10'000}};
    const Command council{kHouse, cmd::DonateToChurch{kHouse, 10'000, kCouncil}};
    const Command oversized{kHouse, cmd::DonateToChurch{kHouse, economy::kMaxPostingKop + 1}};
    const auto initial = s.world.compute_hash();
    s.reject({kCrown, cmd::DonateToChurch{kHouse, 10'000}}, rel::Denial::NotAuthorized);
    s.reject({kHouse, cmd::DonateToChurch{kHouse, 999}}, rel::Denial::DonationTooSmall);
    s.reject({kHouse, cmd::DonateToChurch{kHouse, 10'000, 2}}, rel::Denial::BadValue);
    s.reject({kHouse, cmd::DonateToChurch{kHouse, std::numeric_limits<std::int64_t>::max()}},
             rel::Denial::BadValue);
    s.reject(oversized, rel::Denial::BadValue);
    const std::array commands{oversized, council};
    CHECK(process_commands(s.world, commands, CommandSource::External, s.log, s.content()).rejected == 2);
    s.reject(council, rel::Denial::NoCouncil);
    CHECK(s.world.compute_hash() == initial);

    s.open_council(rel::HeadForm::Synod);
    auto church = s.world.religion().church;
    church.wealth_kop = std::numeric_limits<std::int64_t>::max() - 9'999;
    REQUIRE(s.world.set_church_state(church));
    s.reject(gift, rel::Denial::BadValue);
    church.wealth_kop = 0;
    church.council_support_x100 = std::numeric_limits<std::int32_t>::max() - 999;
    REQUIRE(s.world.set_church_state(church));
    s.reject(council, rel::Denial::BadValue);
    CHECK(s.donation_line() == 0);
    CHECK(s.world.treasury(kPayer) == economy::kMaxTreasuryKop);
    CHECK(s.world.religion().log.empty());
}

TEST_CASE("religion favor: donations require an installed economy and sufficient funds") {
    const Command gift{kHouse, cmd::DonateToChurch{kHouse, 10'000}};
    const Scene unfunded(30, 9'999);
    unfunded.reject(gift, rel::Denial::NoMoney);
    const Scene no_economy(30, 0, false);
    no_economy.reject(gift, rel::Denial::NoMoney);
}

TEST_CASE("religion favor: only patriarchal Council donations cost imperial favor") {
    Scene s;
    auto form = rel::HeadForm::Patriarch;
    SUBCASE("patriarch") {
        form = rel::HeadForm::Patriarch;
    }
    SUBCASE("synod") {
        form = rel::HeadForm::Synod;
    }
    s.open_council(form);
    const Command gift{kHouse, cmd::DonateToChurch{kHouse, 10'000, kCouncil}};
    const auto imperial_favor = s.world.court_favor_x100(kHouse);
    s.execute(gift);

    CHECK(s.world.religion().church.wealth_kop == 10'000);
    CHECK(s.world.religion().church.council_support_x100 == 1000);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 5400);
    CHECK(s.world.dynasty_faith(kHouse).council_donated == 1);
    CHECK(s.donation_line() == -10'000);
    if (form == rel::HeadForm::Patriarch) {
        CHECK(s.world.court_favor_x100(kHouse) == imperial_favor - 200);
        REQUIRE(s.log.entries().size() == 2);
        CHECK(std::holds_alternative<cmd::AdjustFavor>(s.log.entries().back().command.payload));
        CHECK(s.log.entries().back().source == CommandSource::Internal);
    } else {
        CHECK(s.world.court_favor_x100(kHouse) == imperial_favor);
        CHECK(s.log.entries().size() == 1);
    }

    s.advance_to(kStart + 30);
    s.reject(gift, rel::Denial::NoCouncil);
    const auto before = s.world.compute_hash();
    const std::array commands{gift};
    CHECK(process_commands(s.world, commands, CommandSource::External, s.log, s.content()).rejected == 1);
    CHECK(s.world.compute_hash() == before);
}

TEST_CASE("religion favor: monthly drift uses head piety and the dynasty's calendar slot") {
    Scene s;
    auto row = s.world.dynasty_faith(kHouse);
    row.favor_x100 = 6000;
    REQUIRE(s.world.set_dynasty_faith(row));
    s.world.set_character_piety(s.world.dynasties().head[kHouse.index()], pat::core::Fixed32::from_int(70));

    const auto details = rel::favor_breakdown(s.world, s.religion, kHouse);
    CHECK(details.root().code == 21000);
    CHECK(details.total() == -20);
    CHECK(details.is_consistent());
    CHECK(term_value(details, 21001) == -100);
    CHECK(term_value(details, 21002) == 80);
    CHECK(term_value(details, 21003) == 0);
    CHECK(term_value(details, 21004) == 0);
    CHECK(term_value(details, 21005) == 0);

    rel::tick_favor(s.world, s.religion);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 6000);
    s.advance_to(kStart + 1);
    rel::tick_favor(s.world, s.religion);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 5980);
    s.advance_to(kStart + 2);
    rel::tick_favor(s.world, s.religion);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 5980);
    CHECK(s.world.religion().log.empty());
}

TEST_CASE("religion favor: a stance change takes precedence over drift on the same day") {
    Scene s;
    s.advance_to(kStart + 1);
    auto row = s.world.dynasty_faith(kHouse);
    row.favor_x100 = 6000;
    SUBCASE("transition starts") {
        row.pending_target = static_cast<std::uint8_t>(rel::FaithStance::Schism);
        row.pending_since = s.world.today();
        row.pending_due = s.world.today() + 180;
    }
    SUBCASE("stance changes") {
        row.since = s.world.today();
    }
    REQUIRE(s.world.set_dynasty_faith(row));
    CHECK(rel::favor_breakdown(s.world, s.religion, kHouse).total() == 0);
    rel::tick_favor(s.world, s.religion);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 6000);
    s.advance_to(kFebruary + 1);
    rel::tick_favor(s.world, s.religion);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 5900);
}

TEST_CASE("religion favor: internal deltas clamp and record each strict threshold crossing once") {
    Scene s;
    const Command adjustment{{}, cmd::AdjustChurchFavor{kHouse, 2000, kScenario}};
    const std::array commands{adjustment};
    CHECK(process_commands(s.world, commands, CommandSource::External, s.log, s.content()).rejected == 1);
    s.reject({kHouse, cmd::AdjustChurchFavor{kHouse, 2000, kScenario}}, rel::Denial::NotAuthorized);
    s.reject({{}, cmd::AdjustChurchFavor{kHouse, 2000, 0}}, rel::Denial::BadValue);

    s.execute(adjustment, CommandSource::Internal);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 7000);
    CHECK(s.world.religion().log.empty());
    s.execute({{}, cmd::AdjustChurchFavor{kHouse, 1, kScenario}}, CommandSource::Internal);
    constexpr auto kHigh = std::numeric_limits<std::int32_t>::max();
    constexpr auto kLow = std::numeric_limits<std::int32_t>::min();
    s.execute({{}, cmd::AdjustChurchFavor{kHouse, kHigh, kScenario}}, CommandSource::Internal);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 10'000);
    s.execute({{}, cmd::AdjustChurchFavor{kHouse, kLow, kScenario}}, CommandSource::Internal);
    s.execute({{}, cmd::AdjustChurchFavor{kHouse, kLow, kScenario}}, CommandSource::Internal);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 0);
    const auto& log = s.world.religion().log;
    REQUIRE(log.size() == 2);
    CHECK(log[0].kind == rel::LogKind::FavorBand);
    CHECK(log[0].a == 7001);
    CHECK(log[0].b == 7000);
    CHECK(log[1].kind == rel::LogKind::FavorBand);
    CHECK(log[1].a == 0);
    CHECK(log[1].b == 10'000);

    auto row = s.world.dynasty_faith(kHouse);
    row.stance = rel::FaithStance::Schism;
    row.faith = s.religion.stance_costs[0].faith;
    REQUIRE(s.world.set_dynasty_faith(row));
    const auto details = rel::favor_breakdown(s.world, s.religion, kHouse, 4000);
    CHECK(details.total() == 3000);
    CHECK(term_value(details, 21005) == -1000);
    s.execute({{}, cmd::AdjustChurchFavor{kHouse, kHigh, kScenario}}, CommandSource::Internal);
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 3000);
    s.execute({kHouse, cmd::DonateToChurch{kHouse, 10'000}});
    CHECK(s.world.dynasty_faith(kHouse).favor_x100 == 3000);
    CHECK(s.donation_line() == -10'000);
    pat::test::require_valid(s.world);
}

TEST_CASE("religion blessing: claimant favour and church authority use the installed head multiplier") {
    Scene s;
    auto faith = s.world.dynasty_faith(kHouse);
    faith.favor_x100 = 6000;
    REQUIRE(s.world.set_dynasty_faith(faith));
    auto church = s.world.religion().church;
    church.authority_x100 = 6000;

    constexpr std::int64_t scale = pat::core::Fixed32::one_raw;
    struct Example {
        rel::HeadForm form;
        std::int32_t blessing;
        std::int32_t head_delta;
    };
    constexpr std::array examples{Example{rel::HeadForm::Locum, 25, -11},
                                  Example{rel::HeadForm::Patriarch, 36, 0},
                                  Example{rel::HeadForm::Synod, 30, -6}};
    for (const auto& example : examples) {
        CAPTURE(example.form);
        church.head_form = example.form;
        REQUIRE(s.world.set_church_state(church));
        const auto hash = s.world.compute_hash();
        economy::Breakdown details;
        CHECK(rel::church_blessing(s.world, s.religion, kHouse) == example.blessing);
        CHECK(rel::church_blessing(s.world, s.religion, kHouse, &details) == example.blessing);
        CHECK(details.root().code == 21600);
        CHECK(details.root().unit == economy::Unit::Points);
        CHECK(details.total() == example.blessing * scale);
        CHECK(term_value(details, 21601) == 60 * scale);
        CHECK(term_value(details, 21602) == -24 * scale);
        CHECK(term_value(details, 21603) == example.head_delta * scale);
        CHECK(term_value(details, 21604) == 0);
        CHECK(details.is_consistent());
        CHECK(s.world.compute_hash() == hash);
    }
}

TEST_CASE("religion blessing: fractional points survive until after the configured multiplier") {
    Scene s;
    s.religion.heads[0].blessing_pm = 703;
    auto faith = s.world.dynasty_faith(kHouse);
    faith.favor_x100 = 8099;
    REQUIRE(s.world.set_dynasty_faith(faith));
    auto church = s.world.religion().church;
    church.head_form = rel::HeadForm::Locum;
    church.authority_x100 = 8099;
    REQUIRE(s.world.set_church_state(church));

    // 80.99 * 80.99 / 100 * 0.703 is over 46. Rounding the intermediate to 65 loses a point.
    economy::Breakdown details;
    CHECK(rel::church_blessing(s.world, s.religion, kHouse, &details) == 46);
    CHECK(details.total() == 46 * pat::core::Fixed32::one_raw);
    CHECK(details.is_consistent());
}

TEST_CASE("religion blessing: Schism suppresses the computed points and absent state gives zero") {
    Scene s;
    auto faith = s.world.dynasty_faith(kHouse);
    faith.stance = rel::FaithStance::Schism;
    faith.faith = s.religion.stance_costs[0].faith;
    faith.favor_x100 = 3000;
    REQUIRE(s.world.set_dynasty_faith(faith));
    auto church = s.world.religion().church;
    church.head_form = rel::HeadForm::Patriarch;
    church.authority_x100 = 6000;
    REQUIRE(s.world.set_church_state(church));

    economy::Breakdown details;
    CHECK(rel::church_blessing(s.world, s.religion, kHouse, &details) == 0);
    CHECK(details.total() == 0);
    CHECK(term_value(details, 21604) == -18 * pat::core::Fixed32::one_raw);
    CHECK(details.is_consistent());

    const auto empty_house = s.world.create_dynasty({});
    REQUIRE(empty_house.valid());
    CHECK(rel::church_blessing(s.world, s.religion, empty_house) == 0);
    CHECK(rel::church_blessing(s.world, s.religion, DynastyId{}) == 0);
    const World legacy{kStart, 7};
    CHECK(rel::church_blessing(legacy, s.religion, kHouse, &details) == 0);
    CHECK(details.root().code == 21600);
    CHECK(details.root().unit == economy::Unit::Points);
    CHECK(details.total() == 0);
    CHECK(details.is_consistent());
}
