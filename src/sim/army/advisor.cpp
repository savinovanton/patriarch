#include "pat/sim/army/advisor.hpp"

#include "pat/sim/army/siege.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace pat::sim::army {
namespace {
const ArmySnapshot::Unit* find_unit(const ArmySnapshot& facts, ArmyId id) {
    const auto at =
        std::ranges::lower_bound(facts.units, id, {}, [](const auto& unit) { return unit.row.id; });
    if (at == facts.units.end() || at->row.id != id || at->row.side() != facts.owner)
        return nullptr;
    return &*at;
}

const ArmySnapshot::Approach* approach(const ArmySnapshot& facts, ArmyId id, ProvinceId province) {
    const auto key = std::pair{province, id};
    const auto at = std::ranges::lower_bound(
        facts.approaches, key, {}, [](const auto& row) { return std::pair{row.province, row.army}; });
    if (at == facts.approaches.end() || at->province != province || at->army != id)
        return nullptr;
    return &*at;
}

bool dispatchable(const ArmySnapshot& facts, const Army& row) {
    return row.side() == facts.owner && row.tag != ArmyTag::Guard && row.pos_kind == PosKind::InProvince &&
           !(row.flags & kArmyFlagMask);
}
}  // namespace

bool ArmyAdvisor::threat(ProvinceId province) const {
    return std::ranges::any_of(facts_.threats, [&](const auto& site) { return site.province == province; });
}

std::optional<std::int32_t> ArmyAdvisor::eta_days(ArmyId army, ProvinceId target) const {
    if (const auto* path = approach(facts_, army, target))
        return path->march.days;
    return std::nullopt;
}

std::optional<SupplyForecast> ArmyAdvisor::supply_forecast(ArmyId army, ProvinceId target) const {
    if (const auto* path = approach(facts_, army, target))
        return path->supply;
    return std::nullopt;
}

std::optional<BattleReport>
ArmyAdvisor::estimate_battle(ArmyId attacker, ArmyId rebel, economy::Breakdown* probability) const {
    const auto* force = find_unit(facts_, attacker);
    if (!force)
        return std::nullopt;
    const auto at = std::ranges::find_if(
        facts_.threats, [&](const auto& site) { return site.rebels && site.rebels->id == rebel; });
    if (at == facts_.threats.end())
        return std::nullopt;
    const auto* path = approach(facts_, attacker, at->province);
    if (!path)
        return std::nullopt;
    auto arrival = force->row;
    arrival.supply_x100 = path->march.supply_x100;
    BattleContext context;
    context.terrain = at->terrain;
    context.martial = {force->martial, at->martial};
    return army::estimate_battle(rules_, arrival, *at->rebels, context, nullptr, nullptr, probability);
}

std::optional<SiegeWeek>
ArmyAdvisor::estimate_siege(ArmyId id, ProvinceId province, economy::Breakdown* progress) const {
    const auto* unit = find_unit(facts_, id);
    const auto* path = approach(facts_, id, province);
    if (!unit || !path)
        return std::nullopt;
    const auto at = std::ranges::find_if(facts_.threats, [&](const auto& site) {
        return site.province == province && site.fort && !site.rebels;
    });
    if (at == facts_.threats.end())
        return std::nullopt;
    const auto date = facts_.departure + path->march.days;
    auto arrival = unit->row;
    arrival.province = province;
    arrival.supply_x100 = path->march.supply_x100;
    const auto start = opening_siege(arrival, province, date);
    return siege_week(rules_, start, *at->fort, std::array{arrival}, is_winter(date), progress);
}

std::vector<ArmyProposal> propose_army_orders(const ArmySnapshot& facts, const ArmyRules& rules) {
    std::vector<ArmyProposal> result;
    if (facts.owner.kind != OwnerKind::Crown && facts.owner.kind != OwnerKind::Dynasty)
        return result;
    const auto actor = facts.owner.dynasty;
    ArmyAdvisor advisor(facts, rules);
    std::vector<ArmyId> reserved;
    ProvinceId evaluated;
    bool urgent = false;
    bool need_help = false;
    for (const auto& site : facts.threats) {
        if (!site.relevant)
            continue;
        urgent = true;
        if (site.assault && site.assault->win_pm >= rules.ai_assault_min_pm && evaluated != site.province &&
            std::ranges::find(reserved, site.assault->lead_army) == reserved.end()) {
            result.push_back(
                {{actor, cmd::OrderSiege{site.assault->lead_army, site.province, 2}}, site.assault->win_pm});
            reserved.push_back(site.assault->lead_army);
            evaluated = site.province;
            continue;
        }
        if (site.covered || evaluated == site.province)
            continue;
        // Stationary defenders meet arrivals in army-id order. A weaker second force
        // cannot be used to approve a march that would first meet a stronger one.
        evaluated = site.province;
        // Stationed units engage automatically. Do not send a second force toward the
        // same engagement. Reassess the survivors on the next operational turn.
        const Army* best = nullptr;
        std::int32_t eta = 0;
        std::optional<std::uint16_t> win_pm;
        for (const auto& unit : facts.units) {
            const auto& row = unit.row;
            if (!dispatchable(facts, row) || std::ranges::find(reserved, row.id) != reserved.end())
                continue;
            const auto days = advisor.eta_days(row.id, site.province);
            if (!days || (best && std::pair{*days, row.id} >= std::pair{eta, best->id}))
                continue;
            if (site.rebels) {
                if (!*days)
                    continue;
                const auto report = advisor.estimate_battle(row.id, site.rebels->id);
                if (!report || report->p_win_pm < rules.ai_attack_min_pm)
                    continue;
                win_pm = report->p_win_pm;
            } else if (!site.fort || !advisor.estimate_siege(row.id, site.province)) {
                continue;
            }
            best = &row;
            eta = *days;
        }
        if (!best) {
            need_help = true;
            continue;
        }
        if (eta)
            result.push_back({{actor, cmd::OrderMove{best->id, site.province, 0}}, win_pm});
        else
            result.push_back({{actor, cmd::OrderSiege{best->id, site.province, 1}}, {}});
        reserved.push_back(best->id);
    }
    if (urgent) {
        if (need_help && facts.muster && facts.muster->owner_kind == facts.owner.kind &&
            facts.muster->dynasty == actor)
            result.push_back({{actor, *facts.muster}, {}});
        return result;
    }
    bool deployed = false;
    for (const auto& unit : facts.units) {
        if (!dispatchable(facts, unit.row))
            continue;
        if (!deployed && facts.answer_call && unit.can_deploy) {
            result.push_back({{actor, cmd::AssignToFront{unit.row.id, kNorthFront}}, {}});
            deployed = true;
        } else if (unit.row.tag == ArmyTag::Levy && unit.can_disband) {
            result.push_back({{actor, cmd::DisbandArmy{unit.row.id, cmd::ArmyDisbandReason::Owner}}, {}});
        }
    }
    if (!deployed && facts.answer_call && facts.owner.kind == OwnerKind::Crown && facts.muster &&
        facts.muster->owner_kind == OwnerKind::Crown && facts.muster->tag == ArmyTag::Regular &&
        !facts.muster->dynasty.valid())
        result.push_back({{actor, *facts.muster}, {}});
    return result;
}

std::vector<Command> propose_army_commands(const ArmySnapshot& facts, const ArmyRules& rules) {
    auto proposals = propose_army_orders(facts, rules);
    std::vector<Command> result;
    result.reserve(proposals.size());
    for (auto& proposal : proposals)
        result.push_back(std::move(proposal.command));
    return result;
}
}  // namespace pat::sim::army
