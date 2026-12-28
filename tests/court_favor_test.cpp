#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <utility>

#include "economy_fixture.hpp"
#include "state_sections_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using pat::core::StringId;

namespace {
constexpr DynastyId kCrown(0);
constexpr DynastyId kHouse(1);
constexpr DynastyId kOther(2);
constexpr auto kStart = Date::from_ymd(1703, 5, 31);
constexpr auto kJune = Date::from_ymd(1703, 6, 1);
constexpr court::OfficeTypeId kFavourite = 13;

struct Scene {
    World world{kStart, 394};
    std::shared_ptr<CourtRules> rules = std::make_shared<CourtRules>(CourtRules::defaults());
    CharacterId emperor;
    CharacterId head;

    explicit Scene(economy::Kopecks opening = 1'000'000) {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kCrown, kHouse, kOther}) {
            REQUIRE(world.create_dynasty(StringId(1 + house.value())) == house);
            CharacterInit init;
            init.dynasty = house;
            init.birth_date = Date::from_ymd(1670, 1, 1);
            const auto person = world.create_character(init);
            REQUIRE(person.valid());
            REQUIRE(world.set_dynasty_head(house, person));
            if (house == kCrown)
                emperor = person;
            if (house == kHouse)
                head = person;
        }
        REQUIRE(world.enable_economy(kCrown));
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(kHouse), opening));
    }

    CommandContent content() const { return {.court = rules.get()}; }
    void execute(const Command& command) {
        REQUIRE(validate(world, command, content()).has_value());
        apply(world, command, content());
    }
    void favor(std::int32_t points, std::uint8_t services = 0) {
        court::Favor row;
        row.dynasty = kHouse;
        row.favor_x100 = points;
        row.services = services;
        REQUIRE(world.set_court_favor(row));
    }
    Simulation simulation() const {
        auto sim = pat::test::economy_sim(world, pat::test::default_rules());
        install_court_systems(sim, rules);
        return sim;
    }
};
}  // namespace

TEST_CASE("court favor: imperial gifts use kopeck pricing, monthly cap and balanced ledger entries") {
    Scene s;
    CHECK(court::gift_preview(s.world, *s.rules, kHouse, 10'000).total() == 25);
    CHECK(court::gift_preview(s.world, *s.rules, kHouse, 9'999).total() == 24);
    for (int i = 0; i < 4; ++i) {
        s.execute({kHouse, cmd::GiftToEmperor{kHouse, 100'000}});
    }
    CHECK(s.world.court_favor_x100(kHouse) == 6'000);
    CHECK(court::gift_preview(s.world, *s.rules, kHouse, 10'000).total() == 0);
    s.execute({kHouse, cmd::GiftToEmperor{kHouse, 10'000}});
    CHECK(s.world.court_favor_x100(kHouse) == 6'000);
    REQUIRE(s.world.court_favor_row(kHouse) != nullptr);
    CHECK(s.world.court_favor_row(kHouse)->gift_points_x100 == 1'000);
    CHECK(s.world.treasury(economy::AccountRef::of(kHouse)) == 590'000);
    CHECK(s.world.treasury(economy::AccountRef::crown()) == 410'000);
    const auto payer = s.world.resolve_account(economy::AccountRef::of(kHouse));
    const auto crown = s.world.resolve_account(economy::AccountRef::crown());
    REQUIRE(payer.has_value());
    REQUIRE(crown.has_value());
    CHECK(s.world.economy().accounts.open_line(*payer, economy::LedgerCode::GiftsBribes) == -410'000);
    CHECK(s.world.economy().accounts.open_line(*crown, economy::LedgerCode::GrantsIn) == 410'000);
    const auto preview = court::gift_preview(s.world, *s.rules, kHouse, 10'000);
    CHECK(preview.is_consistent());
    (void)s.world.advance_day();
    CHECK(court::gift_preview(s.world, *s.rules, kHouse, 10'000).total() == 25);
    s.execute({kHouse, cmd::GiftToEmperor{kHouse, 10'000}});
    CHECK(s.world.court_favor_x100(kHouse) == 6'025);
    CHECK(s.world.court_favor_row(kHouse)->gift_points_x100 == 25);
    pat::test::require_valid(s.world);
}

TEST_CASE("court favor: gifts reject invalid amounts, foreign payers and unaffordable payments") {
    Scene s;
    for (const auto& command : {Command{kHouse, cmd::GiftToEmperor{kHouse, 0}},
                                Command{kHouse, cmd::GiftToEmperor{kHouse, -1}},
                                Command{kOther, cmd::GiftToEmperor{kHouse, 10'000}},
                                Command{kHouse, cmd::GiftToEmperor{kHouse, 1'000'001}}}) {
        const auto before = s.world.compute_hash();
        CHECK_FALSE(validate(s.world, command, s.content()).has_value());
        CHECK(s.world.compute_hash() == before);
    }
    REQUIRE(s.world.set_dynasty_head(kCrown, {}));
    CHECK_FALSE(validate(s.world, {kHouse, cmd::GiftToEmperor{kHouse, 10'000}}, s.content()).has_value());
}

TEST_CASE("court favor: a gift refund reverses both ledger lines across chunks without changing favor") {
    Scene s;
    constexpr auto crown = economy::AccountRef::crown();
    constexpr auto receiver = economy::AccountRef::of(kOther);
    constexpr auto gift = economy::kMaxPostingKop + 50;
    REQUIRE(s.world.set_initial_treasury(receiver, gift + 73));
    REQUIRE(s.world.set_court_favor({.dynasty = kOther, .favor_x100 = 4'200, .services = 2}));
    s.execute({kOther, cmd::GiftToEmperor{kOther, gift}});

    const auto favor = *s.world.court_favor_row(kOther);
    const auto house_row = *s.world.resolve_account(receiver);
    const auto crown_row = *s.world.resolve_account(crown);
    const auto& accounts = s.world.economy().accounts;
    CHECK(accounts.open_line(house_row, economy::LedgerCode::GiftsBribes) == -gift);
    CHECK(accounts.open_line(crown_row, economy::LedgerCode::GrantsIn) == gift);
    CHECK(court::refund_petition_gift(s.world, kOther, gift) == gift);
    CHECK(s.world.treasury(receiver) == gift + 73);
    CHECK(s.world.treasury(crown) == 0);
    CHECK(accounts.open_line(house_row, economy::LedgerCode::GiftsBribes) == 0);
    CHECK(accounts.open_line(crown_row, economy::LedgerCode::GrantsIn) == 0);
    CHECK(*s.world.court_favor_row(kOther) == favor);
    pat::test::require_valid(s.world);
}

TEST_CASE("court favor: a gift refund moves only what both balances and lines can accept") {
    using economy::AccountRef;
    using economy::Kopecks;
    using economy::LedgerCode;

    Scene s;
    constexpr auto crown = AccountRef::crown();
    constexpr auto receiver = AccountRef::of(kOther);
    constexpr Kopecks room = 17;
    constexpr auto max_balance = economy::kMaxTreasuryKop;
    constexpr auto max_line = economy::kMaxLedgerLineKop;

    const auto post_chunks = [&](AccountRef account, LedgerCode line, Kopecks positive, int sign) {
        for (auto remaining = positive; remaining > 0;) {
            const auto chunk = std::min(remaining, economy::kMaxPostingKop);
            REQUIRE(s.world.post_money(account, line, sign * chunk) == sign * chunk);
            remaining -= chunk;
        }
    };
    const auto leave_line_room = [&](AccountRef account, LedgerCode line, int sign) {
        REQUIRE(s.world.set_initial_treasury(account, -sign * max_balance));
        post_chunks(account, line, max_line - room, sign);
        post_chunks(account, LedgerCode::Adjustment, max_balance - room, -sign);
        CHECK(s.world.treasury(account) == 0);
    };

    SUBCASE("the receiver reaches its maximum balance") {
        REQUIRE(s.world.set_initial_treasury(receiver, max_balance - room));
    }
    SUBCASE("the crown reaches its minimum balance") {
        REQUIRE(s.world.set_initial_treasury(crown, -max_balance + room));
    }
    SUBCASE("the receiver's gifts line reaches its upper limit while its balance has room") {
        leave_line_room(receiver, LedgerCode::GiftsBribes, 1);
    }
    SUBCASE("the crown's grants line reaches its lower limit while its balance has room") {
        leave_line_room(crown, LedgerCode::GrantsIn, -1);
    }

    const auto house_row = *s.world.resolve_account(receiver);
    const auto crown_row = *s.world.resolve_account(crown);
    const auto& accounts = s.world.economy().accounts;
    const auto house_balance = s.world.treasury(receiver);
    const auto crown_balance = s.world.treasury(crown);
    const auto house_line = accounts.open_line(house_row, LedgerCode::GiftsBribes);
    const auto crown_line = accounts.open_line(crown_row, LedgerCode::GrantsIn);
    CHECK(court::refund_petition_gift(s.world, kOther, 100) == room);
    CHECK(court::refund_petition_gift(s.world, kOther, 100) == 0);
    CHECK(s.world.treasury(receiver) == house_balance + room);
    CHECK(s.world.treasury(crown) == crown_balance - room);
    CHECK(accounts.open_line(house_row, LedgerCode::GiftsBribes) == house_line + room);
    CHECK(accounts.open_line(crown_row, LedgerCode::GrantsIn) == crown_line - room);
    pat::test::require_valid(s.world);
}

TEST_CASE("court favor: a gift refund is a no-op without an economy") {
    World world{kStart, 394};
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(StringId(1));
    REQUIRE(house.valid());
    const auto before = world.compute_hash();
    CHECK(court::refund_petition_gift(world, house, 100) == 0);
    CHECK(world.compute_hash() == before);
}

TEST_CASE("court favor: internal adjustment clamps favor and services and denies player authority") {
    Scene s;
    CHECK_FALSE(validate(s.world, {kHouse, cmd::AdjustFavor{kHouse, 100, 1, 0, 0}}, s.content()).has_value());
    s.execute({{}, cmd::AdjustFavor{kHouse, 20'000, 127, 0, 0}});
    CHECK(s.world.court_favor_x100(kHouse) == 10'000);
    REQUIRE(s.world.court_favor_row(kHouse) != nullptr);
    CHECK(s.world.court_favor_row(kHouse)->services == s.rules->balance.services_max);
    s.execute({{}, cmd::AdjustFavor{kHouse, -20'000, -127, 0, 0}});
    CHECK(s.world.court_favor_x100(kHouse) == 0);
    REQUIRE(s.world.court_favor_row(kHouse) != nullptr);
    CHECK(s.world.court_favor_row(kHouse)->services == 0);
}

TEST_CASE("court favor: monthly pull and quota failure have bounded additive explanations") {
    Scene s;
    s.favor(9'000);
    const auto high = court::monthly_favor(s.world, *s.rules, kHouse);
    CHECK(high.total() == -400);
    CHECK(high.is_consistent());
    s.favor(1'000);
    const auto low = court::monthly_favor(s.world, *s.rules, kHouse);
    CHECK(low.total() == 400);
    CHECK(low.is_consistent());
    s.favor(5'000);
    REQUIRE(s.world.set_quota(kHouse, economy::QuotaKind::Money, 2'000'000, Date::from_ymd(1703, 5, 1), kJune)
                .has_value());
    (void)s.world.settle_quotas(0, kJune, true);
    // Read the settled month's result on its boundary, exactly as court.favor does.
    (void)s.world.advance_day();
    const auto shortfall = court::monthly_favor(s.world, *s.rules, kHouse);
    CHECK(shortfall.total() == -500);
    CHECK(shortfall.is_consistent());
}

TEST_CASE("court favor: sponsorship and monthly bonus require the held favourite office") {
    Scene s;
    // The marker trait alone is covered by the office command tests; favor reads the held seat.
    CHECK(court::favourite_candidate_bonus(s.world, *s.rules, kHouse) == 0);
    court::Office office;
    office.type = kFavourite;
    office.holder = s.head;
    office.appointer = kCrown;
    office.since = kStart;
    const auto id = s.world.add_court_office(office);
    REQUIRE(id.has_value());
    CHECK(court::favourite_candidate_bonus(s.world, *s.rules, kHouse) == 12);
    CHECK(court::favourite_candidate_bonus(s.world, *s.rules, kOther) == 0);
    CHECK(court::favourite_candidate_bonus(s.world, *s.rules, {}) == 0);
    CHECK(court::monthly_favor(s.world, *s.rules, kHouse).total() == 450);
    REQUIRE(s.world.remove_court_office(*id));
    CHECK(court::favourite_candidate_bonus(s.world, *s.rules, kHouse) == 0);
    CHECK(court::monthly_favor(s.world, *s.rules, kHouse).total() == 0);
}

TEST_CASE("court favor: pending monthly adjustment survives save and resumes on the next boundary") {
    Scene s;
    s.favor(7'000);
    auto continuous = s.simulation();
    (void)continuous.tick();
    CHECK(continuous.world().today() == kJune);
    CHECK(continuous.world().court_favor_x100(kHouse) == 7'000);
    const auto& pending = continuous.pending_internal();
    CHECK(std::ranges::any_of(pending, [](const auto& command) {
        return std::holds_alternative<cmd::AdjustFavor>(command.payload);
    }));
    auto loaded = deserialize_save(serialize_save(continuous.world(), pending));
    REQUIRE(loaded.has_value());
    CHECK(std::ranges::equal(loaded.value().pending_internal, pending));
    auto resumed = s.simulation();
    resumed.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
    (void)continuous.tick();
    (void)resumed.tick();
    CHECK(resumed.world().compute_hash() == continuous.world().compute_hash());
    CHECK(resumed.world().court_favor_x100(kHouse) == 6'800);

    pat::test::require_valid(resumed.world());
}

TEST_CASE("court favor: threshold hooks use actual gift crossing and ignore forged crossing metadata") {
    Scene s;
    s.favor(8'000);
    Simulation sim = s.simulation();
    const auto dispatcher =
        install_event_systems(sim, std::make_shared<events::EventSet>(), events::Catalog::engine());
    sim.restore_state(s.world, {Command{{}, cmd::AdjustFavor{kHouse, 0, 0, 0, -1}}});
    REQUIRE(sim.submit({kHouse, cmd::GiftToEmperor{kHouse, 10'000}}));
    const auto& tick = sim.tick();
    CHECK(tick.external_commands.applied == 1);
    CHECK(tick.internal_commands.applied == 1);
    const auto& occurrences = dispatcher->occurrences();
    CHECK(std::ranges::count_if(occurrences, [](const auto& event) { return event.action == 103; }) == 1);
    CHECK(sim.world().court_favor_x100(kHouse) == 8'025);
    const auto entries = sim.command_log().entries();
    REQUIRE(entries.size() >= 2);
    CHECK(entries.front().source == CommandSource::Internal);
    CHECK(entries.front().accepted());
    const auto* adjustment = std::get_if<cmd::AdjustFavor>(&entries.front().command.payload);
    REQUIRE(adjustment != nullptr);
    CHECK(adjustment->crossed == 0);
}

TEST_CASE("court favor: twelve fulfilled quota months award a service across save and resume") {
    Scene s;
    auto sim = s.simulation();
    const auto settle = [](Simulation& current, Date deadline) {
        for (int i = 0; i < 18; ++i) {
            REQUIRE(current.submit(
                {{},
                 cmd::SetQuota{kHouse, economy::QuotaKind::Money, 1, current.world().today(), deadline}}));
        }
        current.run_days(static_cast<int>(deadline - current.world().today()));
        const auto* progress = current.world().court_favor_row(kHouse);
        REQUIRE(progress != nullptr);
        (void)current.tick();
    };
    for (int i = 0; i < 11; ++i) {
        const auto month = 6 + i;
        settle(sim, Date::from_ymd(1703 + (month - 1) / 12, (month - 1) % 12 + 1, 1));
        REQUIRE(sim.world().court_favor_row(kHouse) != nullptr);
        CHECK(sim.world().court_favor_row(kHouse)->quota_met_streak == i + 1);
        CHECK(sim.world().court_favor_row(kHouse)->services == 0);
    }
    auto loaded = deserialize_save(serialize_save(sim.world(), sim.pending_internal()));
    REQUIRE(loaded.has_value());
    auto resumed = s.simulation();
    resumed.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
    settle(sim, Date::from_ymd(1704, 5, 1));
    settle(resumed, Date::from_ymd(1704, 5, 1));
    REQUIRE(resumed.world().court_favor_row(kHouse) != nullptr);
    CHECK(resumed.world().court_favor_row(kHouse)->services == 1);
    CHECK(resumed.world().compute_hash() == sim.world().compute_hash());
    pat::test::require_valid(resumed.world());
}

TEST_CASE("court favor: a failed quota dominates later success beyond the retained outcome ring") {
    Scene s;
    REQUIRE(s.world.set_quota(kHouse, economy::QuotaKind::Recruits, 1, Date::from_ymd(1703, 5, 1), kJune)
                .has_value());
    for (int i = 0; i < 18; ++i) {
        REQUIRE(s.world.set_quota(kHouse, economy::QuotaKind::Money, 1, Date::from_ymd(1703, 5, 1), kJune)
                    .has_value());
    }
    (void)s.world.settle_quotas(0, kJune, true);
    (void)s.world.advance_day();
    REQUIRE(s.world.court_favor_row(kHouse) != nullptr);
    CHECK(s.world.court_favor_row(kHouse)->quota_met_streak == 0);
    CHECK(court::monthly_favor(s.world, *s.rules, kHouse).total() == -500);
}

TEST_CASE("court favor: saved quota progress rejects unknown section versions and invalid streaks") {
    Scene s;
    REQUIRE(s.world.set_quota(kHouse, economy::QuotaKind::Money, 1, Date::from_ymd(1703, 5, 1), kJune)
                .has_value());
    (void)s.world.settle_quotas(0, kJune, true);
    const auto bytes = pat::test::state_bytes(s.world);
    auto sections = pat::test::sections_of(bytes);
    CHECK(pat::test::section(sections, 69).version == 2);
    REQUIRE(pat::test::load_state(bytes).has_value());
    pat::test::expect_rejected(
        pat::test::edit_sections(bytes, [](auto& edited) { pat::test::section(edited, 69).version = 3; }));
    pat::test::expect_rejected(pat::test::edit_sections(bytes, [](auto& edited) {
        // The last byte is the streak of the sole progress record, following its dynasty and month.
        pat::test::section(edited, 69).body.back() = court::kQuotaMonthsPerService + 1;
    }));
}

TEST_CASE("court favor: confiscation transfers exact kopecks without changing favor") {
    Scene scene{1001};
    constexpr auto house = economy::AccountRef::of(kHouse);
    constexpr auto crown = economy::AccountRef::crown();
    REQUIRE(scene.world.set_initial_treasury(crown, 0));
    const auto favor = scene.world.court_favor_x100(kHouse);
    CHECK(court::confiscate_to_crown(scene.world, kHouse, 333) == 333);
    CHECK(scene.world.treasury(house) == 668);
    CHECK(scene.world.treasury(crown) == 333);
    CHECK(scene.world.court_favor_x100(kHouse) == favor);
    CHECK(court::confiscate_to_crown(scene.world, kHouse, 1000) == 668);
    CHECK(scene.world.treasury(house) == 0);
    CHECK(scene.world.treasury(crown) == 1001);
    CHECK(court::confiscate_to_crown(scene.world, kHouse, 1000) == 0);
    pat::test::require_valid(scene.world);
}

TEST_CASE("court favor: confiscation handles large balances and invalid requests") {
    Scene scene{economy::kMaxTreasuryKop - 1};
    constexpr auto house = economy::AccountRef::of(kHouse);
    constexpr auto crown = economy::AccountRef::crown();
    REQUIRE(scene.world.set_initial_treasury(crown, 0));
    const auto expected = (economy::kMaxTreasuryKop - 1) / 1000;
    CHECK(court::confiscate_to_crown(scene.world, kHouse, 1) == expected);
    CHECK(scene.world.treasury(house) == economy::kMaxTreasuryKop - 1 - expected);
    CHECK(scene.world.treasury(crown) == expected);
    CHECK(court::confiscate_to_crown(scene.world, kCrown, 1000) == 0);
    CHECK(court::confiscate_to_crown(scene.world, DynastyId{}, 1000) == 0);
    CHECK(court::confiscate_to_crown(scene.world, kHouse, 0) == 0);
    CHECK(court::confiscate_to_crown(scene.world, kHouse, 1001) == 0);
    Scene indebted{-1};
    CHECK(court::confiscate_to_crown(indebted.world, kHouse, 1000) == 0);
    CHECK(indebted.world.treasury(house) == -1);
}