// E16-T09. The contested index is sorted by province. Within one province each defeat
// removes at least one candidate from today's contest, even when every exit is blocked.
#include "pat/sim/army/battle_system.hpp"

#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "../sorted_rows.hpp"
#include "battle_internal.hpp"
#include "movement.hpp"

namespace pat::sim::army {
std::optional<int>
battle::projected_martial(const World& world, CharacterId id, std::span<const Command> earlier) {
    if (!id.valid() || !world.is_alive(id))
        return std::nullopt;
    constexpr auto martial = static_cast<std::uint8_t>(Skill::Martial);
    auto value = world.characters().skills[id.index()][martial];
    for (const auto& command : earlier) {
        if (const auto* death = std::get_if<cmd::Die>(&command.payload); death && death->character == id)
            return std::nullopt;
        if (const auto* skill = std::get_if<cmd::AdjustSkill>(&command.payload);
            skill && skill->character == id && skill->skill == martial)
            value = clamp_skill(value + skill->delta);
        if (const auto* adult = std::get_if<cmd::ComeOfAge>(&command.payload);
            adult && adult->character == id && world.characters().education_focus[id.index()] == martial + 1)
            value = clamp_skill(value + adult->bonus);
    }
    return value.to_int();
}

int battle::commander_martial(const World& world, CharacterId id) {
    return projected_martial(world, id, {}).value_or(0);
}

namespace {
constexpr StandingReason kBattleVictory = 451;
constexpr StandingReason kBattleDefeat = 452;

struct Combatant {
    Army unit;
    ProvinceId origin;
    std::size_t arrival = 0;
    bool defeated = false;

    bool available() const { return !defeated && unit.pos_kind == PosKind::InProvince; }
};

bool attacks_first(const Combatant& a, const Combatant& b) {
    return a.arrival != b.arrival ? a.arrival > b.arrival : a.unit.id < b.unit.id;
}

struct Pair {
    Combatant* attacker = nullptr;
    Combatant* defender = nullptr;
    const Siege* siege = nullptr;
};

Pair opponents(std::vector<Combatant>& troops, const Siege* siege) {
    Combatant* loyal = nullptr;
    Combatant* rebels = nullptr;
    Combatant* besieger = nullptr;
    for (auto& side : troops) {
        if (!side.available())
            continue;
        if (siege && siege->lead_army == side.unit.id)
            besieger = &side;
        auto& first = side.unit.owner_kind == OwnerKind::Rebels ? rebels : loyal;
        if (!first)
            first = &side;
    }
    if (!loyal || !rebels)
        return {};
    if (besieger && besieger->unit.owner_kind != OwnerKind::Rebels)
        return {rebels, besieger, siege};
    // Last arrival attacks. Ties follow the stable order of army IDs in the province.
    return attacks_first(*rebels, *loyal) ? Pair{rebels, loyal, nullptr} : Pair{loyal, rebels, nullptr};
}

}  // namespace

void battle::commander_effects(const World& world,
                               TickContext& tick,
                               const ArmyRules& rules,
                               const BattleReport& report) {
    for (std::size_t i = 0; i < report.sides.size(); ++i) {
        const auto& side = report.sides[i];
        if (!side.commander.valid() || !world.is_alive(side.commander))
            continue;
        const auto house = world.characters().dynasty[side.commander.index()];
        if (side.owner_kind != OwnerKind::Rebels && world.exists(house)) {
            const bool won = i == report.winner_side;
            const auto delta = won ? rules.battle_honor_winner : rules.battle_honor_loser;
            if (delta != 0)
                tick.emit(
                    {{}, cmd::AdjustHonorWithReason{house, delta, won ? kBattleVictory : kBattleDefeat}});
            if (won && rules.battle_favor_rebels && tick.content->court && world.economy_present() &&
                static_cast<economy::OwnerKind>(
                    world.economy().provinces.owner_kind[report.province.index()]) ==
                    economy::OwnerKind::Crown)
                tick.emit(
                    {{}, cmd::AdjustFavor{house, rules.battle_favor_rebels * 100, 0, kBattleVictory, 0}});
        }
        if (side.fate == CommanderFate::Killed)
            tick.emit({{}, cmd::Die{side.commander, CauseOfDeath::War}});
        else if (side.fate == CommanderFate::Wounded)
            tick.emit(
                {{}, cmd::AdjustHealth{side.commander, core::Fixed32::from_int(rules.battle_wound_health)}});
    }
}

namespace {
class BattleSystem final : public System {
public:
    std::string_view name() const override { return "army.battle"; }
    Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& tick) override {
        if (!world.army_enabled() || !tick.content || !tick.content->army_routes ||
            world.army_index().contested.empty())
            return;
        const auto& routes = *tick.content->army_routes;
        const auto& rules = movement::rules_of(*tick.content);
        auto seq = world.army().meta.next_report_seq;
        std::vector<Combatant> troops;
        for (const auto province : world.army_index().contested) {
            troops.clear();
            for (const auto id : world.armies_in(province)) {
                const auto& army = *world.find_army(id);
                if (army.expired(tick.date))
                    continue;
                Combatant row{army, {}, 0, false};
                const auto arrival = std::ranges::find(tick.army_arrivals, id, &ArmyArrival::army);
                if (arrival != tick.army_arrivals.end()) {
                    row.origin = arrival->from;
                    row.arrival = arrival->command_index + 1;
                }
                troops.push_back(row);
            }
            std::ranges::sort(troops, attacks_first);
            const auto* siege = world.find_siege_at(province);
            while (seq != detail::kMaxCounter) {
                const auto pair = opponents(troops, siege);
                if (!pair.attacker)
                    break;
                const auto& attacker = pair.attacker->unit;
                const auto& defender = pair.defender->unit;
                BattleContext context;
                context.terrain = routes.terrain(province);
                context.martial = {battle::commander_martial(world, attacker.commander),
                                   battle::commander_martial(world, defender.commander)};
                if (pair.siege) {
                    const auto* fort = world.find_fortress(province);
                    if (fort && fort->holder == FortHolder::Rebels)
                        context.sally_power =
                            std::int64_t{fort->garrison} * rules.siege_sally_share_pm / kPermille;
                }
                const std::array retreats{routes.retreat_to(world, rules, attacker, pair.attacker->origin),
                                          routes.retreat_to(world, rules, defender)};
                const auto roll = world.rng().stream("army.battle").next_u64();
                auto report = resolve_battle(rules, attacker, defender, context, roll, retreats);
                report.seq = seq++;
                report.date = tick.date;
                report.province = province;
                if (pair.siege) {
                    report.kind = BattleKind::Relief;
                    report.siege = pair.siege->id;
                }
                const std::array sides{pair.attacker, pair.defender};
                for (std::size_t i = 0; i < sides.size(); ++i) {
                    auto& row = *sides[i];
                    row.unit = battle::aftermath(rules, row.unit, report, i);
                    row.defeated = report.winner_side != i;
                }
                tick.emit({{}, cmd::ResolveBattle{std::make_shared<const BattleReport>(report)}});
                battle::commander_effects(world, tick, rules, report);
            }
        }
    }
};
}  // namespace

void install_army_battle_system(Simulation& simulation) {
    simulation.add_system(std::make_unique<BattleSystem>());
}

}  // namespace pat::sim::army
