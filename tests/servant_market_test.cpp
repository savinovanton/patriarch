#include "pat/content/names_content.hpp"
#include "pat/core/bytes.hpp"
#include "pat/sim/conception.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "save_replay.hpp"

using namespace pat;
using namespace pat::sim;

namespace {

using enum court::ServantRole;
using enum cmd::ServantFireReason;

constexpr auto kStart = Date::from_ymd(1703, 5, 31);
constexpr std::uint64_t kSeed = 392;
constexpr DynastyId kCrown(0);
constexpr DynastyId kHouse(1);
constexpr DynastyId kLastHouse(2);
constexpr auto kPayer = economy::AccountRef::of(kHouse);
constexpr auto kCourtUpkeep = economy::LedgerCode::CourtUpkeep;
constexpr economy::Kopecks kFunds = 50'000;

std::shared_ptr<const ServantNames> shipped_names() {
    static const auto names = [] {
        const data::DirectorySource source(PATRIARCH_DATA_DIR);
        auto loaded = content::load_names_content(source);
        REQUIRE(loaded.has_value());
        auto pools = std::make_shared<NamePools>(std::move(loaded).value().pools);
        core::StringInterner strings;
        auto ids = intern_given_names(*pools, strings);
        return std::make_shared<const ServantNames>(ServantNames{std::move(pools), std::move(ids)});
    }();
    return names;
}

struct Scene {
    World world{kStart, kSeed};
    std::shared_ptr<CourtRules> rules = std::make_shared<CourtRules>(CourtRules::defaults());
    std::shared_ptr<const ServantNames> names = shipped_names();
    CharacterId last;

    Scene() {
        REQUIRE(world.enable_dynasty_mode());
        for (const DynastyId house : {kCrown, kHouse, kLastHouse}) {
            REQUIRE(world.create_dynasty(core::StringId(1 + house.value())) == house);
            CharacterInit character;
            character.dynasty = house;
            character.birth_date = Date::from_ymd(1670, 1, 1);
            const auto head = world.create_character(character);
            REQUIRE(world.set_dynasty_head(house, head));
            last = head;
        }
        REQUIRE(world.enable_economy(kCrown));
        REQUIRE(world.set_initial_treasury(kPayer, kFunds));
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(kLastHouse), kFunds));
    }

    Simulation simulation() const {
        Simulation sim(world);
        install_court_systems(sim, rules, {}, names);
        return sim;
    }

    CommandContent command_content() const { return {.court = rules.get(), .servant_names = names.get()}; }
};

void expect_denial(const World& world,
                   const Command& command,
                   const CommandContent& content,
                   CourtDenial code) {
    const auto checked = validate(world, command, content);
    REQUIRE_FALSE(checked.has_value());
    CHECK(checked.error().code == static_cast<std::uint16_t>(code));
}

std::vector<events::Occurrence> servant_occurrences(const events::Dispatcher& dispatcher) {
    std::vector<events::Occurrence> result;
    for (const auto& event : dispatcher.occurrences()) {
        if (event.action == events::action::kServantHired || event.action == events::action::kServantLeft) {
            result.push_back(event);
        }
    }
    return result;
}

}  // namespace

TEST_CASE("servant market: monthly draw, pure candidates, pending save and replay") {
    const Scene scene;
    Simulation sim = scene.simulation();
    ReplayRecorder recorder(kSeed, 392, kStart, 1);
    core::RngStreams expected_rng(kSeed);
    auto& market_rng = expected_rng.stream(kServantMarketStream);
    const auto first_seed = market_rng.next_u64();

    CHECK(sim.world().court().meta.market_month == -1);
    REQUIRE(sim.submit({kHouse, cmd::HireServant{Steward, 0}}));
    CHECK(sim.tick().external_commands.rejected == 1);  // first seed is queued at the end of day 1
    recorder.after_tick(sim);
    REQUIRE(sim.pending_internal().size() == 1);
    const auto month = court_month(sim.world().today());
    CHECK(sim.pending_internal().front() == Command{{}, cmd::SetServantMarket{month, first_seed}});
    CHECK(sim.world().rng().save() == expected_rng.save());

    auto loaded = deserialize_save(serialize_save(sim.world(), sim.pending_internal()));
    REQUIRE(loaded.has_value());
    Simulation resumed = scene.simulation();
    resumed.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
    const auto hire = Command{kHouse, cmd::HireServant{Steward, 1}};
    REQUIRE(sim.submit(hire));
    CHECK(sim.tick().external_commands.applied == 1);
    CHECK(test::replay_saved_day(resumed, sim.command_log()) == 1);
    recorder.after_tick(sim);
    CHECK(sim.world().court().meta.market_seed == first_seed);
    CHECK(sim.world().court().meta.market_month == month);
    CHECK(sim.world().compute_hash() == resumed.world().compute_hash());

    const auto& definition = *scene.rules->find_servant_role(1);
    const auto& market = sim.world().court().meta;
    const auto candidate = market_candidate(market, kHouse, definition, 1, *scene.names);
    REQUIRE(candidate.has_value());
    CHECK(candidate == market_candidate(market, kHouse, definition, 1, *scene.names));
    CHECK(candidate != market_candidate(market, kLastHouse, definition, 1, *scene.names));
    CHECK(candidate != market_candidate(market, kHouse, definition, 2, *scene.names));
    CHECK(candidate->name.valid());
    CHECK(candidate->portrait != 0);
    CHECK(candidate->sex == Sex::Male);
    CHECK(candidate->birth_year >= 1654);
    CHECK(candidate->birth_year <= 1683);
    CHECK(candidate->loyalty >= 40);
    CHECK(candidate->loyalty <= 80);
    CHECK(candidate->skill >= definition.skill_min);
    CHECK(candidate->skill <= definition.skill_max);
    CHECK(sim.world().rng().save() == expected_rng.save());

    const int days_until_pulse = Date::from_ymd(1703, 7, 1) - sim.world().today();
    for (int day = 0; day < days_until_pulse; ++day) {
        (void)sim.tick();
        recorder.after_tick(sim);
    }
    REQUIRE(sim.pending_internal().size() == 1);
    const auto second_seed = market_rng.next_u64();
    CHECK(sim.pending_internal().front() == Command{{}, cmd::SetServantMarket{month + 1, second_seed}});
    CHECK(sim.world().rng().save() == expected_rng.save());
    (void)sim.tick();
    recorder.after_tick(sim);
    CHECK(sim.world().court().meta.market_month == month + 1);
    CHECK(candidate != market_candidate(sim.world().court().meta, kHouse, definition, 1, *scene.names));
    CHECK(sim.world().rng().save() == expected_rng.save());

    const auto recorded = recorder.finish(sim);
    REQUIRE(recorded.commands.size() == 1);
    CHECK(recorded.commands.front().command == hire);
    const auto replay = deserialize_replay(serialize_replay(recorded));
    REQUIRE(replay.has_value());
    Simulation repeated = scene.simulation();
    CHECK(play_replay(repeated, replay.value()).ok);
    CHECK(sim.world().compute_hash() == repeated.world().compute_hash());
    CHECK(sim.world().court() == repeated.world().court());
}

TEST_CASE("servant market: hires share capacity, preview and ledger rules") {
    Scene scene;
    const auto month = court_month(scene.world.today());
    REQUIRE(scene.world.set_court_market(month, 70));
    const auto content = scene.command_content();
    const auto hire = [](court::ServantRole role, std::uint8_t index = 0) {
        return Command{kHouse, cmd::HireServant{role, index}};
    };
    expect_denial(scene.world, hire(static_cast<court::ServantRole>(5)), content, CourtDenial::NoSuchRole);
    expect_denial(scene.world, hire(Steward, 3), content, CourtDenial::MarketIndexInvalid);
    expect_denial(scene.world, {kCrown, cmd::HireServant{Steward, 0}}, content, CourtDenial::CannotAfford);
    const auto stale = validate(scene.world, {{}, cmd::SetServantMarket{month - 1, 99}}, content);
    REQUIRE_FALSE(stale.has_value());
    CHECK(stale.error().reason == Rejection::InvalidArgument);

    economy::Kopecks cost = 0;
    for (const auto role : {Steward, Spy, Secretary, Guard}) {
        const auto check = check_hire(scene.world, *scene.rules, scene.names.get(), kHouse, role, 0);
        REQUIRE(check.denials.empty());
        const auto& preview = check.candidate;
        REQUIRE(preview.has_value());
        REQUIRE(validate(scene.world, hire(role), content).has_value());
        apply(scene.world, hire(role), content);
        expect_denial(scene.world, hire(role), content, CourtDenial::RoleOccupied);
        const auto& table = scene.world.court().servants;
        const auto row = table.row(table.size() - 1);
        CHECK(row.dynasty == kHouse);
        CHECK(row.role == role);
        CHECK(row.name == preview->name);
        CHECK(row.wage_kop == preview->wage_kop);
        CHECK(row.portrait == preview->portrait);
        CHECK(row.hired_month == month);
        CHECK(row.arrears == 0);
        CHECK(row.loyalty == preview->loyalty);
        CHECK(row.skill == preview->skill);
        CHECK(row.birth_year == preview->birth_year);
        CHECK(preview->fee_kop == preview->wage_kop * 2);
        cost += preview->fee_kop;
    }
    const auto account = scene.world.resolve_account(kPayer);
    REQUIRE(account.has_value());
    CHECK(scene.world.economy().accounts.open_line(*account, kCourtUpkeep) == -cost);
    CHECK(scene.world.treasury(kPayer) == kFunds - cost);
    CHECK(check_court_invariants(scene.world, *scene.rules).empty());

    const auto spy = scene.world.court_servants_of(kHouse, Spy).front();
    const auto fire = Command{kHouse, cmd::FireServant{spy}};
    expect_denial(scene.world, {kLastHouse, cmd::FireServant{spy}}, content, CourtDenial::NotYourServant);
    expect_denial(scene.world, {kHouse, cmd::FireServant{spy, Retired}}, content, CourtDenial::InternalOnly);
    REQUIRE(validate(scene.world, fire, content).has_value());
    apply(scene.world, fire, content);
    CHECK_FALSE(scene.world.find_court_servant(spy).has_value());
    CHECK(scene.world.economy().accounts.open_line(*account, kCourtUpkeep) == -cost);
    CHECK(scene.world.treasury(kPayer) == kFunds - cost);

    scene.rules->servants[1].slots = 2;
    for (std::uint8_t index = 0; index < 2; ++index) {
        REQUIRE(validate(scene.world, hire(Spy, index), content).has_value());
        apply(scene.world, hire(Spy, index), content);
    }
    const auto spies = scene.world.court_servants_of(kHouse, Spy);
    REQUIRE(spies.size() == 2);
    CHECK(spies.front() > spy);
    expect_denial(scene.world, hire(Spy, 2), content, CourtDenial::RoleOccupied);
}

TEST_CASE("servant market: compact table enforces the world limit") {
    Scene scene;
    REQUIRE(scene.world.set_court_market(court_month(kStart), 77));
    court::Servant row;
    row.dynasty = kLastHouse;
    row.role = Guard;
    for (std::size_t n = 0; n < court::kMaxServants; ++n) {
        REQUIRE(scene.world.add_court_servant(row).has_value());
    }
    CHECK(scene.world.court().servants.size() == court::kMaxServants);
    CHECK_FALSE(scene.world.add_court_servant(row).has_value());
    expect_denial(scene.world,
                  {kHouse, cmd::HireServant{Guard, 0}},
                  scene.command_content(),
                  CourtDenial::WorldServantCap);
}

TEST_CASE("servant market: fire metadata survives same-tick hire, retirement and extinction") {
    Scene scene;
    REQUIRE(scene.world.set_court_market(court_month(kStart), 77));
    court::Servant old_row;
    old_row.dynasty = kHouse;
    old_row.role = Secretary;
    old_row.birth_year = 1637;
    const auto old = scene.world.add_court_servant(old_row);
    REQUIRE(old.has_value());
    old_row.dynasty = kLastHouse;
    old_row.birth_year = 1670;
    const auto orphaned = scene.world.add_court_servant(old_row);
    REQUIRE(orphaned.has_value());

    auto sim = scene.simulation();
    const auto catalog = events::Catalog::engine();
    for (const char* name : {"on_servant_hired", "on_servant_left"}) {
        const auto* entry = catalog.find_on_action(name);
        REQUIRE(entry != nullptr);
        CHECK_FALSE(entry->reserved);
        CHECK_FALSE(entry->dormant);
    }
    auto dispatcher = install_event_systems(sim, std::make_shared<events::EventSet>(), catalog);
    const auto id = sim.world().court().meta.next_servant_id;
    REQUIRE(sim.submit({{}, cmd::SetServantMarket{court_month(kStart), 555}}));
    REQUIRE(sim.submit({{}, cmd::FireServant{*old, Retired}}));
    REQUIRE(sim.submit({kHouse, cmd::HireServant{Spy, 0}}));
    REQUIRE(sim.submit({kHouse, cmd::FireServant{id}}));
    REQUIRE(sim.submit({{}, cmd::Die{scene.last, CauseOfDeath::Illness}}));
    const auto& tick = sim.tick();
    CHECK(tick.external_commands.applied == 3);
    CHECK(tick.external_commands.rejected == 2);
    CHECK(tick.internal_commands.applied == 2);
    CHECK(sim.world().court().servants.empty());
    CHECK(sim.world().court().meta.market_seed == 77);  // the spoofed refresh could not change it

    const auto occurrences = servant_occurrences(*dispatcher);
    REQUIRE(occurrences.size() == 4);
    CHECK(occurrences[0].action == events::action::kServantHired);
    CHECK(occurrences[0].param == static_cast<int>(Spy));
    CHECK(occurrences[1].action == events::action::kServantLeft);
    CHECK(occurrences[1].param == static_cast<int>(Spy) + 256 * static_cast<int>(Dismissed));
    CHECK(occurrences[2].param == static_cast<int>(Secretary) + 256 * static_cast<int>(Retired));
    CHECK(occurrences[3].param == static_cast<int>(Secretary) + 256 * static_cast<int>(DynastyExtinct));
    CHECK(occurrences[1].roots[0] == events::Scope::make(events::ScopeKind::Dynasty, kHouse.value()));
    CHECK(occurrences[3].roots[0] == events::Scope::make(events::ScopeKind::Dynasty, kLastHouse.value()));
    const auto chronicle = sim.world().chronicle(kHouse);
    REQUIRE(chronicle.size() >= 3);
    CHECK(court_chronicle_key(static_cast<std::uint16_t>(chronicle[chronicle.size() - 3].param)) ==
          "chronicle.court.servant_hired");
    CHECK(court_chronicle_key(static_cast<std::uint16_t>(chronicle.back().param)) ==
          "chronicle.court.servant_left");
}

TEST_CASE("servant market: command tags and payloads round-trip") {
    const std::array commands{
        Command{kHouse, cmd::HireServant{Spy, 2}},
        Command{{}, cmd::FireServant{7, Quit}},
        Command{{}, cmd::SetServantMarket{1200, 0x1234ABCDEFULL}},
    };
    constexpr std::array<std::uint8_t, 3> tags{134, 135, 142};
    for (std::size_t i = 0; i < commands.size(); ++i) {
        core::ByteWriter out;
        write_command(out, commands[i]);
        REQUIRE(out.data().size() >= 2);
        CHECK(out.data()[0] == tags[i]);
        CHECK(out.data()[1] == 1);
        core::ByteReader bytes(out.data());
        Command decoded;
        REQUIRE(read_command(bytes, decoded));
        CHECK(decoded == commands[i]);
    }
}
