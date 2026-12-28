#include "pat/sim/command_log.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/payroll.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/events/court.hpp"

#include <doctest/doctest.h>

#include <array>
#include <limits>

#include "economy_fixture.hpp"
#include "ui_loc_fixture.hpp"

namespace {
using namespace pat;
constexpr auto kMay = sim::Date::from_ymd(1703, 5, 31);
constexpr auto kJune = sim::Date::from_ymd(1703, 6, 1);
constexpr sim::DynastyId kHouse{1};
constexpr auto kAccount = sim::economy::AccountRef::of(kHouse);

struct LoyaltyScene {
    sim::World world{kMay, 393};
    sim::CourtRules rules = sim::CourtRules::defaults();
    explicit LoyaltyScene(std::int64_t funds) {
        REQUIRE(world.enable_dynasty_mode());
        for (std::uint32_t i = 0; i < 2; ++i) {
            const auto house = world.create_dynasty(core::StringId(i + 1));
            sim::CharacterInit init;
            init.dynasty = house;
            init.birth_date = sim::Date::from_ymd(1663, 1, 1);
            const auto head = world.create_character(init);
            REQUIRE(world.set_dynasty_head(house, head));
        }
        REQUIRE(world.enable_economy());
        REQUIRE(world.set_initial_treasury(kAccount, funds));
    }
    sim::court::ServantId add(std::uint8_t loyalty,
                              bool hired_now = false,
                              std::uint16_t birth = 1670,
                              sim::court::ServantRole role = sim::court::ServantRole::Spy) {
        const auto id = world.add_court_servant(
            {.dynasty = kHouse,
             .name = core::StringId(3),
             .birth_year = birth,
             .hired_month = static_cast<std::uint16_t>(sim::court_month(kMay) - (hired_now ? 0 : 1)),
             .role = role,
             .skill = 10,
             .loyalty = loyalty,
             .wage_kop = 500});
        REQUIRE(id);
        return *id;
    }
};
}  // namespace

TEST_CASE("servant loyalty: baseline pull rounds toward zero before paid or late adjustment") {
    const auto rules = sim::CourtRules::defaults();
    struct Case {
        std::uint8_t before;
        int paid;
        int late;
    };
    for (const auto sample : {Case{0, 7, 0},
                              Case{1, 7, 0},
                              Case{50, 52, 43},
                              Case{51, 52, 43},
                              Case{59, 60, 51},
                              Case{60, 61, 52},
                              Case{69, 70, 61},
                              Case{70, 70, 61},
                              Case{99, 97, 88},
                              Case{100, 97, 88}}) {
        sim::court::Servant servant;
        servant.loyalty = sample.before;
        for (const bool late : {false, true}) {
            const auto change = sim::court::servant_loyalty_change(rules, servant, late);
            CHECK(change.total() / core::Fixed32::one_raw ==
                  (late ? sample.late : sample.paid) - sample.before);
            CHECK(change.is_consistent());
            CHECK(change.find(14401) != sim::economy::kNoNode);
            CHECK(change.find(late ? 14403 : 14402) != sim::economy::kNoNode);
        }
    }
}

TEST_CASE("servant loyalty: clamp is an explained correction and all terms resolve") {
    auto rules = sim::CourtRules::defaults();
    sim::court::Servant servant;
    auto change = sim::court::servant_loyalty_change(rules, servant, true);
    REQUIRE(change.find(14405) != sim::economy::kNoNode);
    CHECK(change.node(change.find(14405)).value == core::Fixed32::from_int(2).raw());
    CHECK(change.total() == 0);
    servant.loyalty = 100;
    rules.balance.paid_bonus = 100;
    change = sim::court::servant_loyalty_change(rules, servant, false);
    CHECK(change.total() == 0);
    REQUIRE(change.find(14405) != sim::economy::kNoNode);
    CHECK(change.node(change.find(14405)).value == core::Fixed32::from_int(-96).raw());
    CHECK(change.is_consistent());
    for (const auto code : {14400, 14401, 14402, 14403, 14404, 14405})
        CHECK(test::ui_localizer().resolves(sim::court_term_key(static_cast<std::uint16_t>(code))));
}

TEST_CASE("servant loyalty: settlement agrees with preview, skips hire month and runs once") {
    for (const bool late : {false, true}) {
        LoyaltyScene scene(late ? 0 : 500);
        const auto veteran = scene.add(20);
        const auto newly_hired = scene.add(20, true);
        const auto before = scene.world.find_court_servant(veteran);
        REQUIRE(before);
        const auto preview = sim::court::servant_loyalty_change(scene.rules, *before, late);
        const auto first =
            sim::economy::settle_month(scene.world, test::default_rules(), {}, kJune, &scene.rules);
        REQUIRE(first.closed);
        const auto after = scene.world.find_court_servant(veteran);
        REQUIRE(after);
        CHECK(after->loyalty == before->loyalty + preview.total() / core::Fixed32::one_raw);
        CHECK(after->arrears == (late ? 1 : 0));
        REQUIRE(scene.world.find_court_servant(newly_hired));
        CHECK(scene.world.find_court_servant(newly_hired)->loyalty == 20);
        CHECK(scene.world.find_court_servant(newly_hired)->arrears == 0);
        const auto repeat =
            sim::economy::settle_month(scene.world, test::default_rules(), {}, kJune, &scene.rules);
        CHECK_FALSE(repeat.closed);
        CHECK(scene.world.find_court_servant(veteran) == after);
    }
}

TEST_CASE("servant loyalty: existing retirement remains after the configured age") {
    LoyaltyScene scene(0);
    const auto at_age = scene.add(60, false, 1638);
    const auto older = scene.add(60, false, 1637);
    const auto releases = sim::due_servant_releases(scene.world, scene.rules);
    REQUIRE(releases.size() == 1);
    const auto* release = std::get_if<sim::cmd::FireServant>(&releases[0].payload);
    REQUIRE(release);
    CHECK(release->servant == older);
    CHECK(release->servant != at_age);
    CHECK(release->reason == sim::cmd::ServantFireReason::Retired);
}

TEST_CASE("servant loyalty: event command tag and signed payload round trip") {
    CHECK(static_cast<std::uint16_t>(sim::CommandType::AdjustServantLoyalty) == 138);
    for (const auto delta : {std::numeric_limits<std::int16_t>::min(),
                             std::int16_t{-15},
                             std::int16_t{0},
                             std::int16_t{15},
                             std::numeric_limits<std::int16_t>::max()}) {
        const sim::Command original{{}, sim::cmd::AdjustServantLoyalty{0x01020304, delta, 0xABCD}};
        core::ByteWriter writer;
        sim::write_command(writer, original);
        core::ByteReader reader(writer.data());
        sim::Command decoded;
        REQUIRE(sim::read_command(reader, decoded));
        CHECK(reader.at_end());
        CHECK(decoded == original);
    }
}

TEST_CASE("servant loyalty: event adjustments are internal only and require an existing servant") {
    LoyaltyScene scene(500);
    const auto id = scene.add(60);
    const sim::CommandContent content{.court = &scene.rules};
    for (const auto source : {sim::CommandSource::External, sim::CommandSource::Internal}) {
        for (const auto actor : {sim::DynastyId{}, kHouse}) {
            if (source == sim::CommandSource::Internal && !actor.valid())
                continue;
            const sim::Command command{actor, sim::cmd::AdjustServantLoyalty{id, -10, 7}};
            const auto verdict = sim::validate(scene.world, command, content, source);
            REQUIRE_FALSE(verdict);
            CHECK(verdict.error().reason == sim::Rejection::NotAuthorized);
            sim::CommandLog log;
            const auto applied = sim::process_commands(scene.world, {&command, 1}, source, log, content);
            CHECK(applied.applied == 0);
            CHECK(applied.rejected == 1);
            CHECK(scene.world.find_court_servant(id)->loyalty == 60);
        }
    }
    const sim::Command missing{{}, sim::cmd::AdjustServantLoyalty{999, 10, 7}};
    const auto verdict = sim::validate(scene.world, missing, content, sim::CommandSource::Internal);
    REQUIRE_FALSE(verdict);
    CHECK(verdict.error().reason == sim::Rejection::UnknownEntity);
}

TEST_CASE("servant loyalty: events clamp through the shared preview without wage side effects") {
    for (const auto delta : {std::numeric_limits<std::int16_t>::min(),
                             std::int16_t{-10},
                             std::int16_t{0},
                             std::int16_t{10},
                             std::numeric_limits<std::int16_t>::max()}) {
        LoyaltyScene scene(500);
        const auto id = scene.add(60);
        auto before = *scene.world.find_court_servant(id);
        before.arrears = 2;
        REQUIRE(scene.world.update_court_servant(before));
        const auto preview = sim::court::servant_loyalty_adjustment(before, delta);
        CHECK(preview.is_consistent());
        REQUIRE(preview.find(14404) != sim::economy::kNoNode);
        CHECK(preview.node(preview.find(14404)).value == std::int64_t{delta} * core::Fixed32::one_raw);
        const sim::Command command{{}, sim::cmd::AdjustServantLoyalty{id, delta, 14404}};
        const sim::CommandContent content{.court = &scene.rules};
        REQUIRE(sim::validate(scene.world, command, content, sim::CommandSource::Internal));
        sim::CommandLog log;
        const auto applied =
            sim::process_commands(scene.world, {&command, 1}, sim::CommandSource::Internal, log, content);
        CHECK(applied.applied == 1);
        CHECK(applied.rejected == 0);
        const auto after = scene.world.find_court_servant(id);
        REQUIRE(after);
        CHECK(after->loyalty == before.loyalty + preview.total() / core::Fixed32::one_raw);
        CHECK(after->loyalty <= 100);
        CHECK(after->arrears == before.arrears);
        CHECK(after->wage_kop == before.wage_kop);
        CHECK(scene.world.treasury(kAccount) == 500);
        if (delta == std::numeric_limits<std::int16_t>::min())
            CHECK(after->loyalty == 0);
        if (delta == std::numeric_limits<std::int16_t>::max())
            CHECK(after->loyalty == 100);
    }
}

TEST_CASE("servant loyalty: public event effect maps role enums to the shared servant lookup") {
    namespace ev = sim::events;
    LoyaltyScene scene(500);
    ev::EffectEnv env;
    env.triggers.world = &scene.world;
    const auto house = ev::Scope::make(ev::ScopeKind::Dynasty, kHouse.value());
    for (std::int32_t index = 0; index < 4; ++index) {
        const auto id = scene.add(60, false, 1670, static_cast<sim::court::ServantRole>(index + 1));
        std::vector<sim::Command> orders;
        REQUIRE(ev::effect_commands(env,
                                    ev::kEffAdjustServantLoyalty,
                                    house,
                                    std::array{ev::word_from_int(index), ev::word_from_int(-10)},
                                    orders) == ev::EffectStatus::Issued);
        REQUIRE(orders.size() == 1);
        CHECK_FALSE(orders[0].actor.valid());
        const auto* change = std::get_if<sim::cmd::AdjustServantLoyalty>(&orders[0].payload);
        REQUIRE(change);
        CHECK(change->servant == id);
        CHECK(change->delta == -10);
        CHECK(change->reason == 14404);
        CHECK(scene.world.find_court_servant(id)->loyalty == 60);
        REQUIRE(sim::validate(scene.world, orders[0], {.court = &scene.rules}, sim::CommandSource::Internal));
    }
}

TEST_CASE("servant loyalty: public event effect rejects absent targets and malformed arguments") {
    namespace ev = sim::events;
    LoyaltyScene scene(500);
    (void)scene.add(60);
    ev::EffectEnv env;
    env.triggers.world = &scene.world;
    const auto house = ev::Scope::make(ev::ScopeKind::Dynasty, kHouse.value());
    std::vector<sim::Command> orders;
    const std::array good{ev::word_from_int(1), ev::word_from_int(10)};
    for (const auto target : {ev::Scope{},
                              ev::Scope::make(ev::ScopeKind::Character, kHouse.value()),
                              ev::Scope::make(ev::ScopeKind::Dynasty, 999)})
        CHECK(ev::effect_commands(env, ev::kEffAdjustServantLoyalty, target, good, orders) ==
              ev::EffectStatus::BadScope);
    CHECK(ev::effect_commands(
              env, ev::kEffAdjustServantLoyalty, ev::Scope::make(ev::ScopeKind::Dynasty, 0), good, orders) ==
          ev::EffectStatus::BadArgument);
    CHECK(ev::effect_commands(env, ev::kEffAdjustServantLoyalty, house, {}, orders) ==
          ev::EffectStatus::BadArgument);
    CHECK(ev::effect_commands(
              env, ev::kEffAdjustServantLoyalty, house, std::array{ev::word_from_int(1)}, orders) ==
          ev::EffectStatus::BadArgument);
    for (const auto role : {ev::word_from_int(-1),
                            ev::word_from_int(4),
                            ev::word_from_int(0),
                            ev::word_from_fixed(core::Fixed64::from_ratio(1, 2))})
        CHECK(
            ev::effect_commands(
                env, ev::kEffAdjustServantLoyalty, house, std::array{role, ev::word_from_int(10)}, orders) ==
            ev::EffectStatus::BadArgument);
    CHECK(orders.empty());
}

TEST_CASE("servant loyalty: public event effect safely saturates extreme signed point deltas") {
    namespace ev = sim::events;
    LoyaltyScene scene(500);
    const auto id = scene.add(60);
    ev::EffectEnv env;
    env.triggers.world = &scene.world;
    const auto house = ev::Scope::make(ev::ScopeKind::Dynasty, kHouse.value());
    for (const auto amount : {std::numeric_limits<ev::Word>::min(), std::numeric_limits<ev::Word>::max()}) {
        std::vector<sim::Command> orders;
        REQUIRE(
            ev::effect_commands(
                env, ev::kEffAdjustServantLoyalty, house, std::array{ev::word_from_int(1), amount}, orders) ==
            ev::EffectStatus::Issued);
        REQUIRE(orders.size() == 1);
        const auto& change = std::get<sim::cmd::AdjustServantLoyalty>(orders[0].payload);
        CHECK(change.delta == (amount < 0 ? std::numeric_limits<std::int16_t>::min()
                                          : std::numeric_limits<std::int16_t>::max()));
        CHECK(scene.world.find_court_servant(id)->loyalty == 60);
    }
}

TEST_CASE("servant loyalty: event catalog and localized tooltip describe role and signed delta") {
    namespace ev = sim::events;
    ev::Catalog catalog;
    ev::register_court_entries(catalog);
    const auto* entry = catalog.find_code(ev::NameSpace::Effect, ev::kEffAdjustServantLoyalty);
    REQUIRE(entry);
    CHECK(entry->name == "adjust_servant_loyalty");
    CHECK(entry->from == ev::scope_bit(ev::ScopeKind::Dynasty));
    REQUIRE(entry->args.size() == 2);
    CHECK(entry->args[0].name == "role");
    CHECK(entry->args[0].enum_values == std::vector<std::string>{"steward", "spy", "secretary", "guard"});
    CHECK(entry->args[1].name == "delta");
    const auto& strings = test::ui_localizer();
    CHECK(strings.format(ev::tooltip_key(*entry),
                         {loc::Arg("role", strings.format("tooltip.event.enum.spy")),
                          loc::Arg("delta", "−10")}) == "Лояльность слуги (Шпион) −10");
    for (const auto* role : {"steward", "spy", "secretary", "guard"})
        CHECK(strings.resolves("tooltip.event.enum." + std::string(role)));
}
