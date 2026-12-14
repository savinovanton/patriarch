#include "pat/sim/diplomacy/relations.hpp"

#include "pat/sim/diplomacy/opinion.hpp"
#include "pat/sim/diplomacy/rules.hpp"
#include "pat/sim/diplomacy/text.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace pat::sim::diplomacy {
namespace {

// Stable codes from diplomacy-model.md section 10.3, shared with the localization table.
enum class Denial : std::uint16_t {
    Disabled = 1,
    SelfTarget = 2,
    NoHouse = 4,
    RelationLimit = 11,
    BadTerms = 17,
    FavorDebtFull = 20,
    SystemOnly = 28,
};

core::Result<void, CommandError> deny(Rejection reason, Denial denial) {
    const auto code = static_cast<std::uint16_t>(denial);
    return core::Result<void, CommandError>::err({reason, text_key(kDenialTexts, code).data(), code});
}

void record_relation(World& world, DynastyId a, DynastyId b, LogKind kind, std::uint16_t param = 0) {
    LogEntry entry;
    entry.date = world.today();
    entry.kind = kind;
    entry.a = a;
    entry.b = b;
    entry.param = param;
    (void)world.append_diplomacy_log(entry);
}

struct RelationUpdate {
    RelationRow relation;
    FavorRow favor;
    bool write_relation = false;
    bool write_favor = false;
};

RelationUpdate
plan_adjustment(const World& world, const DiplomacyRules& rules, const cmd::AdjustRelation& adjustment) {
    RelationUpdate update;
    const DynastyId a = adjustment.a;
    const DynastyId b = adjustment.b;
    const auto* relation = world.find_relation(a, b);
    const auto* favor = world.find_favor(a, b);
    update.relation = relation != nullptr ? *relation : RelationRow{a, b};
    update.favor = favor != nullptr ? *favor : FavorRow{a, b, 0, world.today()};
    if (relation == nullptr) {
        update.relation.trust = static_cast<std::uint8_t>(rules.trust_default);
        update.relation.created = world.today();
    }
    const int trust = update.relation.trust;
    const int count = update.favor.count;
    if (adjustment.trust_delta != 0) {
        update.relation.trust =
            static_cast<std::uint8_t>(std::clamp(trust + adjustment.trust_delta, 0, int{kMaxTrust}));
    }
    if (adjustment.favor_delta != 0) {
        // A lower balance limit stops new borrowing without writing off saved debt.
        const int limit = std::max(count, rules.limits_favors_owed_max);
        update.favor.count = static_cast<std::uint8_t>(std::clamp(count + adjustment.favor_delta, 0, limit));
    }
    update.write_favor = update.favor.count != count;
    update.write_relation = adjustment.reason != 0 || update.relation.trust != trust ||
                            (relation == nullptr && update.write_favor);
    return update;
}

std::int16_t
refreshed_value(const World& world, const DiplomacyRules& rules, const cmd::AdjustRelation& adjustment) {
    const auto reason = static_cast<RelationReason>(adjustment.reason);
    const auto* old = world.find_relation_mod(adjustment.a, adjustment.b, adjustment.reason);
    if (reason == RelationReason::Gift) {
        const int combined = adjustment.value + (old != nullptr ? mod_value(*old) : 0);
        return static_cast<std::int16_t>(std::clamp(combined, -kMaxOpinion, rules.gift_cap));
    }
    if (old != nullptr && adjustment.value < 0 &&
        (reason == RelationReason::Ingratitude || reason == RelationReason::TreatyBroken ||
         reason == RelationReason::Denounced || reason == RelationReason::FalseDenunciation)) {
        return static_cast<std::int16_t>(std::min<int>(adjustment.value, mod_value(*old)));
    }
    return adjustment.value;
}

void decay_modifiers(World& world, DynastyId a, DynastyId b) {
    std::array<std::uint16_t, kMaxModsPerRelation> expired{};
    std::size_t count = 0;
    for (RelationMod modifier : world.relation_mods(a, b)) {
        if (--modifier.months_left == 0) {
            expired[count++] = modifier.reason;
        } else {
            // Replacing an existing reason keeps its slot and does not invalidate this traversal.
            PAT_VERIFY(world.set_relation_mod(modifier));
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        PAT_VERIFY(world.remove_relation_mod(a, b, expired[i]));
    }
}

void decay_relation(World& world, const DiplomacyRules& rules, RelationRow row) {
    decay_modifiers(world, row.a, row.b);
    const std::int32_t trust = row.trust;
    if (has_active_treaty(world, row.a, row.b)) {
        if (trust < rules.trust_treaty_ceiling) {
            ++row.trust;
        }
    } else if (world.today().month() % 3 == 0) {
        row.trust =
            static_cast<std::uint8_t>(trust + (trust < rules.trust_default) - (trust > rules.trust_default));
    }

    const auto opinion = relation_opinion(world, rules, row.a, row.b);
    const bool was_feud = (row.flags & kRelationFeud) != 0;
    const bool feud = was_feud ? opinion < rules.opinion_feud_exit : opinion <= rules.opinion_feud_enter;
    if (feud != was_feud) {
        if (feud) {
            row.flags |= kRelationFeud;
        } else {
            row.flags &= ~kRelationFeud;
        }
        record_relation(world, row.a, row.b, feud ? LogKind::FeudOn : LogKind::FeudOff);
    }
    if (row.trust != trust || feud != was_feud) {
        PAT_VERIFY(world.set_relation(row));
    }
}

bool favor_expired(Date since, Date today, int term_months) {
    const auto begin = since.ymd();
    const auto end = today.ymd();
    const int months = (end.year - begin.year) * 12 + end.month - begin.month;
    const int day = std::min(begin.day, Date::days_in_month(end.year, end.month));
    return months > term_months || (months == term_months && end.day >= day);
}

class DecaySystem final : public System {
public:
    explicit DecaySystem(const DiplomacyRules& rules) : rules_(rules) {}

    [[nodiscard]] std::string_view name() const override { return kDecaySystemName; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& context) override {
        const Date today = context.date;
        if (!world.diplomacy_enabled() || today.day() > 28) {
            return;
        }
        for (const RelationRow row : world.diplomacy().relations) {
            if (is_monthly_slot(row.a.value(), today) && !world.dynasty_extinct(row.a) &&
                !world.dynasty_extinct(row.b)) {
                decay_relation(world, rules_, row);
            }
        }
        std::vector<std::pair<DynastyId, DynastyId>> expired;
        for (const FavorRow& row : world.diplomacy().favors) {
            if (is_monthly_slot(row.debtor.value(), today) &&
                favor_expired(row.since, today, rules_.favor_expiry_months)) {
                expired.push_back(row.key());
            }
        }
        for (const auto& [debtor, creditor] : expired) {
            PAT_VERIFY(world.remove_favor(debtor, creditor));
        }
        (void)world.drop_idle_relations(today, static_cast<std::uint8_t>(rules_.trust_default));
    }

private:
    const DiplomacyRules rules_;
};

}  // namespace

core::Result<void, CommandError> validate_adjust_relation(const World& world,
                                                          const DiplomacyRules& rules,
                                                          DynastyId actor,
                                                          const cmd::AdjustRelation& adjustment,
                                                          CommandSource source) {
    if (source == CommandSource::External || actor.valid()) {
        return deny(Rejection::NotAuthorized, Denial::SystemOnly);
    }
    if (!world.diplomacy_enabled()) {
        return deny(Rejection::InvalidState, Denial::Disabled);
    }
    if (adjustment.a == adjustment.b) {
        return deny(Rejection::InvalidArgument, Denial::SelfTarget);
    }
    if (!world.exists(adjustment.a) || !world.exists(adjustment.b) || world.dynasty_extinct(adjustment.a) ||
        world.dynasty_extinct(adjustment.b)) {
        return deny(Rejection::UnknownEntity, Denial::NoHouse);
    }
    const bool valid_modifier =
        adjustment.reason == 0
            ? adjustment.value == 0 && adjustment.months == 0
            : adjustment.reason >= kFirstRelationReason && adjustment.reason <= kLastRelationReason &&
                  adjustment.value >= -kMaxOpinion && adjustment.value <= kMaxOpinion &&
                  adjustment.months >= 1 && adjustment.months <= kMaxMonths;
    if (!valid_modifier) {
        return deny(Rejection::InvalidArgument, Denial::BadTerms);
    }
    const auto update = plan_adjustment(world, rules, adjustment);
    if (update.write_relation &&
        !world.can_set_relation(update.relation,
                                static_cast<std::size_t>(rules.limits_relations_per_house))) {
        return deny(Rejection::InvalidState, Denial::RelationLimit);
    }
    if (update.write_favor && update.favor.count != 0 && world.diplomacy().favors.size() >= kMaxFavorRows &&
        world.find_favor(adjustment.a, adjustment.b) == nullptr) {
        return deny(Rejection::InvalidState, Denial::FavorDebtFull);
    }
    return core::Result<void, CommandError>::ok();
}

void record_adjust_relation_rejection(World& world,
                                      const cmd::AdjustRelation& adjustment,
                                      const CommandError& error) {
    switch (static_cast<Denial>(error.code)) {
        case Denial::RelationLimit:
            record_relation(world, adjustment.a, adjustment.b, LogKind::RelationSkipped, adjustment.reason);
            break;
        case Denial::FavorDebtFull:
        case Denial::NoHouse:
            record_relation(world, adjustment.a, adjustment.b, LogKind::Void);
            break;
        default:
            break;
    }
}

void apply_adjust_relation(World& world,
                           const DiplomacyRules& rules,
                           DynastyId actor,
                           const cmd::AdjustRelation& adjustment) {
    const auto verdict = validate_adjust_relation(world, rules, actor, adjustment);
    if (!verdict) {
        record_adjust_relation_rejection(world, adjustment, verdict.error());
        return;
    }
    const auto update = plan_adjustment(world, rules, adjustment);
    if (update.write_relation) {
        PAT_VERIFY(
            world.set_relation(update.relation, static_cast<std::size_t>(rules.limits_relations_per_house)));
    }
    if (adjustment.reason != 0) {
        const auto value = refreshed_value(world, rules, adjustment);
        const RelationMod modifier{adjustment.a,
                                   adjustment.b,
                                   0,
                                   adjustment.reason,
                                   value,
                                   adjustment.months,
                                   adjustment.months,
                                   world.today()};
        PAT_VERIFY(
            world.set_relation_mod(modifier, static_cast<std::size_t>(rules.limits_mods_per_relation)));
    }
    if (update.write_favor) {
        if (update.favor.count == 0) {
            PAT_VERIFY(world.remove_favor(adjustment.a, adjustment.b));
        } else {
            PAT_VERIFY(world.set_favor(update.favor));
        }
    }
}

std::unique_ptr<System> make_decay_system(const DiplomacyRules& rules) {
    return std::make_unique<DecaySystem>(rules);
}

}  // namespace pat::sim::diplomacy
