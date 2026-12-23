#include "pat/sim/relations_commands.hpp"

#include "pat/sim/conception.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/succession.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace pat::sim {
namespace {

using core::Fixed32;
constexpr OpinionReason kMediated = 50;
constexpr OpinionReason kReconciled = 51;
constexpr OpinionReason kGift = 52;
constexpr std::array<std::string_view, 13> kDenialKeys{"",
                                                       "relations.denial.not_dynasty_mode",
                                                       "relations.denial.not_member",
                                                       "relations.denial.same_character",
                                                       "relations.denial.not_adult",
                                                       "relations.denial.no_conflict",
                                                       "relations.denial.on_cooldown",
                                                       "relations.denial.feud_too_deep",
                                                       "relations.denial.not_enough_money",
                                                       "relations.denial.not_enough_influence",
                                                       "relations.denial.amount_too_small",
                                                       "relations.denial.feud_refusal",
                                                       "relations.denial.regency_forbids"};

const RelationsRules& relations_rules(const CommandContent& content) {
    static const auto defaults = RelationsRules::defaults();
    return content.relations == nullptr ? defaults : *content.relations;
}

const InfluenceRules& influence_rules(const CommandContent& content) {
    static const auto defaults = InfluenceRules::defaults();
    return content.influence == nullptr ? defaults : *content.influence;
}

FeudDenial member_denial(const World& world, DynastyId actor, CharacterId member) {
    if (!world.dynasty_mode()) {
        return FeudDenial::NotDynastyMode;
    }
    if (!world.exists(actor) || !world.is_alive(member) ||
        world.characters().dynasty[member.index()] != actor) {
        return FeudDenial::NotMember;
    }
    if (adulthood_date(world.characters().birth_date[member.index()]) > world.today()) {
        return FeudDenial::NotAdult;
    }
    return FeudDenial::None;
}

template <typename Preview>
bool require_member(Preview& preview, const World& world, DynastyId actor, CharacterId member) {
    const auto denial = member_denial(world, actor, member);
    if (denial != FeudDenial::None) {
        preview.denials.push_back(denial);
        return false;
    }
    return true;
}

template <typename Preview>
bool require_acting_head(Preview& preview, const World& world, DynastyId actor) {
    // The existing authority resolver includes an appointed mother from another house.
    preview.head = family_acting_head(world, actor);
    const auto denial = !world.is_alive(preview.head) ? FeudDenial::NotMember
                        : adulthood_date(world.characters().birth_date[preview.head.index()]) > world.today()
                            ? FeudDenial::NotAdult
                            : FeudDenial::None;
    if (denial != FeudDenial::None) {
        preview.denials.push_back(denial);
        return false;
    }
    return true;
}

template <typename Preview>
void payment(Preview& preview, const World& world, DynastyId actor, FeudPayment pay) {
    const auto account = economy::AccountRef::of(actor);
    preview.money_shortfall =
        std::max<std::int64_t>(0, economy::saturating_sub(preview.cost_kop, world.treasury(account)));
    const bool money_ok =
        economy::can_afford(world, account, preview.cost_kop) &&
        world.preview_money_posting(account, economy::LedgerCode::GiftsBribes, -preview.cost_kop) ==
            -preview.cost_kop;
    preview.influence_shortfall_x100 = influence_shortfall(world, actor, preview.cost_influence_x100);
    if (pay == FeudPayment::Money && !money_ok) {
        preview.denials.push_back(FeudDenial::NotEnoughMoney);
    } else if (pay == FeudPayment::Influence && preview.influence_shortfall_x100 != 0) {
        preview.denials.push_back(FeudDenial::NotEnoughInfluence);
    }
    preview.allowed = preview.denials.empty();
}

void pay(World& world,
         DynastyId actor,
         FeudPayment payment,
         std::int64_t kop,
         std::int32_t influence,
         InfluenceReason reason) {
    if (payment == FeudPayment::Money) {
        PAT_VERIFY(world.post_money(economy::AccountRef::of(actor), economy::LedgerCode::GiftsBribes, -kop) ==
                   -kop);
    } else if (influence != 0) {
        PAT_VERIFY(world.add_influence(actor, -influence, reason) == -influence);
    }
}

core::Result<void, CommandError> verdict(std::span<const FeudDenial> denials) {
    if (denials.empty()) {
        return core::Result<void, CommandError>::ok();
    }
    const auto denial = denials.front();
    return core::Result<void, CommandError>::err(
        {Rejection::InvalidState, feud_denial_key(denial).data(), static_cast<std::uint16_t>(denial)});
}

bool known_payment(FeudPayment pay) {
    return pay == FeudPayment::Money || pay == FeudPayment::Influence;
}

Fixed32 gift_points(std::int64_t amount, std::int64_t unit, int points, int maximum) {
    // Clamp before multiplication: an untrusted command amount can be INT64_MAX.
    const auto bounded = std::min(amount, static_cast<std::int64_t>(maximum) * unit);
    return std::min(Fixed32::from_ratio(bounded * points, unit), Fixed32::from_int(maximum));
}

}  // namespace

std::string_view feud_denial_key(FeudDenial denial) noexcept {
    const auto code = static_cast<std::size_t>(denial);
    return code < kDenialKeys.size() ? kDenialKeys[code] : "";
}

MediationPreview preview_mediation(const World& world,
                                   DynastyId actor,
                                   const cmd::MediateFeud& command,
                                   const CommandContent& content) {
    MediationPreview result;
    if (!known_payment(command.pay) ||
        (command.mode != FeudMediationMode::Soften && command.mode != FeudMediationMode::Reconcile)) {
        return result;
    }
    if (!require_member(result, world, actor, command.a) ||
        !require_member(result, world, actor, command.b)) {
        return result;
    }
    if (command.a == command.b) {
        result.denials.push_back(FeudDenial::SameCharacter);
        return result;
    }
    if (!require_acting_head(result, world, actor)) {
        return result;
    }
    const auto* pair = world.feud_pair(command.a, command.b);
    if (pair == nullptr || pair->effective_level() == FeudLevel::None) {
        result.denials.push_back(FeudDenial::NoConflict);
        return result;
    }
    const bool reconcile = command.mode == FeudMediationMode::Reconcile;
    if (pair->mediation_ready != kNoDate && pair->mediation_ready > world.today()) {
        result.denials.push_back(FeudDenial::OnCooldown);
    }
    if (reconcile && pair->effective_level() == FeudLevel::Feud) {
        result.denials.push_back(FeudDenial::FeudTooDeep);
    }
    const auto& rules = relations_rules(content);
    const auto& influence = influence_rules(content);
    const auto& mediation = rules.mediation;
    const bool head_party = result.head == command.a || result.head == command.b;
    const auto level = static_cast<std::int32_t>(pair->effective_level());
    result.cost_kop = economy::mul_permille(
        economy::saturating_mul(reconcile ? mediation.reconcile_cost_kop : mediation.cost_kop, level),
        head_party ? mediation.head_party_cost_permille : 1000);
    result.cost_influence_x100 = static_cast<std::int32_t>(
        economy::mul_permille(static_cast<std::int64_t>(reconcile ? influence.reconcile_per_level_x100
                                                                  : influence.soften_per_level_x100) *
                                  level,
                              head_party ? influence.head_party_permille : 1000));
    const auto& people = world.characters();
    result.power =
        mediation_power(rules,
                        {people.skills[result.head.index()][static_cast<std::size_t>(Skill::Diplomacy)],
                         world.get_opinion(command.a, result.head),
                         world.get_opinion(command.b, result.head),
                         people.traits[result.head.index()],
                         pair->effective_level(),
                         world.today(),
                         pair->since,
                         head_party},
                        &result.explanation);
    const auto ab = world.get_opinion(command.a, command.b);
    const auto ba = world.get_opinion(command.b, command.a);
    const auto step = [&](Fixed32 opinion) {
        return reconcile ? std::max(Fixed32{}, Fixed32::from_int(mediation.reconcile_floor) - opinion)
               : opinion < Fixed32{} ? mediation_delta(rules, result.power)
                                     : Fixed32{};
    };
    result.delta_ab = step(ab);
    result.delta_ba = step(ba);
    result.level_ab = feud_level_for(ab + result.delta_ab, world.feud_level(command.a, command.b), rules);
    result.level_ba = feud_level_for(ba + result.delta_ba, world.feud_level(command.b, command.a), rules);
    result.cooldown_until = clamp_feud_date(
        world.today() + (reconcile ? mediation.reconcile_cooldown_days : mediation.cooldown_days),
        world.today());
    result.truce_until =
        reconcile ? clamp_feud_date(date_plus_months(world.today(), rules.truce_months), world.today())
                  : pair->truce_until;
    if (reconcile) {
        result.unity_delta = std::min(Fixed32::from_int(rules.reconcile_unity),
                                      Fixed32::from_int(100) - world.dynasties().unity[actor.index()]);
    }
    payment(result, world, actor, command.pay);
    return result;
}

GiftPreview preview_gift(const World& world,
                         DynastyId actor,
                         const cmd::GiftToMember& command,
                         const CommandContent& content) {
    GiftPreview result;
    if (!known_payment(command.pay)) {
        return result;
    }
    if (!require_member(result, world, actor, command.recipient)) {
        return result;
    }
    if (!require_acting_head(result, world, actor)) {
        return result;
    }
    if (result.head == command.recipient) {
        result.denials.push_back(FeudDenial::SameCharacter);
        return result;
    }
    const auto& rules = relations_rules(content);
    const auto& influence = influence_rules(content);
    const bool money = command.pay == FeudPayment::Money;
    if (command.amount < (money ? rules.gift.min_kop : influence.gift_min_x100)) {
        result.denials.push_back(FeudDenial::AmountTooSmall);
        return result;
    }
    result.cost_kop = money ? command.amount : economy::saturating_mul(command.amount, 10);
    const auto influence_cost = money ? command.amount / 10 : command.amount;
    result.cost_influence_x100 = static_cast<std::int32_t>(
        std::min<std::int64_t>(influence_cost, std::numeric_limits<std::int32_t>::max()));
    const auto delta = gift_points(command.amount,
                                   money ? 1000 : 100,
                                   money ? rules.gift.points_per_1000_kop : influence.gift_points_per_point,
                                   money ? rules.gift.max_per_gift : influence.gift_max_per_gift);
    const auto cap = Fixed32::from_int(rules.gift.reason_cap);
    result.enemy = relations::strongest_enemy(world, command.recipient);
    result.delta_head = relations::cause_delta(world, command.recipient, result.head, kGift, delta, cap);
    result.delta_enemy =
        relations::cause_delta(world, command.recipient, result.enemy, kGift, delta / 2, cap);
    // When the head is also the strongest enemy, both grants share the same source cap.
    if (result.enemy == result.head) {
        const auto combined =
            relations::cause_delta(world, command.recipient, result.head, kGift, delta + delta / 2, cap);
        result.delta_enemy = combined - result.delta_head;
    }
    result.changes = {OpinionChange{result.head, result.delta_head, kGift},
                      OpinionChange{result.enemy, result.delta_enemy, kGift}};
    const auto projected = world.preview_opinion_changes(command.recipient, result.changes);
    const auto after = [&](CharacterId target) {
        const auto row = std::ranges::find(projected, target, &OpinionEntry::target);
        return row == projected.end() ? Fixed32{} : row->total();
    };
    result.delta_head = after(result.head) - world.get_opinion(command.recipient, result.head);
    result.delta_enemy = result.enemy == result.head
                             ? Fixed32{}
                             : after(result.enemy) - world.get_opinion(command.recipient, result.enemy);
    payment(result, world, actor, command.pay);
    return result;
}

core::Result<void, CommandError> validate_relations_command(const World& world,
                                                            DynastyId actor,
                                                            const cmd::MediateFeud& command,
                                                            const CommandContent& content) {
    if (!known_payment(command.pay) ||
        (command.mode != FeudMediationMode::Soften && command.mode != FeudMediationMode::Reconcile)) {
        return core::Result<void, CommandError>::err(
            {Rejection::InvalidArgument, "invalid mediation mode or payment"});
    }
    return verdict(preview_mediation(world, actor, command, content).denials);
}

core::Result<void, CommandError> validate_relations_command(const World& world,
                                                            DynastyId actor,
                                                            const cmd::GiftToMember& command,
                                                            const CommandContent& content) {
    if (!known_payment(command.pay)) {
        return core::Result<void, CommandError>::err({Rejection::InvalidArgument, "invalid gift payment"});
    }
    return verdict(preview_gift(world, actor, command, content).denials);
}

CharacterId apply_relations_command(World& world,
                                    DynastyId actor,
                                    const cmd::MediateFeud& command,
                                    const CommandContent& content) {
    const auto result = preview_mediation(world, actor, command, content);
    PAT_ASSERT(result.allowed, "mediation must be validated against the same state");
    const bool reconcile = command.mode == FeudMediationMode::Reconcile;
    pay(world,
        actor,
        command.pay,
        result.cost_kop,
        result.cost_influence_x100,
        reconcile ? InfluenceReason::MediationReconcile : InfluenceReason::MediationSoften);
    PAT_VERIFY(world.add_opinion(command.a, command.b, result.delta_ab, reconcile ? kReconciled : kMediated));
    PAT_VERIFY(world.add_opinion(command.b, command.a, result.delta_ba, reconcile ? kReconciled : kMediated));
    PAT_VERIFY(world.set_mediation_ready(command.a, command.b, result.cooldown_until));
    PAT_VERIFY(world.mark_feud_dirty(command.a, command.b));
    if (reconcile) {
        PAT_VERIFY(world.begin_truce(command.a, command.b, result.truce_until));
        PAT_VERIFY(world.reconcile_feud(command.a, command.b));
        // Use the ordinary standing command so the reason and clamped change share its implementation.
        apply(world,
              Command{{}, cmd::AdjustUnity{actor, result.unity_delta, kStandingReasonReconciliation}},
              content);
        PAT_VERIFY(world.record_chronicle_note(actor, command.a, command.b, kNoteReconciled));
    }
    return result.head;
}

void apply_relations_command(World& world,
                             DynastyId actor,
                             const cmd::GiftToMember& command,
                             const CommandContent& content) {
    const auto result = preview_gift(world, actor, command, content);
    PAT_ASSERT(result.allowed, "gift must be validated against the same state");
    const auto& rules = relations_rules(content);
    std::vector<CharacterId> prior;
    // Like other favours, gifts remember the benefits still represented in world state.
    // This memory ends when the established opinion modifier decays or is cancelled.
    for (const auto member : world.members_of(actor)) {
        const auto sources = world.opinion_sources(member, result.head);
        if (std::ranges::any_of(sources, [](const OpinionSource& source) {
                return source.reason == kGift && source.value > Fixed32{};
            })) {
            prior.push_back(member);
        }
    }
    pay(world,
        actor,
        command.pay,
        result.cost_kop,
        result.cost_influence_x100,
        InfluenceReason::GiftToMember);
    for (const auto& change : result.changes) {
        if (change.target.valid()) {
            PAT_VERIFY(world.add_opinion(command.recipient, change.target, change.delta, change.reason));
        }
    }
    (void)world.mark_feud_dirty(command.recipient, result.head);
    if (result.enemy.valid()) {
        (void)world.mark_feud_dirty(command.recipient, result.enemy);
    }
    relations::apply_favouritism(world,
                                 rules,
                                 result.head,
                                 command.recipient,
                                 prior,
                                 result.cost_kop < rules.causes.favouritism_full_gift_kop
                                     ? rules.causes.favouritism_small_gift_permille
                                     : 1000);
}

}  // namespace pat::sim
