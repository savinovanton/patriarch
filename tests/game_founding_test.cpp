#include "pat/core/string_interner.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/game/founding.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/religion/rules.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>

#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
using pat::core::Fixed32;

constexpr auto kStart = Date::from_ymd(1703, 1, 1);
constexpr std::uint64_t kSeed = 7;
constexpr DynastyId kCrown{0};
constexpr DynastyId kPlayable{1};
constexpr DynastyId kExtinct{2};
constexpr ProvinceId kLand{0};
constexpr ProvinceId kUnlisted{1};
constexpr ProvinceId kForeign{2};
constexpr ProvinceId kMissing{3};

std::shared_ptr<const NamePools> names() {
    auto pools = std::make_shared<NamePools>();
    pools->given_names = {
        {"ivan", Sex::Male, 1, "name.ivan", "name.ivan.son", "name.ivan.daughter"},
        {"petr", Sex::Male, 1, "name.petr", "name.petr.son", "name.petr.daughter"},
        {"anna", Sex::Female, 1, "name.anna", "", ""},
    };
    constexpr std::array stages{
        LifeStage::Child, LifeStage::Adolescent, LifeStage::Prime, LifeStage::Mature, LifeStage::Elder};
    std::uint16_t portrait = 1;
    for (const LifeStage stage : stages) {
        pools->portraits.push_back({portrait++, Sex::Male, stage});
        pools->portraits.push_back({portrait++, Sex::Female, stage});
    }
    REQUIRE(validate(*pools).has_value());
    return pools;
}

struct Fixture {
    World world{kStart, kSeed};
    std::shared_ptr<game::FoundingRules> rules = std::make_shared<game::FoundingRules>();

    explicit Fixture(bool crown_dynasty = false) {
        pat::core::StringInterner strings;
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(strings.intern("dynasty.crown")) == kCrown);
        REQUIRE(world.create_dynasty(strings.intern("dynasty.romanov")) == kPlayable);
        REQUIRE(world.create_dynasty(strings.intern("dynasty.extinct")) == kExtinct);
        for (const DynastyId dynasty : {kCrown, kPlayable}) {
            CharacterInit person;
            person.dynasty = dynasty;
            person.birth_date = Date::from_ymd(1663, 1, 1);
            REQUIRE(world.set_dynasty_head(dynasty, world.create_character(person)));
        }
        const DynastyId crown_owner = crown_dynasty ? kCrown : DynastyId{};
        REQUIRE(world.create_province(strings.intern("province.land"), crown_owner, Fixed32::from_int(10)) ==
                kLand);
        REQUIRE(world.create_province(
                    strings.intern("province.unlisted"), crown_owner, Fixed32::from_int(10)) == kUnlisted);
        REQUIRE(world.create_province(strings.intern("province.foreign"), kPlayable, Fixed32::from_int(10)) ==
                kForeign);
        REQUIRE(world.enable_economy(crown_owner));
        if (!crown_dynasty) {
            REQUIRE(world.set_province_owner_kind(kLand, economy::OwnerKind::Crown));
            REQUIRE(world.set_province_owner_kind(kUnlisted, economy::OwnerKind::Crown));
        }
        REQUIRE(world.enable_religion(religion::ReligionRules::defaults()));

        rules->scenario_key = "founding_test";
        rules->default_goal = game::Goal::Throne;
        rules->playable = {kPlayable, kExtinct};
        rules->foundable_provinces = {kLand, kForeign, kMissing};
        rules->reserved_names = {"Romanov"};
        rules->birth.names = names();
        rules->birth.given_name_ids = intern_given_names(*rules->birth.names, strings);
        rules->looks = {{}, {3, 5}};
        rules->custom_name = strings.intern("dynasty.custom");
        rules->coat_count = 2;
    }

    Simulation into_simulation(bool process_start_date = false) {
        SimulationConfig config;
        config.founding_rules = rules;
        config.process_start_date = process_start_date;
        return Simulation(std::move(world), std::move(config));
    }
};

cmd::FoundDynasty founding_request() {
    cmd::FoundDynasty request;
    request.custom = {"Novikov", "of the Novikovs", "For the house", 1, 1};
    request.founder_name = 0;
    request.father_name = 1;
    request.faith = 2;
    request.province = kLand;
    return request;
}

void check_denied(const World& world,
                  const Command& command,
                  const CommandContent& content,
                  game::GameDenial code) {
    const auto result = validate(world, command, content);
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == static_cast<std::uint16_t>(code));
}

void check_start(const World& world, const game::FoundingRules& rules, DynastyId player) {
    CHECK(game::player_dynasty(world) == player);
    CHECK(game::game_status(world) == game::GameStatus::Running);
    CHECK(world.game().setup.scenario_key == rules.scenario_key);
    CHECK(world.game().setup.start_date == world.today());
    const auto* goal = game::goal(world, game::kPrimarySlot);
    REQUIRE(goal != nullptr);
    CHECK(goal->goal == rules.default_goal);
    CHECK(goal->chosen == world.today());
}

}  // namespace

TEST_CASE("game start: only the system may select a living playable house on day zero") {
    Fixture fixture;
    auto& world = fixture.world;
    CommandContent content{.founding = fixture.rules.get()};
    const Command select{{}, cmd::SetPlayerDynasty{kPlayable}};
    const auto before = world.compute_hash();

    for (const DynastyId target : {kCrown, kExtinct, DynastyId{100}}) {
        CAPTURE(target.value());
        check_denied(world, {{}, cmd::SetPlayerDynasty{target}}, content, game::GameDenial::NotPlayable);
    }
    const auto unauthorized = validate(world, {kPlayable, select.payload}, content);
    REQUIRE_FALSE(unauthorized.has_value());
    CHECK(unauthorized.error().reason == Rejection::NotAuthorized);
    CHECK(unauthorized.error().code == static_cast<std::uint16_t>(game::GameDenial::InternalOnly));
    CHECK(world.compute_hash() == before);

    content.developer_mode = true;
    CHECK(validate(world, {{}, cmd::SetPlayerDynasty{kCrown}}, content).has_value());
    check_denied(world, {{}, cmd::SetPlayerDynasty{kExtinct}}, content, game::GameDenial::NotPlayable);
    content.developer_mode = false;

    const auto houses = world.dynasties().size();
    REQUIRE(validate(world, select, content).has_value());
    apply(world, select, content);
    check_start(world, *fixture.rules, kPlayable);
    CHECK_FALSE(game::founded_house(world));
    CHECK(world.dynasties().size() == houses);

    const auto started = world.compute_hash();
    check_denied(world, select, content, game::GameDenial::AlreadyStarted);
    check_denied(world, {{}, founding_request()}, content, game::GameDenial::AlreadyStarted);
    CHECK(world.compute_hash() == started);
    pat::test::require_valid(world);
}

TEST_CASE("game start: invalid founding requests leave the observer world intact") {
    Fixture fixture;
    auto& world = fixture.world;
    const CommandContent content{.founding = fixture.rules.get()};
    const auto before = world.compute_hash();
    const auto request = founding_request();
    REQUIRE(validate(world, {{}, request}, content).has_value());

    const auto unauthorized = validate(world, {kPlayable, request}, content);
    REQUIRE_FALSE(unauthorized.has_value());
    CHECK(unauthorized.error().reason == Rejection::NotAuthorized);
    CHECK(unauthorized.error().code == static_cast<std::uint16_t>(game::GameDenial::InternalOnly));
    const std::array commands{Command{{}, request}, Command{{}, cmd::SetPlayerDynasty{kPlayable}}};
    CommandLog log;
    const auto internal = process_commands(world, commands, CommandSource::Internal, log, content);
    CHECK(internal.applied == 0);
    CHECK(internal.rejected == commands.size());
    REQUIRE(log.entries().size() == commands.size());
    for (const auto& entry : log.entries()) {
        CHECK(entry.outcome == Rejection::NotAuthorized);
    }

    auto bad = request;
    bad.custom.surname = "rOMANOV";
    check_denied(world, {{}, bad}, content, game::GameDenial::BadText);
    bad = request;
    bad.custom.motto = "For the house!";
    check_denied(world, {{}, bad}, content, game::GameDenial::BadText);

    bad = request;
    bad.founder_name = 2;  // the pool entry exists but is a woman's name
    check_denied(world, {{}, bad}, content, game::GameDenial::BadName);
    bad = request;
    bad.father_name = 3;
    check_denied(world, {{}, bad}, content, game::GameDenial::BadName);

    for (const ProvinceId province : {kUnlisted, kForeign, kMissing}) {
        CAPTURE(province.value());
        bad = request;
        bad.province = province;
        check_denied(world, {{}, bad}, content, game::GameDenial::ProvinceNotFoundable);
    }

    bad = request;
    bad.custom.look = 2;
    CHECK_FALSE(validate(world, {{}, bad}, content).has_value());
    bad = request;
    bad.custom.coat = 2;
    CHECK_FALSE(validate(world, {{}, bad}, content).has_value());
    bad = request;
    bad.family = 2;
    CHECK_FALSE(validate(world, {{}, bad}, content).has_value());
    bad = request;
    bad.faith = 0;
    CHECK_FALSE(validate(world, {{}, bad}, content).has_value());

    CHECK(world.compute_hash() == before);
    CHECK_FALSE(game::has_game(world));
    pat::test::require_valid(world);
}

TEST_CASE("game start: a later tick cannot start an observer game") {
    Fixture fixture;
    auto sim = fixture.into_simulation();
    sim.run_days(1);
    REQUIRE(sim.submit({{}, cmd::SetPlayerDynasty{kPlayable}}));
    REQUIRE(sim.submit({{}, founding_request()}));
    const auto& tick = sim.tick();
    CHECK(tick.external_commands.applied == 0);
    CHECK(tick.external_commands.rejected == 2);
    CHECK_FALSE(game::has_game(sim.world()));
    CHECK(sim.world().dynasties().size() == 3);
    pat::test::require_valid(sim.world());
}

TEST_CASE("game start: founding creates the requested household and grants its opening estate") {
    bool with_family = true;
    SUBCASE("founder only, on land held by the crown dynasty") {
        with_family = false;
    }
    SUBCASE("founder, spouse, and children, on land held by the crown") {}

    Fixture fixture(!with_family);
    auto request = founding_request();
    request.family = with_family ? 1 : 0;
    request.faith = with_family ? 2 : 1;
    auto sim = fixture.into_simulation();
    REQUIRE(sim.submit({{}, request}));
    REQUIRE(sim.tick().external_commands.applied == 1);

    const auto& world = sim.world();
    REQUIRE(world.dynasties().size() == 4);
    const DynastyId dynasty{3};
    check_start(world, *fixture.rules, dynasty);
    CHECK(game::founded_house(world));
    REQUIRE(game::custom_texts(world) != nullptr);
    CHECK(*game::custom_texts(world) == request.custom);
    CHECK(world.dynasties().name[dynasty.index()] == fixture.rules->custom_name);
    CHECK(world.dynasties().honor[dynasty.index()] == 50);
    CHECK(world.dynasties().prestige[dynasty.index()] == Fixed32::from_int(10));
    CHECK(world.dynasties().unity[dynasty.index()] == Fixed32::from_int(70));
    CHECK(world.influence_x100(dynasty) == 1'000);
    CHECK(world.dynasty_faith(dynasty).faith == request.faith);

    REQUIRE(world.provinces_of(dynasty).size() == 1);
    CHECK(world.provinces_of(dynasty).front() == kLand);
    CHECK(world.provinces().owner[kLand.index()] == dynasty);
    CHECK(world.provinces().owner[kForeign.index()] == kPlayable);

    const auto purse = economy::AccountRef::of(dynasty);
    const auto account = world.resolve_account(purse);
    REQUIRE(account.has_value());
    CHECK(world.treasury(purse) == 42'000);
    CHECK(world.economy().accounts.opening(*account) == 42'000);
    CHECK(std::ranges::all_of(world.economy().accounts.open_lines(*account),
                              [](economy::Kopecks line) { return line == 0; }));
    CHECK(world.economy().loans.size() == 0);

    const CharacterId founder = world.dynasties().head[dynasty.index()];
    REQUIRE(world.is_alive(founder));
    const auto& people = world.characters();
    CHECK(people.dynasty[founder.index()] == dynasty);
    CHECK(people.sex[founder.index()] == Sex::Male);
    CHECK(age_years(people.birth_date[founder.index()], world.today()) == 30);
    CHECK(people.name[founder.index()] == fixture.rules->birth.given_name_ids[request.founder_name]);
    CHECK(people.traits[founder.index()] == fixture.rules->looks[request.custom.look]);
    const auto members = world.members_of(dynasty);
    REQUIRE(members.size() == (with_family ? 4U : 1U));
    for (const CharacterId member : members) {
        CHECK(world.court_offices_of(member).empty());
        CHECK(people.name[member.index()].valid());
    }

    const CharacterId wife = people.spouse[founder.index()];
    const auto children = kin::children_of(world, founder);
    if (with_family) {
        REQUIRE(world.is_alive(wife));
        CHECK(people.dynasty[wife.index()] == dynasty);
        CHECK(people.sex[wife.index()] == Sex::Female);
        CHECK(people.spouse[wife.index()] == founder);
        REQUIRE(world.family().marriages.size() == 1);
        CHECK(world.family().marriages.front().groom == founder);
        CHECK(world.family().marriages.front().bride == wife);
        CHECK(age_years(people.birth_date[wife.index()], world.today()) == 24);
        CHECK(people.name[wife.index()] == fixture.rules->birth.given_name_ids[2]);
        REQUIRE(children.size() == 2);
        CHECK(kin::children_of(world, wife) == children);
        CHECK(age_years(people.birth_date[children[0].index()], world.today()) == 6);
        CHECK(age_years(people.birth_date[children[1].index()], world.today()) == 3);
        for (const CharacterId child : children) {
            CHECK(people.dynasty[child.index()] == dynasty);
            CHECK(people.father[child.index()] == founder);
            CHECK(people.mother[child.index()] == wife);
        }
    } else {
        CHECK_FALSE(wife.valid());
        CHECK(children.empty());
    }
    pat::test::require_valid(world);
}

TEST_CASE("game start: replay recreates the opening commands on the scheduled first tick") {
    bool process_start_date = false;
    SUBCASE("legacy sessions advance before their first tick") {}
    SUBCASE("campaign sessions process the scenario start date") {
        process_start_date = true;
    }
    const Date first_date = process_start_date ? kStart : kStart + 1;

    Fixture live_fixture;
    auto live = live_fixture.into_simulation(process_start_date);
    ReplayRecorder recorder(kSeed, 1, kStart, 1);
    CHECK(live.next_tick_date() == first_date);
    const auto projected = live.order_snapshot();
    CHECK(projected->today() == first_date);
    CHECK(projected->calendar().tick_count() == 1);
    CHECK(live.world().today() == kStart);
    CHECK(live.tick_count() == 0);

    const Command options{{}, cmd::SetAiOptions{}};
    const Command found{{}, founding_request()};
    REQUIRE(live.submit(options));
    REQUIRE(live.submit(found));
    REQUIRE(live.submit({{}, cmd::SetPlayerDynasty{kPlayable}}));
    const auto& tick = live.tick();
    CHECK(tick.tick_index == 1);
    CHECK(tick.date == first_date);
    CHECK(tick.events == events_for(first_date));
    CHECK(tick.events.new_year == process_start_date);
    CHECK(tick.events.new_quarter == process_start_date);
    CHECK(tick.events.new_month == process_start_date);
    REQUIRE(tick.external_commands.applied == 2);
    CHECK(tick.external_commands.rejected == 1);
    check_start(live.world(), *live_fixture.rules, DynastyId{3});
    for (const auto& entry : live.command_log().entries()) {
        CHECK(entry.date == first_date);
        CHECK(entry.source == CommandSource::External);
    }
    recorder.after_tick(live);

    auto loaded = deserialize_save(serialize_save(live.world(), live.pending_internal()));
    REQUIRE(loaded.has_value());
    Fixture resumed_fixture;
    auto resumed = resumed_fixture.into_simulation(process_start_date);
    resumed.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
    CHECK(resumed.world().compute_hash() == live.world().compute_hash());
    CHECK(resumed.next_tick_date() == first_date + 1);
    CHECK(resumed.tick().date == first_date + 1);
    CHECK(resumed.tick_count() == 2);
    CHECK(live.tick().date == first_date + 1);
    CHECK(resumed.world().compute_hash() == live.world().compute_hash());
    recorder.after_tick(live);

    const auto recording = recorder.finish(live);
    REQUIRE(recording.commands.size() == 2);
    CHECK(recording.commands[0].command == options);
    CHECK(recording.commands[1].command == found);
    CHECK(recording.commands[0].date == first_date);
    CHECK(recording.commands[1].date == first_date);

    const auto decoded = deserialize_replay(serialize_replay(recording));
    REQUIRE(decoded.has_value());
    Fixture replay_fixture;
    auto replay = replay_fixture.into_simulation(process_start_date);
    const auto result = play_replay(replay, decoded.value());
    CHECK(result.error.empty());
    REQUIRE(result.ok);
    CHECK(result.ticks_run == 2);
    CHECK(game::founded_house(replay.world()));
    CHECK(replay.world().dynasty_faith(game::player_dynasty(replay.world())).faith ==
          founding_request().faith);
    CHECK(replay.world().compute_hash() == live.world().compute_hash());
    pat::test::require_valid(replay.world());
}
