#include "pat/sim/religion/council.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/religion/commands.hpp"
#include "pat/sim/system.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <numeric>

namespace pat::sim::religion {
namespace {

using Verdict = core::Result<void, CommandError>;
using Advance = cmd::AdvanceChurchHead;

constexpr std::int32_t kPoint = 100;
constexpr std::int32_t kMaxMetric = 100 * kPoint;
constexpr std::uint16_t kPressure = 21500;
constexpr std::uint16_t kConsent = 21550;
constexpr std::uint8_t kPostpone = 0;

bool council_form(HeadForm form) {
    return form == HeadForm::Patriarch || form == HeadForm::Synod;
}

bool emperor_present(const World& world) {
    const auto& realm = world.crisis().realm;
    return realm.enabled && world.is_alive(realm.emperor);
}

bool can_convene(const World& world, const ReligionRules& rules, Date date, CouncilPressure pressure) {
    const auto& church = world.religion().church;
    return church.head_form == HeadForm::Locum && church.council_stage == CouncilStage::None &&
           date >= church.council_ready && emperor_present(world) &&
           pressure.pressure_x100 >= rules.council_threshold * kPoint &&
           is_sane_date(date + rules.council_duration_days);
}

std::uint8_t vacant_outcome(const ChurchState& church, const ReligionRules& rules, Date decision_on) {
    return decision_on - church.council_opened > rules.council_lapse_days
               ? static_cast<std::uint8_t>(CouncilOutcome::Lapsed)
               : kPostpone;
}

CouncilOutcome rolled_outcome(HeadForm form, std::uint16_t p_pm, std::uint16_t roll) {
    if (roll >= p_pm)
        return CouncilOutcome::Vetoed;
    return form == HeadForm::Patriarch ? CouncilOutcome::Elected : CouncilOutcome::SynodEstablished;
}

void clear_council(ChurchState& church) {
    church.council_stage = CouncilStage::None;
    church.council_opened = church.council_due = kNoDate;
    church.council_pressure_x100 = church.council_support_x100 = 0;
}

void saturating_increment(std::uint32_t& value) {
    if (value != std::numeric_limits<std::uint32_t>::max())
        ++value;
}

void install_head(const World& world, ChurchState& church, const ReligionRules& rules, HeadForm form) {
    church.head_form = form;
    // Head keys follow the existing rel.head.* numeric form codes.
    church.head_key = static_cast<std::uint16_t>(form);
    church.head_since = world.today();
    if (form != HeadForm::Locum && church.agenda == ChurchAgenda::RestorePatriarchate) {
        church.agenda = agenda_after_council(world, church, rules);
        church.agenda_since = world.today();
    }
}

void write_church(World& world, const ChurchState& previous, const ChurchState& next) {
    PAT_VERIFY(world.set_church_state(next));
    if (previous.head_form != next.head_form) {
        (void)world.append_religion_log({0,
                                         kNoDate,
                                         LogKind::HeadChanged,
                                         0,
                                         static_cast<std::int32_t>(next.head_form),
                                         static_cast<std::int32_t>(previous.head_form)});
    }
    if (previous.agenda != next.agenda) {
        (void)world.append_religion_log({0,
                                         kNoDate,
                                         LogKind::AgendaChanged,
                                         0,
                                         static_cast<std::int32_t>(next.agenda),
                                         static_cast<std::int32_t>(previous.agenda)});
    }
}

void record_resolution(World& world, HeadForm form, CouncilOutcome outcome) {
    (void)world.append_religion_log({0,
                                     kNoDate,
                                     LogKind::CouncilResolved,
                                     0,
                                     static_cast<std::int32_t>(outcome),
                                     static_cast<std::int32_t>(form)});
}

void apply_outcome(ChurchState& church, const OutcomeRule& shifts) {
    church.authority_x100 = std::clamp(church.authority_x100 + shifts.authority * kPoint, 0, kMaxMetric);
    church.unity_x100 = std::clamp(church.unity_x100 + shifts.unity * kPoint, 0, kMaxMetric);
    church.dependence_x100 = std::clamp(church.dependence_x100 + shifts.dependence * kPoint, 0, kMaxMetric);
    church.veto_heat_x100 = std::clamp(church.veto_heat_x100 + shifts.veto_heat * kPoint, 0, kMaxMetric);
}

}  // namespace

CouncilPressure council_pressure(const ChurchState& church,
                                 const ReligionRules& rules,
                                 std::int32_t emperor_authority_x100,
                                 economy::Breakdown* explanation) {
    const auto patriarch =
        church.authority_x100 - rules.pressure_patriarch_authority_pivot * kPoint +
        economy::mul_permille(church.unity_x100 - rules.pressure_patriarch_unity_pivot * kPoint,
                              rules.pressure_patriarch_unity_pm) +
        economy::mul_permille(church.dependence_x100 - rules.pressure_patriarch_dependence_pivot * kPoint,
                              rules.pressure_patriarch_dependence_pm) +
        (church.agenda == ChurchAgenda::RestorePatriarchate ? rules.pressure_patriarch_agenda * kPoint : 0);
    const auto synod =
        church.dependence_x100 - rules.pressure_synod_dependence_pivot * kPoint +
        economy::mul_permille(rules.pressure_synod_authority_pivot * kPoint - church.authority_x100,
                              rules.pressure_synod_authority_pm) +
        economy::mul_permille(emperor_authority_x100 - rules.pressure_synod_emperor_pivot * kPoint,
                              rules.pressure_synod_emperor_pm);
    if (explanation != nullptr) {
        explanation->begin(kPressure, economy::Unit::Hundredths, patriarch + synod);
        explanation->add_term(economy::kRootNode, kPressure + 1, patriarch);
        explanation->add_term(economy::kRootNode, kPressure + 2, synod);
    }
    if (church.head_form != HeadForm::Locum || church.council_stage != CouncilStage::None)
        return {church.council_form, church.council_pressure_x100};

    const auto form = patriarch >= synod ? HeadForm::Patriarch : HeadForm::Synod;
    const auto drive = std::max(patriarch, synod);
    auto carried = static_cast<std::int64_t>(church.council_pressure_x100);
    if (form != church.council_form || drive <= 0)
        carried = economy::mul_permille(carried, rules.council_pressure_decay_pm);
    const auto pressure = std::min<std::int64_t>(carried + std::max<std::int64_t>(0, drive),
                                                 std::numeric_limits<std::int32_t>::max());
    return {form, static_cast<std::int32_t>(pressure)};
}

std::uint16_t emperor_church_consent_pm(const World& world,
                                        HeadForm form,
                                        const ReligionRules& rules,
                                        economy::Breakdown* explanation) {
    if (!council_form(form)) {
        if (explanation != nullptr)
            explanation->begin(kConsent, economy::Unit::Permille, 0);
        return 0;
    }

    const auto& church = world.religion().church;
    const auto& realm = world.crisis().realm;
    const auto& rule = rules.consent[form == HeadForm::Patriarch ? 0 : 1];
    const auto emperor_authority = realm.enabled ? realm.authority_x100 : 50 * kPoint;
    constexpr auto kPietyScale = core::Fixed32::one_raw;
    const auto piety =
        emperor_present(world) ? world.characters().piety[realm.emperor.index()].raw() : 50 * kPietyScale;
    auto piety_gap = piety - rule.piety_pivot * kPietyScale;
    if (rule.piety_one_sided)
        piety_gap = std::max(0, piety_gap);

    const std::array<std::int64_t, 6> terms = {
        rule.base,
        static_cast<std::int64_t>(emperor_authority - rule.emperor_pivot * kPoint) * rule.emperor_k / kPoint,
        static_cast<std::int64_t>(piety_gap) * rule.piety_k / kPietyScale,
        realm.enabled && realm.phase >= rules.church_crisis_phase ? rule.crisis : 0,
        static_cast<std::int64_t>(church.authority_x100 - rule.authority_pivot * kPoint) * rule.authority_k /
            kPoint,
        std::min<std::int64_t>(rule.support_cap,
                               static_cast<std::int64_t>(church.council_support_x100) * rule.support_k /
                                   kPoint),
    };
    const auto total = std::accumulate(terms.begin(), terms.end(), std::int64_t{0});
    const auto consent = std::clamp<std::int64_t>(total, rule.min_pm, rule.max_pm);
    if (explanation != nullptr) {
        explanation->begin(kConsent, economy::Unit::Permille, consent);
        for (std::size_t i = 0; i < terms.size(); ++i)
            explanation->add_term(economy::kRootNode, static_cast<std::uint16_t>(kConsent + 1 + i), terms[i]);
        if (consent != total)
            explanation->add_term(economy::kRootNode, kConsent + 7, consent - total);
    }
    return static_cast<std::uint16_t>(consent);
}

void convene_council(const World& world,
                     TickContext& context,
                     const ReligionRules& rules,
                     CouncilPressure pressure) {
    if (!can_convene(world, rules, context.date + 1, pressure))
        return;

    Advance command{.stage = Advance::kConvene, .form = static_cast<std::uint8_t>(pressure.form)};
    context.emit(Command{{}, command});
}

void council_transitions(World& world, TickContext& context, const ReligionRules& rules) {
    if (!world.religion_enabled())
        return;

    const auto& church = world.religion().church;
    if (church.council_stage != CouncilStage::Convened || context.date < church.council_due)
        return;

    Advance command{.stage = Advance::kResolve, .form = static_cast<std::uint8_t>(church.council_form)};
    if (!emperor_present(world)) {
        command.outcome = vacant_outcome(church, rules, context.date);
    } else {
        command.p_pm = emperor_church_consent_pm(world, church.council_form, rules);
        command.roll = static_cast<std::uint16_t>(world.rng().stream("religion.council").next_u64() % 1000U);
        command.outcome =
            static_cast<std::uint8_t>(rolled_outcome(church.council_form, command.p_pm, command.roll));
    }
    context.emit(Command{{}, command});
}

Verdict validate_council(const World& world, const Advance& command, const ReligionRules& rules) {
    const auto bad_value = [] { return deny(Denial::BadValue, Rejection::InvalidArgument); };
    const auto locked = [] { return deny(Denial::Locked, Rejection::InvalidState); };
    if (!world.religion_enabled())
        return deny(Denial::Disabled, Rejection::InvalidState);

    const auto& church = world.religion().church;
    const auto form = static_cast<HeadForm>(command.form);
    const auto today = world.today();
    if (command.stage == Advance::kSetHead) {
        if ((!council_form(form) && form != HeadForm::Locum) || command.p_pm != 0 || command.roll != 0 ||
            command.outcome != static_cast<std::uint8_t>(CouncilOutcome::EventSet))
            return bad_value();
        if (form == HeadForm::Locum && !is_sane_date(date_plus_months(today, rules.council_grace_months)))
            return bad_value();
        return Verdict::ok();
    }
    if (!council_form(form))
        return bad_value();

    if (command.stage == Advance::kConvene) {
        if (command.outcome != 0 || command.p_pm != 0 || command.roll != 0)
            return bad_value();
        if (church.council_form != form ||
            !can_convene(world, rules, today, {church.council_form, church.council_pressure_x100}))
            return locked();
        return Verdict::ok();
    }
    if (command.stage != Advance::kResolve)
        return bad_value();
    if (church.council_stage != CouncilStage::Convened || today < church.council_due ||
        church.council_form != form)
        return locked();

    const auto outcome = static_cast<CouncilOutcome>(command.outcome);
    if (command.outcome == kPostpone || outcome == CouncilOutcome::Lapsed) {
        // A system's recorded decision applies one day later. Also allow same-day internal execution.
        const auto decision_on = std::max(church.council_due, today - 1);
        if (command.p_pm != 0 || command.roll != 0 ||
            command.outcome != vacant_outcome(church, rules, decision_on))
            return bad_value();
        if (emperor_present(world))
            return locked();
        const auto next_date = command.outcome == kPostpone
                                   ? decision_on + rules.council_vacancy_delay_days
                                   : date_plus_months(today, rules.council_lapse_cooldown_months);
        return is_sane_date(next_date) ? Verdict::ok() : bad_value();
    }
    if (command.p_pm > 1000 || command.roll >= 1000 ||
        outcome != rolled_outcome(form, command.p_pm, command.roll))
        return bad_value();
    if (outcome == CouncilOutcome::Vetoed &&
        !is_sane_date(date_plus_months(today, rules.council_cooldown_months)))
        return bad_value();
    return Verdict::ok();
}

void apply_council(World& world, const Advance& command, const ReligionRules& rules) {
    const auto today = world.today();
    const auto previous = world.religion().church;
    auto church = previous;
    const auto form = static_cast<HeadForm>(command.form);
    if (command.stage == Advance::kConvene) {
        church.council_stage = CouncilStage::Convened;
        church.council_opened = today;
        church.council_due = today + rules.council_duration_days;
        church.council_pressure_x100 = church.council_support_x100 = 0;
        PAT_VERIFY(world.set_church_state(church));
        auto meta = world.religion().meta;
        saturating_increment(meta.councils);
        PAT_VERIFY(world.set_religion_meta(meta));
        // Clearing the contribution flag can remove sparse rows. Walk backwards to keep indices valid.
        for (auto i = world.religion().dynasties.size(); i > 0; --i) {
            auto house = world.religion().dynasties[i - 1];
            if (house.council_donated == 0)
                continue;
            house.council_donated = 0;
            PAT_VERIFY(world.set_dynasty_faith(house));
        }
        (void)world.append_religion_log(
            {0, kNoDate, LogKind::CouncilConvened, 0, static_cast<std::int32_t>(form), 0});
        return;
    }
    if (command.stage == Advance::kSetHead) {
        if (church.council_stage == CouncilStage::Convened)
            record_resolution(world, church.council_form, CouncilOutcome::EventSet);
        clear_council(church);
        church.council_ready =
            form == HeadForm::Locum ? date_plus_months(today, rules.council_grace_months) : kNoDate;
        install_head(world, church, rules, form);
        write_church(world, previous, church);
        return;
    }
    if (command.outcome == kPostpone) {
        church.council_due = std::max(church.council_due, today - 1) + rules.council_vacancy_delay_days;
        PAT_VERIFY(world.set_church_state(church));
        return;
    }

    clear_council(church);
    const auto outcome = static_cast<CouncilOutcome>(command.outcome);
    if (outcome == CouncilOutcome::Lapsed) {
        church.council_ready = date_plus_months(today, rules.council_lapse_cooldown_months);
    } else if (outcome == CouncilOutcome::Vetoed) {
        apply_outcome(church, rules.outcomes[form == HeadForm::Patriarch ? 2 : 3]);
        church.council_ready = date_plus_months(today, rules.council_cooldown_months);
        auto meta = world.religion().meta;
        saturating_increment(meta.vetoes);
        PAT_VERIFY(world.set_religion_meta(meta));
    } else {
        apply_outcome(church, rules.outcomes[form == HeadForm::Patriarch ? 0 : 1]);
        if (form == HeadForm::Patriarch)
            church.veto_heat_x100 = 0;
        church.council_ready = kNoDate;
        install_head(world, church, rules, form);
    }
    record_resolution(world, form, outcome);
    write_church(world, previous, church);
}

}  // namespace pat::sim::religion
