#include "pat/sim/succession_regency.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/sim/succession_commands.hpp"
#include "pat/sim/system.hpp"
#include "pat/sim/traits.hpp"

#include <algorithm>
#include <limits>
#include <tuple>
#include <utility>
#include <vector>

namespace pat::sim {
namespace {

using cmd::RegencyEndReason;
using family::Regency;
using family::RegencyKind;
using Verdict = core::Result<void, CommandError>;

constexpr OpinionReason kOpinionReasonRegentDismissed = 204;
constexpr OpinionReason kOpinionReasonUsurped = 205;
constexpr std::int64_t kPointScale = core::Fixed32::one_raw;

Verdict reject(Rejection rejection, const char* detail, SuccessionDenial code = {}) {
    return Verdict::err({rejection, detail, static_cast<std::uint16_t>(code)});
}

CharacterId ward_for(const World& world, DynastyId dynasty) {
    const auto head = world.dynasties().head[dynasty.index()];
    return head.valid() ? head : world.family_caretaker(dynasty);
}

bool adult(const World& world, CharacterId character) {
    return world.today() >= adulthood_date(world.characters().birth_date[character.index()]);
}

bool is_widowed_mother(const World& world, CharacterId mother, CharacterId predecessor) {
    if (!world.is_archived(predecessor)) {
        return false;
    }
    const auto& people = world.characters();
    const auto* status = world.family_status(mother);
    const auto& former = people.ex_spouses[mother.index()];
    return status != nullptr && status->widowed_on == people.death_date[predecessor.index()] &&
           !people.spouse[mother.index()].valid() && std::ranges::find(former, predecessor) != former.end();
}

bool paternal_uncle(const World& world, CharacterId ward, CharacterId candidate) {
    const auto& people = world.characters();
    const auto father = people.father[ward.index()];
    if (!world.exists(father) || candidate == father || people.sex[candidate.index()] != Sex::Male) {
        return false;
    }
    const auto shares_parent = [&](const auto& parents) {
        const CharacterId parent = parents[father.index()];
        return parent.valid() && parent == parents[candidate.index()];
    };
    return shares_parent(people.father) || shares_parent(people.mother);
}

bool previously_dismissed(const World& world, const Regency& row) {
    return std::ranges::any_of(world.chronicle(row.dynasty), [&](const auto& entry) {
        return entry.kind == ChronicleKind::Note && entry.param == kNoteRegentDismissed &&
               entry.a == row.ward && entry.b == row.regent;
    });
}

Regency regency_row(const World& world, const cmd::AssignRegent& command) {
    Regency row;
    row.dynasty = command.dynasty;
    row.ward = command.ward;
    row.regent = command.regent;
    row.kind = command.kind;
    row.started = world.today();
    row.excluded = command.excluded;
    return row;
}

bool eligible_regent(const World& world, CharacterId predecessor, const Regency& row) {
    if (!world.can_set_family_regency(row) ||
        (row.regent.valid() && (previously_dismissed(world, row) ||
                                cooperation(world, row.regent, row.ward, CooperationKind::Regency).denial ==
                                    FeudDenial::FeudRefusal))) {
        return false;
    }
    switch (row.kind) {
        case RegencyKind::Mother:
            return is_widowed_mother(world, row.regent, predecessor);
        case RegencyKind::Guardian: {
            const auto* state = world.family_succession(row.dynasty);
            return state != nullptr && row.regent == state->guardian;
        }
        case RegencyKind::Uncle:
            return paternal_uncle(world, row.ward, row.regent);
        case RegencyKind::Council:
        case RegencyKind::Imperial:
            return true;
    }
    return false;
}

bool regent_is_foreign(const World& world, const Regency& row) {
    return world.characters().dynasty[row.regent.index()] != row.dynasty;
}

Date annual_check_due(const Regency& row) {
    return anniversary_in_year(row.started, row.started.year() + row.checks_done + 1);
}

core::Fixed32 ward_loyalty(const World& world, const Regency& row, CharacterId person) {
    const auto& people = world.characters();
    const auto house = people.dynasty[person.index()];
    if (world.exists(house) && world.dynasties().head[house.index()] == row.ward) {
        return people.loyalty_head[person.index()];
    }
    // #800: loyalty to a different head says nothing about this ward.
    return world.get_opinion(person, row.ward);
}

std::int64_t
trait_risk(const World& world, const SuccessionRules& rules, CharacterId regent, const TraitCatalog* traits) {
    std::int64_t total = 0;
    if (traits != nullptr) {
        for (const auto id : world.characters().traits[regent.index()]) {
            const auto* def = traits->find(id);
            if (def == nullptr) {
                continue;
            }
            const auto found = std::ranges::find(
                rules.regency_trait_risk, std::string_view{def->key}, &RegentTraitRisk::trait);
            if (found != rules.regency_trait_risk.end()) {
                total += found->permille;
            }
        }
    }
    return total;
}

class RegencySystem final : public System {
public:
    RegencySystem(std::shared_ptr<const SuccessionRules> rules, std::shared_ptr<const TraitCatalog> traits)
        : rules_(std::move(rules)), traits_(std::move(traits)) {}

    std::string_view name() const override { return "succession.regency"; }
    Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& context) override {
        for (const auto& row : world.family().regencies) {
            if (row.kind == RegencyKind::Imperial ||
                row.checks_done == std::numeric_limits<std::uint8_t>::max() ||
                annual_check_due(row) > world.today() || regency_end_due(world, row)) {
                continue;
            }
            const auto risk = regent_risk(world, *rules_, row, traits_.get());
            const auto roll = world.rng().stream("dynasty.regency").bounded(1000);
            context.emit({{},
                          cmd::RegencyCheck{row.dynasty,
                                            risk,
                                            static_cast<std::uint8_t>(roll < risk),
                                            row.regent,
                                            row.ward,
                                            static_cast<std::uint8_t>(regent_is_foreign(world, row)),
                                            row.checks_done}});
        }
    }

private:
    std::shared_ptr<const SuccessionRules> rules_;
    std::shared_ptr<const TraitCatalog> traits_;
};

}  // namespace

std::optional<cmd::AssignRegent>
choose_regent(const World& world, const SuccessionRules& rules, DynastyId dynasty, CharacterId excluded) {
    if (!world.dynasty_mode() || !world.exists(dynasty) || world.family_regency(dynasty) != nullptr) {
        return std::nullopt;
    }
    const auto ward = ward_for(world, dynasty);
    if (!world.is_alive(ward) || adult(world, ward)) {
        return std::nullopt;
    }
    const auto* dispute = world.family_dispute(dynasty);
    const auto predecessor =
        dispute != nullptr ? dispute->predecessor : succession_predecessor(world, dynasty);
    const auto& people = world.characters();
    auto eligible = [&](CharacterId candidate, RegencyKind kind) {
        return eligible_regent(
            world, predecessor, regency_row(world, {dynasty, ward, candidate, kind, excluded}));
    };
    const cmd::AssignRegent imperial{dynasty, ward, {}, RegencyKind::Imperial, excluded};
    for (const auto kind : rules.regent_priority) {
        CharacterId candidate;
        switch (kind) {
            case RegencyKind::Mother:
                candidate = people.mother[ward.index()];
                break;
            case RegencyKind::Guardian:
                if (const auto* state = world.family_succession(dynasty)) {
                    candidate = state->guardian;
                }
                break;
            case RegencyKind::Uncle:
                for (const CharacterId member : world.members_of(dynasty)) {
                    if (eligible(member, kind) &&
                        (!candidate.valid() ||
                         std::tuple{people.birth_date[member.index()], member} <
                             std::tuple{people.birth_date[candidate.index()], candidate})) {
                        candidate = member;
                    }
                }
                break;
            case RegencyKind::Council: {
                std::vector<CharacterId> candidates;
                for (const CharacterId member : world.members_of(dynasty)) {
                    if (eligible(member, kind)) {
                        candidates.push_back(member);
                    }
                }
                candidate = best_council_candidate(world, rules, dynasty, predecessor, candidates);
                break;
            }
            case RegencyKind::Imperial:
                return imperial;
        }
        if (candidate.valid() && eligible(candidate, kind)) {
            return cmd::AssignRegent{dynasty, ward, candidate, kind, excluded};
        }
    }
    return imperial;
}

std::optional<core::Fixed32> regent_loyalty(const World& world, const Regency& row) {
    if (row.kind == RegencyKind::Imperial || !world.exists(row.dynasty) || !world.is_alive(row.ward) ||
        !world.is_alive(row.regent)) {
        return std::nullopt;
    }
    return ward_loyalty(world, row, row.regent);
}

std::uint16_t regent_risk(const World& world,
                          const SuccessionRules& rules,
                          const Regency& row,
                          const TraitCatalog* traits,
                          economy::Breakdown* explain) {
    std::int64_t base = 0;
    std::int64_t pressure = 0;
    std::int64_t modifiers = 0;
    std::int64_t unity = 0;
    if (world.exists(row.dynasty) && world.is_alive(row.regent) && world.is_alive(row.ward)) {
        const auto& people = world.characters();
        const auto ambition = std::max(0, people.ambition[row.regent.index()].to_int());
        const auto loyalty = std::clamp(ward_loyalty(world, row, row.regent).to_int(), -100, 100);
        const auto disloyalty = (100 - loyalty) / 2;
        const auto age = age_years(people.birth_date[row.ward.index()], world.today());
        const auto health = people.health[row.ward.index()].to_int();
        const auto weakness = std::clamp((kComingOfAgeYears - age) * 5 + (100 - health) / 2, 0, 100);
        base = rules.regency_base_permille;
        pressure = std::int64_t{ambition} * disloyalty * weakness / std::max(1, rules.regency_divisor);
        modifiers = trait_risk(world, rules, row.regent, traits);
        unity = std::int64_t{50 - world.dynasties().unity[row.dynasty.index()].to_int()} *
                rules.regency_unity_weight;
    }
    const auto raw = base + pressure + modifiers + unity;
    const auto risk = std::clamp<std::int64_t>(raw, 0, std::min<std::uint16_t>(rules.regency_cap, 1000));
    if (explain != nullptr) {
        constexpr auto root = economy::kRootNode;
        explain->begin(succession_term::kRegencyRisk, economy::Unit::Permille, risk);
        explain->add_term(root, succession_term::kRegencyBase, base);
        explain->add_term(root, succession_term::kRegencyPressure, pressure);
        explain->add_term(root, succession_term::kRegencyTraits, modifiers);
        explain->add_term(root, succession_term::kRegencyUnity, unity);
        explain->add_remainder(root, succession_term::kRegencyClamp);
    }
    return static_cast<std::uint16_t>(risk);
}

RegentDismissalSupport regent_dismissal_support(const World& world,
                                                const SuccessionRules& rules,
                                                const Regency& row,
                                                economy::Breakdown* explain) {
    std::int64_t opinions = 0;
    std::int64_t loyalty = 0;
    const bool live_regent = world.is_alive(row.regent);
    if (live_regent) {
        for (const CharacterId member : world.members_of(row.dynasty)) {
            if (adult(world, member)) {
                opinions -= static_cast<std::int64_t>(world.get_opinion(member, row.regent).raw()) *
                            rules.dismiss_opinion_weight_permille / 1000;
                loyalty += static_cast<std::int64_t>(world.characters().loyalty_head[member.index()].raw()) *
                           rules.dismiss_loyalty_weight_permille / 1000;
            }
        }
    }
    const auto points = opinions + loyalty;
    if (explain != nullptr) {
        explain->begin(succession_term::kDismissalSupport, economy::Unit::Points, points);
        explain->add_term(economy::kRootNode, succession_term::kDismissalOpinions, opinions);
        explain->add_term(economy::kRootNode, succession_term::kDismissalLoyalty, loyalty);
    }
    return {points, live_regent && row.last_risk_permille >= rules.dismiss_risk_threshold};
}

std::optional<RegencyEndReason> regency_end_due(const World& world, const Regency& row) {
    if (adult(world, row.ward)) {
        return RegencyEndReason::Majority;
    }
    if (ward_for(world, row.dynasty) != row.ward) {
        return RegencyEndReason::WardChanged;
    }
    if (row.regent.valid() && !world.is_alive(row.regent)) {
        return RegencyEndReason::RegentDied;
    }
    return std::nullopt;
}

Verdict validate_regency_command(const World& world,
                                 const SuccessionRules&,
                                 DynastyId actor,
                                 const cmd::AssignRegent& command) {
    if (actor.valid()) {
        return reject(Rejection::NotAuthorized, "only the system may assign a regent");
    }
    if (!world.exists(command.dynasty) || world.family_regency(command.dynasty) != nullptr) {
        return reject(Rejection::InvalidState, "assignment requires a dynasty without a regency");
    }
    const auto* dispute = world.family_dispute(command.dynasty);
    const auto predecessor =
        dispute != nullptr ? dispute->predecessor : succession_predecessor(world, command.dynasty);
    if (!eligible_regent(world, predecessor, regency_row(world, command))) {
        return reject(Rejection::InvalidState, "regent or ward is not eligible");
    }
    return Verdict::ok();
}

Verdict validate_regency_command(const World& world,
                                 const SuccessionRules& rules,
                                 DynastyId actor,
                                 const cmd::DismissRegent& command) {
    if (actor.valid() && (command.reason != RegencyEndReason::Dismissed || actor != command.dynasty)) {
        return reject(Rejection::NotAuthorized,
                      "only the managing dynasty may request dismissal",
                      SuccessionDenial::NotYourHouse);
    }
    const auto* row = world.family_regency(command.dynasty);
    if (row == nullptr || (command.ward.valid() && command.ward != row->ward)) {
        return reject(
            Rejection::InvalidState, "the dynasty has no matching regency", SuccessionDenial::NoRegency);
    }
    if (command.reason == RegencyEndReason::Dismissed) {
        const auto support = regent_dismissal_support(world, rules, *row);
        if (world.is_alive(row->regent) && !regency_end_due(world, *row) &&
            (support.meets_risk_threshold ||
             support.points >= std::int64_t{rules.dismiss_support_threshold} * kPointScale)) {
            return Verdict::ok();
        }
        return reject(Rejection::InvalidState,
                      "insufficient support to dismiss the regent",
                      SuccessionDenial::NoSupport);
    }
    if (command.reason == RegencyEndReason::DisputeResolved) {
        const auto* dispute = world.family_dispute(command.dynasty);
        if (dispute != nullptr && dispute->resolve_by <= world.today()) {
            return Verdict::ok();
        }
        return reject(Rejection::InvalidState, "the dynasty dispute is not due for resolution");
    }
    if (regency_end_due(world, *row) != command.reason) {
        return reject(Rejection::InvalidState, "this regency is not due to end for the requested reason");
    }
    return Verdict::ok();
}

Verdict validate_regency_command(const World& world,
                                 const SuccessionRules&,
                                 DynastyId actor,
                                 const cmd::RegencyCheck& command) {
    if (actor.valid()) {
        return reject(Rejection::NotAuthorized, "only the system may check regency risk");
    }
    const auto* row = world.family_regency(command.dynasty);
    if (row == nullptr || row->kind == RegencyKind::Imperial || row->regent != command.regent ||
        row->ward != command.ward || regency_end_due(world, *row) ||
        row->checks_done != command.checks_done ||
        row->checks_done == std::numeric_limits<std::uint8_t>::max() ||
        annual_check_due(*row) > world.today()) {
        return reject(Rejection::InvalidState, "regency check is stale or is not due");
    }
    if (command.risk_permille > 1000 || command.usurp > 1 ||
        (command.usurp > 0 && command.risk_permille == 0) ||
        command.foreign != static_cast<std::uint8_t>(regent_is_foreign(world, *row))) {
        return reject(Rejection::InvalidArgument, "regency check outcome is invalid");
    }
    return Verdict::ok();
}

void end_regency(World& world, const Regency& row, std::int32_t note) {
    const auto [dynasty, ward, regent] = std::tuple{row.dynasty, row.ward, row.regent};
    PAT_VERIFY(world.clear_family_regency(dynasty));
    PAT_VERIFY(world.record_chronicle_note(dynasty, ward, regent, note));
}

void apply_regency_command(World& world, const SuccessionRules&, const cmd::AssignRegent& command) {
    PAT_VERIFY(world.set_family_regency(regency_row(world, command)));
    PAT_VERIFY(
        world.record_chronicle_note(command.dynasty, command.ward, command.regent, kNoteRegencyStarted));
}

void apply_regency_command(World& world, const SuccessionRules& rules, const cmd::DismissRegent& command) {
    const auto row = *world.family_regency(command.dynasty);
    end_regency(world, row);
    if (command.reason == RegencyEndReason::Dismissed) {
        world.add_honor(row.dynasty, -rules.dismiss_honor, kStandingReasonRegentDismissed);
        world.add_unity(
            row.dynasty, -core::Fixed32::from_int(rules.dismiss_unity), kStandingReasonRegentDismissed);
        PAT_VERIFY(world.add_opinion(row.regent,
                                     row.ward,
                                     -core::Fixed32::from_int(rules.dismiss_opinion),
                                     kOpinionReasonRegentDismissed));
        PAT_VERIFY(world.record_chronicle_note(row.dynasty, row.ward, row.regent, kNoteRegentDismissed));
    }
}

void apply_regency_command(World& world, const SuccessionRules& rules, const cmd::RegencyCheck& command) {
    auto row = *world.family_regency(command.dynasty);
    if (command.usurp != 0) {
        PAT_VERIFY(world.record_chronicle_note(row.dynasty, row.ward, row.regent, kNoteRegencyUsurpation));
        if (command.foreign == 0) {
            end_regency(world, row);
            (void)world.clear_family_dispute(row.dynasty);
            PAT_VERIFY(world.set_dynasty_head(row.dynasty, row.regent));
            world.add_honor(row.dynasty, -rules.usurpation_honor, kStandingReasonUsurpation);
            world.add_unity(
                row.dynasty, -core::Fixed32::from_int(rules.usurpation_unity), kStandingReasonUsurpation);
            for (const auto member : world.members_of(row.dynasty)) {
                if (member != row.regent) {
                    PAT_VERIFY(world.add_opinion(member,
                                                 row.regent,
                                                 -core::Fixed32::from_int(rules.usurpation_opinion),
                                                 kOpinionReasonUsurped));
                }
            }
            return;
        }
    }
    ++row.checks_done;
    row.last_risk_permille = command.risk_permille;
    PAT_VERIFY(world.set_family_regency(row));
}

std::unique_ptr<System> make_regency_system(std::shared_ptr<const SuccessionRules> rules,
                                            std::shared_ptr<const TraitCatalog> traits) {
    return std::make_unique<RegencySystem>(std::move(rules), std::move(traits));
}

}  // namespace pat::sim
