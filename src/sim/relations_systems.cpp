#include "pat/sim/relations_systems.hpp"

#include "pat/sim/game/query.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

namespace pat::sim {
namespace {

using core::Fixed32;
using Pair = std::pair<CharacterId, CharacterId>;

struct PairCheck {
    Pair key;
    bool lo_to_hi;
    bool hi_to_lo;
};

struct Direction {
    CharacterId holder;
    CharacterId target;
    FeudLevel current;
    FeudLevel next;
    bool breaks_truce = false;

    [[nodiscard]] bool changed() const noexcept { return current != next; }
};

struct TraitPressure {
    std::uint16_t target_trait;
    Fixed32 step;
    Fixed32 cap;
};

using SuccessionCache = std::map<DynastyId, SuccessionResult>;

bool date_reached(Date date, Date today) {
    return date != kNoDate && date <= today;
}

bool adult(const World& world, CharacterId character) {
    return adulthood_date(world.characters().birth_date[character.index()]) <= world.today();
}

void apply_dispute_pressure(World& world,
                            const RelationsRules& rules,
                            const SuccessionRules& succession,
                            CharacterId holder,
                            const family::Dispute& dispute,
                            WorkBudget& budget) {
    CharacterId first;
    for (std::size_t i = 0; i < dispute.claimants_n; ++i) {
        const auto candidate = dispute.claimants[i].character;
        budget.spend(1);
        if (!succession_candidate_eligible(
                world, succession, dispute.dynasty, dispute.predecessor, candidate)) {
            continue;
        }
        if (!first.valid()) {
            first = candidate;
            continue;
        }
        const auto rival = holder == first ? candidate : holder == candidate ? first : CharacterId{};
        if (rival.valid()) {
            relations::apply_cause(world,
                                   holder,
                                   rival,
                                   kOpinionReasonHeirRivalry,
                                   -Fixed32::from_int(rules.causes.heir_rivalry_dispute),
                                   Fixed32::from_int(rules.causes.heir_rivalry_dispute_cap),
                                   relations::CauseKind::Pressure);
        }
        return;
    }
}

CharacterId close_heir(const World& world,
                       const SuccessionRules& rules,
                       CharacterId holder,
                       DynastyId house,
                       SuccessionCache& cache,
                       WorkBudget& budget) {
    const auto head = world.dynasties().head[house.index()];
    if (holder == head || !head.valid() ||
        !has_heir_rivalry_trait(world.characters().traits[holder.index()])) {
        return {};
    }
    // Both scores come from the E8 resolver with the incumbent as predecessor. Share its work
    // among holders of this house in today's slot.
    auto [cached, inserted] = cache.try_emplace(house);
    if (inserted) {
        const auto* state = world.family_succession(house);
        const auto designated = state != nullptr ? state->designated_heir : CharacterId{};
        budget.spend(world.members_of(house).size());
        cached->second = resolve_successor(
            world, rules, house, head, world.dynasties().succession_law[house.index()], designated);
    }
    const auto& result = cached->second;
    if (!result.lawful_heir.valid() || result.lawful_heir == holder) {
        return {};
    }
    const auto candidate = std::ranges::find(result.order, holder, &SuccessionCandidate::character);
    const auto heir = std::ranges::find(result.order, result.lawful_heir, &SuccessionCandidate::character);
    if (candidate == result.order.end() || heir == result.order.end() ||
        static_cast<std::int64_t>(heir->council.total) - candidate->council.total >
            rules.council_clear_margin) {
        return {};
    }
    return result.lawful_heir;
}

void apply_monthly_pressure(World& world,
                            const RelationsRules& rules,
                            CharacterId holder,
                            DynastyId house,
                            CharacterId heir,
                            std::vector<TraitPressure>& clashes,
                            std::vector<TraitPressure>& kindred,
                            WorkBudget& budget) {
    clashes.clear();
    kindred.clear();
    const auto& holder_traits = world.characters().traits[holder.index()];
    const auto add_trait_pressure = [&](std::uint16_t trait, Fixed32 step, Fixed32 cap) {
        if (step < Fixed32{}) {
            clashes.push_back({trait, step, cap});
        } else if (rules.kindred_enabled && step > Fixed32{}) {
            kindred.push_back({trait, step, cap});
        }
    };
    if (holder_traits.front() != 0) {
        for (const auto& pair : rules.trait_pairs) {
            if (std::ranges::find(holder_traits, pair.a) != holder_traits.end()) {
                add_trait_pressure(pair.b, pair.ab, pair.cap);
            }
            if (pair.a != pair.b && std::ranges::find(holder_traits, pair.b) != holder_traits.end()) {
                add_trait_pressure(pair.a, pair.ba, pair.cap);
            }
        }
    }
    if (!heir.valid() && clashes.empty() && kindred.empty()) {
        return;
    }
    const bool has_trait_pressure = !clashes.empty() || !kindred.empty();

    const auto apply_traits =
        [&](std::span<const TraitPressure> pressures, CharacterId target, OpinionReason reason) {
            const auto& traits = world.characters().traits[target.index()];
            for (const auto& pressure : pressures) {
                if (std::ranges::find(traits, pressure.target_trait) != traits.end()) {
                    relations::apply_cause(world,
                                           holder,
                                           target,
                                           reason,
                                           pressure.step,
                                           pressure.cap,
                                           relations::CauseKind::Pressure);
                }
            }
        };
    for (const CharacterId target : world.members_of(house)) {
        if (target == holder) {
            continue;
        }
        budget.spend(1);
        const bool trait_pressure = has_trait_pressure && adult(world, target);
        if (target != heir && !trait_pressure) {
            continue;
        }
        if (target == heir) {
            relations::apply_cause(world,
                                   holder,
                                   target,
                                   kOpinionReasonHeirRivalry,
                                   -Fixed32::from_int(rules.causes.heir_rivalry_close),
                                   Fixed32::from_int(rules.causes.heir_rivalry_close_cap),
                                   relations::CauseKind::Pressure);
        }
        if (trait_pressure) {
            apply_traits(clashes, target, kOpinionReasonTraitClash);
            apply_traits(kindred, target, kOpinionReasonKindred);
        }
    }
}

Direction assess(const World& world,
                 const RelationsRules& rules,
                 CharacterId holder,
                 CharacterId target,
                 FeudLevel current,
                 bool selected,
                 bool truce,
                 WorkBudget& budget) {
    if (!selected) {
        return {holder, target, current, current};
    }
    budget.spend(1);
    const auto opinion = world.get_opinion(holder, target);
    return {holder,
            target,
            current,
            feud_level_for(opinion, current, rules),
            truce && opinion <= rules.enter[static_cast<std::size_t>(FeudLevel::Rivalry) - 1]};
}

void queue_change(World& world, TickContext& context, const RelationsRules& rules, const PairCheck& check) {
    const auto [lo, hi] = check.key;
    const auto* row = world.feud_pair(lo, hi);
    const bool truce = row != nullptr && row->has_truce(context.date);
    const bool truce_ended = row != nullptr && date_reached(row->truce_until, context.date);
    const bool cooldown_ended = row != nullptr && date_reached(row->mediation_ready, context.date);
    const bool dirty = row != nullptr && (row->flags & kFeudFlagDirty) != 0;
    auto first = assess(world,
                        rules,
                        lo,
                        hi,
                        row != nullptr ? row->level_lo_hi : FeudLevel::None,
                        check.lo_to_hi,
                        truce,
                        context.budget);
    auto second = assess(world,
                         rules,
                         hi,
                         lo,
                         row != nullptr ? row->level_hi_lo : FeudLevel::None,
                         check.hi_to_lo,
                         truce,
                         context.budget);
    // Prefer the party breaking the truce, then a change to the higher level. This keeps a pair
    // in the same chronicle episode if its maximum simply moves to the other direction.
    const auto priority = [](const Direction& direction) {
        return std::tuple{direction.breaks_truce,
                          direction.changed(),
                          direction.changed() ? direction.next : FeudLevel::None};
    };
    if (priority(second) > priority(first)) {
        std::swap(first, second);
    }
    if (truce_ended || first.breaks_truce || first.changed()) {
        auto reason = first.next > first.current ? FeudChange::Escalated : FeudChange::Cooled;
        if (truce_ended) {
            reason = FeudChange::TruceEnded;
        } else if (first.breaks_truce) {
            reason = FeudChange::TruceBroken;
        }
        context.emit(Command{{}, cmd::SetFeudLevel{first.holder, first.target, first.next, reason}});
    }
    // Only one command per canonical pair per day. Keep a second change eligible for pass A
    // after today's command applies, including across a save/load boundary.
    if (second.changed() && !dirty) {
        (void)world.mark_feud_dirty(lo, hi);
    } else if (!second.changed() && dirty) {
        (void)world.clear_feud_dirty(lo, hi);
    }
    if (cooldown_ended) {
        (void)world.set_mediation_ready(lo, hi, kNoDate);
    }
}

class DynastyRelationsSystem final : public System {
public:
    DynastyRelationsSystem(std::shared_ptr<const RelationsRules> rules,
                           std::shared_ptr<const SuccessionRules> succession)
        : rules_(std::move(rules)), succession_(std::move(succession)) {}

    [[nodiscard]] std::string_view name() const override { return "dynasty.relations"; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& context) override {
        if (!world.dynasty_mode()) {
            return;
        }
        std::vector<PairCheck> checks;
        // Pass A selects both directions for dirty rows and elapsed dates. This scan also finds
        // cached pairs for the month's slot, even if they no longer have an opinion entry.
        for (const auto& row : world.feud_rows()) {
            context.budget.spend(1);
            const bool due = (row.flags & kFeudFlagDirty) != 0 ||
                             date_reached(row.truce_until, context.date) ||
                             date_reached(row.mediation_ready, context.date);
            const bool lo = due || is_monthly_slot(row.lo.value(), context.date);
            const bool hi = due || is_monthly_slot(row.hi.value(), context.date);
            if (lo || hi) {
                checks.push_back({row.key(), lo, hi});
            }
        }

        // Pass B applies the holder's pressure before reading their opinions. Merge these
        // checks with pass A so a pair sees the latest opinion and emits at most one command.
        if (context.date.day() <= 28) {
            collect_monthly_checks(world, context, checks);
        }
        std::ranges::sort(checks, {}, &PairCheck::key);
        for (std::size_t i = 0; i < checks.size();) {
            auto check = checks[i++];
            while (i < checks.size() && checks[i].key == check.key) {
                check.lo_to_hi = check.lo_to_hi || checks[i].lo_to_hi;
                check.hi_to_lo = check.hi_to_lo || checks[i].hi_to_lo;
                ++i;
            }
            queue_change(world, context, *rules_, check);
        }
        // AI mediation is bounded to one money-paid attempt per house's monthly slot.
        CommandContent content;
        content.relations = rules_.get();
        for (std::size_t house_index = 0; house_index < world.dynasties().size(); ++house_index) {
            const DynastyId house(static_cast<std::uint32_t>(house_index));
            if (!is_monthly_slot(house.value(), context.date) || game::is_player(world, house)) {
                continue;
            }
            const FeudRow* chosen = nullptr;
            const auto key = [&](const FeudRow& row) {
                return std::tuple{
                    std::min(world.get_opinion(row.lo, row.hi), world.get_opinion(row.hi, row.lo)),
                    row.lo,
                    row.hi};
            };
            for (const auto& row : world.feud_rows()) {
                context.budget.spend(1);
                if (row.effective_level() == FeudLevel::Feud &&
                    world.characters().dynasty[row.lo.index()] == house &&
                    (chosen == nullptr || key(row) < key(*chosen))) {
                    chosen = &row;
                }
            }
            if (chosen != nullptr) {
                const cmd::MediateFeud command{
                    chosen->lo, chosen->hi, FeudMediationMode::Soften, FeudPayment::Money};
                if (preview_mediation(world, house, command, content).allowed) {
                    context.emit(Command{house, command});
                }
            }
        }
    }

private:
    void collect_monthly_checks(World& world, TickContext& context, std::vector<PairCheck>& checks) const {
        SuccessionCache succession;
        std::vector<TraitPressure> clashes;
        std::vector<TraitPressure> kindred;
        for (const CharacterId holder : world.living()) {
            if (!is_monthly_slot(holder.value(), context.date)) {
                continue;
            }
            context.budget.spend(1);
            const auto house = world.characters().dynasty[holder.index()];
            if (!world.exists(house)) {
                continue;
            }
            const auto* dispute = world.family_dispute(house);
            if (dispute != nullptr) {
                apply_dispute_pressure(world, *rules_, *succession_, holder, *dispute, context.budget);
            }
            if (adult(world, holder)) {
                const auto heir =
                    dispute == nullptr
                        ? close_heir(world, *succession_, holder, house, succession, context.budget)
                        : CharacterId{};
                apply_monthly_pressure(world, *rules_, holder, house, heir, clashes, kindred, context.budget);
            }
            for (const auto& entry : world.opinions_from(holder)) {
                context.budget.spend(1);
                if (entry.total() <= rules_->enter.front() && world.feud_pair_ok(holder, entry.target)) {
                    if (holder < entry.target) {
                        checks.push_back({{holder, entry.target}, true, false});
                    } else {
                        checks.push_back({{entry.target, holder}, false, true});
                    }
                }
            }
        }
    }

    std::shared_ptr<const RelationsRules> rules_;
    std::shared_ptr<const SuccessionRules> succession_;
};

class RelationsUnitySystem final : public System {
public:
    explicit RelationsUnitySystem(std::shared_ptr<const RelationsRules> rules) : rules_(std::move(rules)) {}

    [[nodiscard]] std::string_view name() const override { return "dynasty.relations.unity"; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Monthly; }

    void run(World& world, TickContext& context) override {
        std::map<DynastyId, RelationUnityPairs> by_house;
        for (const auto& row : world.feud_rows()) {
            context.budget.spend(1);
            const auto max_level = row.effective_level();
            const auto level =
                row.has_truce(context.date) ? std::min(max_level, FeudLevel::Cooling) : max_level;
            if (level == FeudLevel::None) {
                continue;
            }
            auto& pairs = by_house[world.characters().dynasty[row.lo.index()]];
            switch (level) {
                case FeudLevel::Cooling:
                    ++pairs.cooling;
                    break;
                case FeudLevel::Rivalry:
                    ++pairs.rivalry;
                    break;
                case FeudLevel::Feud:
                    if (row.level_lo_hi == row.level_hi_lo) {
                        ++pairs.mutual_feud;
                    } else {
                        ++pairs.feud;
                    }
                    break;
                case FeudLevel::None:
                    break;
            }
        }
        for (const auto& [house, pairs] : by_house) {
            const auto delta =
                relation_unity_pressure(*rules_, pairs, world.dynasties().unity[house.index()]);
            if (delta != Fixed32{}) {
                context.emit(Command{{}, cmd::AdjustUnity{house, delta, kStandingReasonHouseConflict}});
            }
        }
    }

private:
    std::shared_ptr<const RelationsRules> rules_;
};

}  // namespace

void install_relations_systems(Simulation& simulation,
                               std::shared_ptr<const RelationsRules> rules,
                               std::shared_ptr<const SuccessionRules> succession) {
    if (rules == nullptr) {
        rules = std::make_shared<const RelationsRules>(RelationsRules::defaults());
    }
    if (succession == nullptr) {
        succession = simulation.succession_rules();
    }
    if (succession == nullptr) {
        succession = std::make_shared<const SuccessionRules>(SuccessionRules::defaults());
    }
    simulation.set_relations_content(rules);
    simulation.add_system(std::make_unique<DynastyRelationsSystem>(rules, std::move(succession)));
    simulation.add_system(std::make_unique<RelationsUnitySystem>(std::move(rules)));
}

}  // namespace pat::sim
