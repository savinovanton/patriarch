#include "pat/content/dynasty_scenario.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/conception.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/education.hpp"
#include "pat/sim/health.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace pat::content {
namespace {

using core::Fixed32;
using sim::CharacterId;
using sim::Date;
using sim::DynastyId;
using sim::Sex;

constexpr std::size_t kHouses = kSuccessionHouses.size();
constexpr std::size_t kAdults = 6;
constexpr std::uint32_t kFirstNameId = 100;

sim::BirthContent birth_content() {
    auto names = std::make_shared<sim::NamePools>();
    names->given_names = {
        {"ivan", Sex::Male, 1, "name.ivan", "patronymic.ivan.son", "patronymic.ivan.daughter"},
        {"petr", Sex::Male, 1, "name.petr", "patronymic.petr.son", "patronymic.petr.daughter"},
        {"andrei", Sex::Male, 1, "name.andrei", "patronymic.andrei.son", "patronymic.andrei.daughter"},
        {"anna", Sex::Female, 1, "name.anna", {}, {}},
        {"maria", Sex::Female, 1, "name.maria", {}, {}},
        {"evdokia", Sex::Female, 1, "name.evdokia", {}, {}},
    };
    for (std::size_t sex = 0; sex < 2; ++sex) {
        for (std::size_t stage = 0; stage < sim::kLifeStageCount; ++stage) {
            names->portraits.push_back({static_cast<std::uint16_t>(1 + sex * sim::kLifeStageCount + stage),
                                        static_cast<Sex>(sex),
                                        static_cast<sim::LifeStage>(stage)});
        }
    }
    sim::BirthContent content;
    for (std::size_t i = 0; i < names->given_names.size(); ++i) {
        content.given_name_ids.emplace_back(kFirstNameId + static_cast<std::uint32_t>(i));
    }
    content.names = std::move(names);
    return content;
}

void issue(sim::World& world, const sim::Command& command, const sim::CommandContent& content = {}) {
    const auto verdict = sim::validate(world, command, content);
    PAT_VERIFY(verdict.has_value(), "invalid built-in dynasty scenario command");
    if (verdict) {
        sim::apply(world, command, content);
    }
}

CharacterId create_person(sim::World& world,
                          const sim::BirthContent& content,
                          DynastyId dynasty,
                          int age,
                          Sex sex,
                          CharacterId father = {},
                          CharacterId mother = {}) {
    auto& rng = world.rng().stream("dynasty.v1.setup");
    sim::CharacterInit init;
    init.dynasty = dynasty;
    init.birth_date = Date::from_ymd(1703 - age, 1, 1);
    init.sex = sex;
    init.father = father;
    init.mother = mother;
    init.health = Fixed32::from_int(90);
    init.fertility = sim::derived_fertility(content.rules, age, init.health);
    init.loyalty_head = Fixed32::from_int(60);
    init.loyalty_emperor = Fixed32::from_int(50);
    init.piety = Fixed32::from_int(50);
    init.ambition = Fixed32::from_int(40);
    const auto name = sim::choose_given_name(*content.names, rng, sim::NamingContext(sex));
    init.name = content.given_name_ids[name];
    init.portrait = sim::choose_portrait(*content.names, rng, sex, sim::life_stage(content.rules, age));
    init.skills = sim::inherit_skills(content.rules, world.characters(), mother, father, rng);
    const CharacterId id = world.create_character(init);
    PAT_VERIFY(id.valid(), "cannot create built-in dynasty scenario person");
    return id;
}

void marry(sim::World& world, CharacterId groom, CharacterId bride, Date wedding) {
    sim::MarriageCheckOptions options;
    options.wedding_date = wedding;
    const auto denials = sim::check_marriage(world, sim::MarriageRules::defaults(), groom, bride, options);
    PAT_VERIFY(denials.empty(), "invalid built-in dynasty scenario marriage");
    if (!denials.empty()) {
        return;
    }
    issue(world, {{}, sim::cmd::Marry{groom, bride}});
}

/// Temporary E7 fixture policy, not the E8 marriage AI: first eligible pair in ascending character
/// order. Eligibility remains authoritative in MarriageCheckContext; all changes are queued commands.
/// Reservations exist only during this invocation, so save/load needs no additional state.
class MatchmakerSystem final : public sim::System {
public:
    [[nodiscard]] std::string_view name() const override { return "dynasty.v1.matchmaker"; }
    [[nodiscard]] sim::Cadence cadence() const override { return sim::Cadence::Monthly; }

    void run(sim::World& world, sim::TickContext& context) override {
        const auto& people = world.characters();
        std::vector<CharacterId> reserved;
        for (const CharacterId groom : world.living()) {
            if (people.sex[groom.index()] != Sex::Male || people.spouse[groom.index()].valid()) {
                continue;
            }
            sim::MarriageCheckContext eligibility(world, rules_, groom);
            for (const CharacterId bride : world.living()) {
                context.budget.spend(1);
                if (people.sex[bride.index()] != Sex::Female || people.spouse[bride.index()].valid() ||
                    std::ranges::find(reserved, bride) != reserved.end() ||
                    !eligibility.check(bride).empty()) {
                    continue;
                }
                sim::Command command{{}, sim::cmd::Marry{groom, bride}};
                if (sim::validate(world, command)) {
                    reserved.push_back(bride);
                    context.emit(std::move(command));
                    break;
                }
            }
        }
    }

private:
    const sim::MarriageRules rules_ = sim::MarriageRules::defaults();
};

}  // namespace

sim::World make_dynasty_scenario(std::uint64_t seed) {
    sim::World world(Date::from_ymd(1703, 1, 1), seed);
    PAT_VERIFY(world.enable_dynasty_mode(), "cannot enable built-in dynasty scenario");
    const auto content = birth_content();
    std::array<DynastyId, kHouses> houses;
    std::array<std::array<CharacterId, 2>, kHouses> founders;
    std::array<std::array<CharacterId, kAdults>, kHouses> adults;
    for (std::size_t h = 0; h < kHouses; ++h) {
        houses[h] = world.create_dynasty(core::StringId(static_cast<std::uint32_t>(h)));
        world.add_honor(houses[h], 100);
        world.set_dynasty_unity(houses[h], Fixed32::from_int(60));
        (void)world.create_province(
            core::StringId(1000 + static_cast<std::uint32_t>(h)), houses[h], Fixed32::from_int(20));
    }
    for (std::size_t h = 0; h < kHouses; ++h) {
        founders[h][0] = create_person(world, content, houses[h], 78, Sex::Male);
        founders[h][1] = create_person(world, content, houses[(h + 1) % kHouses], 73, Sex::Female);
        marry(world, founders[h][0], founders[h][1], Date::from_ymd(1655, 1, 1));
        constexpr std::array<int, kAdults> kAges = {45, 37, 34, 30, 26, 22};
        constexpr std::array<Sex, kAdults> kSexes = {
            Sex::Male, Sex::Male, Sex::Female, Sex::Female, Sex::Female, Sex::Male};
        for (std::size_t a = 0; a < kAdults; ++a) {
            // The first three adults are siblings; the other adults are unrelated local founders.
            adults[h][a] = create_person(world,
                                         content,
                                         houses[h],
                                         kAges[a],
                                         kSexes[a],
                                         a < 3 ? founders[h][0] : CharacterId{},
                                         a < 3 ? founders[h][1] : CharacterId{});
        }
        issue(world, {{}, sim::cmd::SetDynastyHead{houses[h], adults[h][0]}});
    }
    for (std::size_t h = 0; h < kHouses; ++h) {
        const auto wife = adults[(h + 1) % kHouses][3];
        const auto brothers_wife = adults[(h + 2) % kHouses][4];
        marry(world, adults[h][0], wife, Date::from_ymd(1690, 1, 1));
        marry(world, adults[h][1], brothers_wife, Date::from_ymd(1694, 1, 1));
        constexpr std::array<int, 6> kAges = {12, 8, 3, 7, 4, 1};
        constexpr std::array<Sex, 6> kSexes = {
            Sex::Male, Sex::Female, Sex::Male, Sex::Female, Sex::Male, Sex::Female};
        for (std::size_t c = 0; c < kAges.size(); ++c) {
            (void)create_person(world,
                                content,
                                houses[h],
                                kAges[c],
                                kSexes[c],
                                adults[h][c < 3 ? 0 : 1],
                                c < 3 ? wife : brothers_wife);
        }
    }
    for (const auto& couple : founders) {
        issue(world, {{}, sim::cmd::Die{couple[0], sim::CauseOfDeath::OldAge}});
        issue(world, {{}, sim::cmd::Die{couple[1], sim::CauseOfDeath::OldAge}});
    }
    return world;
}

const SuccessionHouse* succession_house(std::string_view key) {
    const auto found = std::ranges::find(kSuccessionHouses, key, &SuccessionHouse::key);
    return found == kSuccessionHouses.end() ? nullptr : &*found;
}

const SuccessionHouse* succession_house(sim::DynastyId dynasty) {
    const auto found = std::ranges::find(kSuccessionHouses, dynasty, &SuccessionHouse::dynasty);
    return found == kSuccessionHouses.end() ? nullptr : &*found;
}

namespace {

sim::World make_succession_fixture(std::uint64_t seed, DynastyId player, std::string_view scenario_key) {
    auto world = make_dynasty_scenario(seed);
    if (!succession_house(player)) {
        return world;
    }
    sim::game::Setup setup;
    setup.scenario_key = scenario_key;
    setup.start_date = world.today();
    setup.player = player;
    PAT_VERIFY(world.create_game(setup, sim::game::Goal::Survive), "cannot start succession scenario");

    world.set_dynasty_succession_law(player, sim::SuccessionLaw::Appointment);
    const auto head = world.dynasties().head[player.index()];
    issue(world, {{}, sim::cmd::PlanDeath{head, world.today() + kSuccessionDays}});
    return world;
}

sim::World make_succession_fixture_with_envoy(std::uint64_t seed, DynastyId player, std::string_view key) {
    auto world = make_succession_fixture(seed, player, key);
    if (!world.game().setup.player.valid()) {
        return world;
    }

    const auto content = birth_content();
    std::array<CharacterId, kHouses> marriageable_women;
    for (const auto& house : kSuccessionHouses) {
        marriageable_women[house.dynasty.index()] =
            create_person(world, content, house.dynasty, 21, Sex::Female);
    }

    const auto sender = kSuccessionHouses[(player.index() + 1) % kHouses].dynasty;
    const auto& people = world.characters();
    const auto rules = succession_marriage_rules(key);
    const auto members = world.members_of(sender);
    const auto groom = std::ranges::find_if(members, [&](CharacterId member) {
        return people.sex[member.index()] == Sex::Male && sim::can_seek_marriage(world, *rules, member);
    });
    PAT_VERIFY(groom != members.end(), "cannot find the opening envoy's groom");
    if (groom != members.end()) {
        issue(world,
              {sender, sim::cmd::SendMarriageEnvoy{*groom, marriageable_women[player.index()], 0}},
              {.marriage = rules.get()});
    }
    return world;
}

void seed_opening_rivalry(sim::World& world, DynastyId house) {
    const auto head = world.dynasties().head[house.index()];
    const auto siblings = sim::kin::siblings_of(world, head);
    const auto& people = world.characters();
    const auto brother = std::ranges::find_if(siblings, [&](CharacterId sibling) {
        return world.feud_pair_ok(head, sibling) && people.sex[sibling.index()] == Sex::Male &&
               sim::adulthood_date(people.birth_date[sibling.index()]) <= world.today();
    });
    PAT_VERIFY(brother != siblings.end(), "cannot find the head's brother for the opening rivalry");
    if (brother == siblings.end()) {
        return;
    }

    const auto rules = sim::RelationsRules::defaults();
    const auto pressure = Fixed32::from_int(rules.causes.heir_rivalry_dispute_cap);
    const std::array directions{std::pair{head, *brother}, std::pair{*brother, head}};
    for (const auto& [holder, target] : directions) {
        sim::relations::apply_cause(
            world, holder, target, sim::kOpinionReasonHeirRivalry, -pressure, pressure);
        const auto level =
            sim::feud_level_for(world.get_opinion(holder, target), sim::FeudLevel::None, rules);
        PAT_VERIFY(level == sim::FeudLevel::Rivalry, "opening grievance must produce rivalry");
        PAT_VERIFY(world.set_feud_level(holder, target, level, world.today()),
                   "cannot seed the opening rivalry");
    }
}

}  // namespace

sim::World make_succession_scenario(std::uint64_t seed, DynastyId player) {
    return make_succession_fixture(seed, player, kSuccessionScenarioKey);
}

std::shared_ptr<const sim::MarriageRules> succession_v2_marriage_rules() {
    static const auto rules =
        std::make_shared<const sim::MarriageRules>(sim::MarriageRules::legacy_succession());
    return rules;
}

std::shared_ptr<const sim::MarriageRules> dynasty_marriage_rules() {
    static const auto current = std::make_shared<const sim::MarriageRules>(sim::MarriageRules::defaults());
    return current;
}

std::shared_ptr<const sim::MarriageRules> succession_marriage_rules(std::string_view scenario_key) {
    return scenario_key == kSuccessionScenarioKey || scenario_key == kSuccessionV2ScenarioKey
               ? succession_v2_marriage_rules()
               : dynasty_marriage_rules();
}

sim::World make_succession_v2_scenario(std::uint64_t seed, DynastyId player) {
    return make_succession_fixture_with_envoy(seed, player, kSuccessionV2ScenarioKey);
}

sim::World make_succession_v3_scenario(std::uint64_t seed, DynastyId player) {
    auto world = make_succession_fixture_with_envoy(seed, player, kSuccessionV3ScenarioKey);
    if (!world.game().setup.player.valid()) {
        return world;
    }

    // Open the starting balances after creating the fixture's envoy.
    constexpr sim::economy::Kopecks kStartingTreasuryKop = 100'000;
    PAT_VERIFY(world.enable_economy(), "cannot enable the succession scenario treasuries");
    for (const auto& house : kSuccessionHouses) {
        PAT_VERIFY(
            world.set_initial_treasury(sim::economy::AccountRef::of(house.dynasty), kStartingTreasuryKop),
            "cannot initialize a succession scenario treasury");
    }
    seed_opening_rivalry(world, player);
    return world;
}

void install_dynasty_scenario_systems(sim::Simulation& simulation,
                                      const sim::DemographyRules& demography,
                                      bool legacy_matchmaking,
                                      const sim::BirthContent* campaign_births) {
    simulation.add_system(sim::make_health_system(demography));
    auto births = campaign_births ? *campaign_births : birth_content();
    births.rules = demography;
    sim::EducationContent education;
    if (campaign_births) {
        education.rules = demography;
        education.traits = births.traits;
        education.player_from_setup = true;
    }
    simulation.add_system(sim::make_conception_system(std::move(births)));
    simulation.add_system(sim::make_education_system(std::move(education)));
    if (legacy_matchmaking) {
        simulation.add_system(std::make_unique<MatchmakerSystem>());
    }
}

}  // namespace pat::content
