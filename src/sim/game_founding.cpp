#include "pat/core/assert.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/game/founding.hpp"

#include <algorithm>
#include <cstdint>

namespace pat::sim::game {
namespace {

using Verdict = core::Result<void, CommandError>;
using core::Fixed32;

Verdict deny(Rejection reason, GameDenial code, const char* message) {
    return Verdict::err({reason, message, static_cast<std::uint16_t>(code)});
}

Verdict validate_day_zero(const World& world, DynastyId actor, const CommandContent& content) {
    if (actor.valid())
        return deny(Rejection::NotAuthorized, GameDenial::InternalOnly, "only the system may start a game");
    const auto ticks = world.calendar().tick_count();
    if (world.game().setup.present || (ticks != 0 && !(ticks == 1 && content.start_boundary)))
        return deny(Rejection::InvalidState, GameDenial::AlreadyStarted, "the start boundary has passed");
    if (!world.dynasty_mode() || !is_sane_date(world.today()) || !content.founding ||
        !scenario_key_ok(content.founding->scenario_key))
        return deny(Rejection::InvalidState, GameDenial::NoGame, "missing dynasty scenario");
    const auto goal = static_cast<std::uint8_t>(content.founding->default_goal);
    if (goal == 0 || goal > kLastGoal)
        return deny(Rejection::InvalidArgument, GameDenial::UnknownGoal, "invalid scenario goal");
    return Verdict::ok();
}

bool start(World& world,
           DynastyId player,
           const FoundingRules& rules,
           const cmd::FoundDynasty* founding = nullptr,
           CharacterId founder = {}) {
    Setup setup;
    setup.scenario_key = rules.scenario_key;
    setup.start_date = world.today();
    setup.player = player;
    if (founding) {
        setup.flags = kGameFounded;
        setup.custom = founding->custom;
        setup.founder = founder;
        setup.founder_father_name = rules.birth.given_name_ids[founding->father_name];
    }
    return world.create_game(setup, rules.default_goal);
}

bool available(const World& world, const FoundingRules& rules, ProvinceId province) {
    if (!world.economy_present() || !world.exists(province) ||
        std::ranges::find(rules.foundable_provinces, province) == rules.foundable_provinces.end())
        return false;
    const auto& economy = world.economy();
    const auto owner = world.provinces().owner[province.index()];
    return economy.provinces.owner_kind[province.index()] ==
               static_cast<std::uint8_t>(economy::OwnerKind::Crown) ||
           (owner.valid() && owner == economy.meta.crown_dynasty);
}

bool found(World& world, const cmd::FoundDynasty& command, const FoundingRules& rules) {
    const auto dynasty = world.create_dynasty(rules.custom_name);
    const auto founder = create_founding_family(world, dynasty, command, rules);
    if (!founder.valid() || !start(world, dynasty, rules, &command, founder))
        return false;

    // Use the ordinary owner transition: the economy and court maintain their derived rows there.
    world.set_province_owner(command.province, dynasty);
    if (rules.inherited_opening)
        economy::inherit_province_policies(world, command.province);
    if (!world.set_initial_treasury(economy::AccountRef::of(dynasty), kFoundingTreasuryKop))
        return false;
    world.add_honor(dynasty, 50);
    world.set_dynasty_unity(dynasty, Fixed32::from_int(70));
    world.add_prestige(dynasty,
                       Fixed32::from_int(10) - world.dynasties().prestige[dynasty.index()],
                       kStandingReasonUnspecified);
    if (world.add_influence(dynasty, 1000, InfluenceReason::Scenario) != 1000)
        return false;
    if (world.religion_enabled()) {
        auto row = world.dynasty_faith(dynasty);
        row.since = world.today();
        if (row.faith != command.faith) {
            row.faith = command.faith;
            row.stance = religion::FaithStance::Schism;
            row.favor_x100 = 0;
        }
        if (!world.set_dynasty_faith(row))
            return false;
    }
    return world.record_chronicle_note(
        dynasty, founder, {}, static_cast<std::int32_t>(CommandType::FoundDynasty));
}

}  // namespace

Verdict validate_start(const World& world,
                       DynastyId actor,
                       const cmd::SetPlayerDynasty& command,
                       const CommandContent& content) {
    if (auto result = validate_day_zero(world, actor, content); !result)
        return result;
    const auto& playable = content.founding->playable;
    if (!world.exists(command.dynasty) || world.dynasty_extinct(command.dynasty) ||
        (!content.developer_mode && std::ranges::find(playable, command.dynasty) == playable.end()))
        return deny(Rejection::InvalidArgument, GameDenial::NotPlayable, "house is not playable");
    return Verdict::ok();
}

Verdict validate_start(const World& world,
                       DynastyId actor,
                       const cmd::FoundDynasty& command,
                       const CommandContent& content) {
    if (auto result = validate_day_zero(world, actor, content); !result)
        return result;
    const auto& rules = *content.founding;
    if (!founding_texts_ok(command.custom, rules.reserved_names))
        return deny(
            Rejection::InvalidArgument, GameDenial::BadText, "invalid or reserved house name or motto");
    if (!available(world, rules, command.province))
        return deny(Rejection::InvalidArgument, GameDenial::ProvinceNotFoundable, "estate is unavailable");
    const auto& birth = rules.birth;
    if (!rules.custom_name.valid() || !birth.names ||
        birth.given_name_ids.size() != birth.names->given_names.size() || !validate(*birth.names))
        return deny(Rejection::InvalidState, GameDenial::BadName, "missing name pools");
    const auto male_name = [&](std::uint16_t id) {
        return id < birth.given_name_ids.size() && birth.given_name_ids[id].valid() &&
               birth.names->given_names[id].sex == Sex::Male;
    };
    if (!male_name(command.founder_name) || !male_name(command.father_name))
        return deny(Rejection::InvalidArgument, GameDenial::BadName, "unknown male name");
    if (command.family > 1 || command.custom.look >= rules.looks.size() ||
        command.custom.coat >= rules.coat_count || (command.faith != 1 && command.faith != 2))
        return deny(Rejection::InvalidArgument, GameDenial::BadName, "invalid founding options");

    // Founding is a one-off transaction. Exercise the same world APIs on an isolated copy
    // before consuming any ids, random numbers or money in the live world.
    auto candidate = world;
    if (!found(candidate, command, rules))
        return deny(Rejection::InvalidState, GameDenial::NotPlayable, "cannot establish this house");
    return Verdict::ok();
}

void apply_start(World& world, const cmd::SetPlayerDynasty& command, const FoundingRules& rules) {
    PAT_VERIFY(start(world, command.dynasty, rules));
}

void apply_start(World& world, const cmd::FoundDynasty& command, const FoundingRules& rules) {
    PAT_VERIFY(found(world, command, rules));
}

}  // namespace pat::sim::game
