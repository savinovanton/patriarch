#include "pat/sim/events/army_triggers.hpp"

#include "pat/sim/army/guard_source.hpp"
#include "pat/sim/army/routes.hpp"

#include <algorithm>

namespace pat::sim::events {
namespace {
constexpr TriggerResult kAbsent{0, false};

TriggerResult number(std::int64_t value) {
    return {word_from_whole(value), true};
}

TriggerResult points(std::int32_t hundredths) {
    return {word_from_fixed(core::Fixed64::from_ratio(hundredths, 100)), true};
}

TriggerResult test(bool value) {
    return {value ? Word{1} : Word{0}, true};
}
}  // namespace

std::optional<TriggerResult>
eval_army(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args) {
    if (code < kValArmiesInProvince || code > kValCrownManpower)
        return {};
    if (!env.world || !env.world->army_enabled())
        return kAbsent;
    const auto& world = *env.world;
    if (code != kValTroopsInProvince && !args.empty())
        return kAbsent;
    if (scope.kind == ScopeKind::Province) {
        const ProvinceId province{scope.id};
        if (!world.exists(province) || code > kValDaysSinceBattle)
            return kAbsent;
        if (code == kValFortressLevel || code == kTrigFortressHeldByRebels) {
            const auto* fortress = world.find_fortress(province);
            return code == kValFortressLevel
                       ? number(fortress && !fortress->cooldown_only() ? fortress->level : -1)
                       : test(fortress && fortress->holder == army::FortHolder::Rebels);
        }
        if (code == kTrigUnderSiege)
            return test(world.find_siege_at(province) != nullptr);
        if (code == kValTerrain) {
            const auto terrain = env.army_routes ? env.army_routes->terrain(province) : army::Terrain{};
            return terrain == army::Terrain{} ? kAbsent : number(static_cast<std::int32_t>(terrain));
        }
        if (code == kValDaysSinceBattle) {
            Date latest = kNoDate;
            for (const auto& report : world.army().battle_log)
                if (report.province == province && (latest == kNoDate || latest < report.date))
                    latest = report.date;
            return number(latest == kNoDate ? 9999 : world.today() - latest);
        }
        std::int32_t owner = 3;
        if (code == kValTroopsInProvince) {
            if (args.size() != 1)
                return kAbsent;
            const auto value = whole_argument(args.front(), 0, 3);
            if (!value)
                return kAbsent;
            owner = *value;
        }
        const auto ids = world.armies_in(province);
        if (code == kValArmiesInProvince)
            return number(static_cast<std::int64_t>(ids.size()));
        std::int64_t troops = 0;
        for (const auto id : ids) {
            const auto& unit = *world.find_army(id);
            const bool rebels = unit.owner_kind == army::OwnerKind::Rebels;
            if (code == kTrigHasRebels || code == kValRebelStrength) {
                if (rebels)
                    troops += static_cast<std::int64_t>(unit.size());
            } else if (army_owner_matches(unit.owner_kind, owner)) {
                troops += static_cast<std::int64_t>(unit.size());
            }
        }
        return code == kTrigHasRebels ? test(troops != 0) : number(troops);
    }
    if (scope.kind == ScopeKind::Dynasty) {
        const DynastyId house{scope.id};
        if (!world.exists(house) || code < kValDynastyTroops || code > kValManpowerReserve)
            return kAbsent;
        if (code == kValManpowerReserve)
            return world.economy_present() ? number(world.manpower({army::OwnerKind::Dynasty, house}))
                                           : kAbsent;
        std::int64_t count = 0, troops = 0, front = 0;
        std::int32_t morale = army::kMaxMoraleX100, arrears = 0;
        for (const auto& unit : world.army().armies) {
            if (unit.owner_kind != army::OwnerKind::Dynasty || unit.owner != house)
                continue;
            ++count;
            troops += static_cast<std::int64_t>(unit.size());
            if (unit.pos_kind == army::PosKind::OnFront)
                front += static_cast<std::int64_t>(unit.size());
            morale = std::min(morale, unit.morale_x100);
            arrears = std::max(arrears, static_cast<std::int32_t>(unit.pay_arrears_months));
        }
        switch (code) {
            case kValDynastyTroops:
                return number(troops);
            case kValDynastyArmies:
                return number(count);
            case kValArmyMoraleMin:
                return points(count ? morale : 0);
            case kValArmyArrears:
                return number(arrears);
            case kValFrontContingent:
                return number(front);
            default:
                return kAbsent;
        }
    }
    if (scope.kind == ScopeKind::Character) {
        const CharacterId character{scope.id};
        if (!world.exists(character) || code < kTrigCommandsArmy || code > kValCommanderVictories)
            return kAbsent;
        const auto found = std::ranges::find(world.army().armies, character, &army::Army::commander);
        const auto* unit = found == world.army().armies.end() ? nullptr : &*found;
        if (code == kTrigCommandsArmy)
            return test(unit != nullptr);
        return number(unit ? (code == kValCommanderArmySize ? unit->size() : unit->wins) : 0);
    }
    if (scope.kind == ScopeKind::Realm) {
        if (code >= kValFrontState && code <= kValFrontEnemy) {
            const auto* front = world.find_front(army::kNorthFront);
            if (!front)
                return kAbsent;
            switch (code) {
                case kValFrontState:
                    return number(static_cast<std::int32_t>(front->state));
                case kValFrontPressure:
                    return points(front->pressure_x100);
                case kValFrontFatigue:
                    return points(front->fatigue_x100);
                case kValFrontEnemy:
                    return points(front->enemy_x100);
                default:
                    return kAbsent;
            }
        }
        if (code == kValCrownManpower)
            return number(world.manpower({army::OwnerKind::Crown, {}}));
        if (code == kValGuardSize || code == kValGuardMorale) {
            const auto guard = army::summarize_guard(world);
            return code == kValGuardSize ? number(guard.size) : points(guard.morale_x100);
        }
    }
    return kAbsent;
}

}  // namespace pat::sim::events
