#include "pat/content/campaign.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/influence_rules.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace {
namespace sim = pat::sim;
namespace content = pat::content;

struct Finances {
    sim::economy::Kopecks treasury = 0;
    sim::economy::Kopecks debt = 0;
    std::int32_t influence = 0;
    bool operator==(const Finances&) const = default;
};

Finances finances(const sim::World& world, sim::DynastyId house) {
    return {world.treasury(sim::economy::AccountRef::of(house)),
            sim::economy::dynasty_debt(world, house),
            world.influence_x100(house)};
}

struct Opening {
    sim::court::OfficeTypeId type = 0;
    sim::Date opened = sim::kNoDate;
    sim::Date last_overdue_day = sim::kNoDate;
    bool calibration_late = false;
    bool overdue = false;
    // This is availability in the canonical decision, never a query against the later world.
    int last_decision_had_candidate = -1;
};

struct Report {
    std::uint64_t seed = 0;
    std::size_t days = 0, annual_checks = 0, court_bad_days = 0, world_bad_checks = 0;
    std::size_t state_mismatches = 0, command_mismatches = 0, pending_mismatches = 0;
    std::size_t decisions = 0, appointments = 0, decisions_without_candidate = 0;
    std::size_t calibration_late = 0, overdue_openings = 0, overdue_days = 0;
    std::size_t late_with_candidate = 0, late_without_candidate = 0, late_unfilled_with_candidate = 0;
    std::size_t end_overdue_with_candidate = 0, end_overdue_without_candidate = 0, end_overdue_unknown = 0;
    std::size_t unknown_decision_openings = 0, expired_disgrace_days = 0, disgrace_cap_violations = 0;
    std::size_t ai_offers = 0, paid_offers = 0, cap_violations = 0, stable_financial_audits = 0;
    std::size_t unaudited_finances = 0, financial_violations = 0, rejected_court_orders = 0;
    int max_vacancy_age = 0, max_disgrace_remaining = 0;
    sim::economy::Kopecks max_gift = 0;
    std::uint16_t max_push = 0;
    bool setup_ok = false, finish_ok = false, player_unbound = true;
    std::string first_issue;
    std::map<sim::court::VacancyId, Opening> openings;

    void note(std::string text) {
        if (!first_issue.empty())
            return;
        std::ranges::replace(text, '\n', ' ');
        std::ranges::replace(text, '\r', ' ');
        first_issue = std::move(text);
    }

    // C-11, court-model §12. Keep the raw age and every breach, including no-candidate vacancies.
    bool observe_age(Opening& opening, sim::Date today, const sim::CourtRules& rules) {
        const auto* office = rules.find_office(opening.type);
        if (!office)
            return false;  // The common court invariants report the missing type.
        const int age = today - opening.opened;
        max_vacancy_age = std::max(max_vacancy_age, age);
        // Track the tighter calibration target separately from the hard C-11 threshold.
        const int target = rules.balance.relax_after_days + office->decision_delay_days;
        if (age > target && !opening.calibration_late) {
            opening.calibration_late = true;
            ++calibration_late;
        }
        const int allowance = target + rules.balance.postpone_days * rules.balance.max_postponements;
        if (age <= allowance)
            return false;
        if (!opening.overdue) {
            opening.overdue = true;
            ++overdue_openings;
        }
        if (opening.last_overdue_day != today) {
            opening.last_overdue_day = today;
            ++overdue_days;
        }
        return true;
    }

    void remember_openings(const sim::World& world, const sim::CourtRules& rules) {
        for (const auto& vacancy : world.court().vacancies) {
            auto [entry, inserted] = openings.try_emplace(vacancy.id);
            if (inserted) {
                entry->second.type = vacancy.type;
                entry->second.opened = vacancy.opened;
            }
            (void)observe_age(entry->second, world.today(), rules);
        }
    }

    bool pass() const {
        return setup_ok && finish_ok && player_unbound && annual_checks == 20 && decisions > 0 &&
               ai_offers > 0 && court_bad_days == 0 && world_bad_checks == 0 && state_mismatches == 0 &&
               command_mismatches == 0 && pending_mismatches == 0 && overdue_openings == 0 &&
               unknown_decision_openings == 0 && expired_disgrace_days == 0 && disgrace_cap_violations == 0 &&
               cap_violations == 0 && financial_violations == 0;
    }

    void print() const {
        std::cout << "court20y seed=" << seed << " days=" << days << " annual=" << annual_checks
                  << " decisions=" << decisions << " appointed=" << appointments
                  << " no_candidate=" << decisions_without_candidate << " max_vacancy_age=" << max_vacancy_age
                  << " calibration_late=" << calibration_late << " overdue=" << overdue_openings
                  << " overdue_days=" << overdue_days << " age_pass=" << (overdue_openings == 0)
                  << " late_candidate=" << late_with_candidate
                  << " late_no_candidate=" << late_without_candidate
                  << " late_unfilled_candidate=" << late_unfilled_with_candidate
                  << " end_overdue_last_decision(candidate/no_candidate/unknown)="
                  << end_overdue_with_candidate << '/' << end_overdue_without_candidate << '/'
                  << end_overdue_unknown << " unknown_opening=" << unknown_decision_openings
                  << " court_bad_days=" << court_bad_days << " world_bad_checks=" << world_bad_checks
                  << " disgrace_expired_days=" << expired_disgrace_days
                  << " disgrace_cap_bad=" << disgrace_cap_violations
                  << " max_disgrace_remaining=" << max_disgrace_remaining << " ai_offers=" << ai_offers
                  << " paid=" << paid_offers << " max_gift=" << max_gift << " max_push=" << max_push
                  << " cap_bad=" << cap_violations << " stable_financial_audits=" << stable_financial_audits
                  << " finances_unaudited=" << unaudited_finances << " finances_bad=" << financial_violations
                  << " court_rejected=" << rejected_court_orders
                  << " mismatch(state/commands/pending)=" << state_mismatches << '/' << command_mismatches
                  << '/' << pending_mismatches << " result=" << (pass() ? "PASS" : "FAIL")
                  << " first_issue=" << std::quoted(first_issue) << '\n';
    }
};

void observe_orders(Report& report,
                    std::span<const sim::LoggedCommand> orders,
                    const sim::CourtRules& rules) {
    for (const auto& entry : orders) {
        const auto& payload = entry.command.payload;
        const bool court_order = std::holds_alternative<sim::cmd::DecideAppointment>(payload) ||
                                 std::holds_alternative<sim::cmd::PetitionForOffice>(payload) ||
                                 std::holds_alternative<sim::cmd::DismissOffice>(payload) ||
                                 std::holds_alternative<sim::cmd::EndDisgrace>(payload);
        if (!entry.accepted()) {
            report.rejected_court_orders += court_order;
            continue;
        }
        if (const auto* decision = std::get_if<sim::cmd::DecideAppointment>(&payload)) {
            ++report.decisions;
            report.appointments += decision->result == sim::court::DecisionResult::Appointed;
            const bool candidate = !decision->contenders.empty();
            report.decisions_without_candidate += !candidate;
            const auto found = report.openings.find(decision->vacancy);
            if (found == report.openings.end()) {
                ++report.unknown_decision_openings;
                report.note("canonical decision has no recorded opening date");
                continue;
            }
            auto& opening = found->second;
            opening.last_decision_had_candidate = candidate;
            if (report.observe_age(opening, entry.date, rules)) {
                report.late_with_candidate += candidate;
                report.late_without_candidate += !candidate;
                report.late_unfilled_with_candidate +=
                    candidate && decision->result != sim::court::DecisionResult::Appointed;
            }
        } else if (const auto* dismissal = std::get_if<sim::cmd::DismissOffice>(&payload)) {
            report.disgrace_cap_violations += dismissal->disgrace_days > rules.balance.disgrace_max_days;
        }
    }
}

void observe_finances(Report& report,
                      const sim::Simulation& simulation,
                      const std::map<sim::DynastyId, Finances>& before,
                      bool quiet_day) {
    const auto& world = simulation.world();
    const auto content = simulation.installed_rules();
    const auto& rules = *content.court;
    const auto& influence = sim::influence_rules(content);
    for (const auto& command : simulation.pending_internal()) {
        const auto* offer = std::get_if<sim::cmd::PetitionForOffice>(&command.payload);
        if (!offer)
            continue;
        ++report.ai_offers;
        report.paid_offers += offer->gift_kop > 0;
        report.max_gift = std::max(report.max_gift, offer->gift_kop);
        report.max_push = std::max(report.max_push, offer->influence_x100);
        if (offer->gift_kop < 0 || offer->gift_kop > rules.balance.ai_gift_cap_kop ||
            offer->gift_kop > rules.balance.gift_max_kop ||
            offer->influence_x100 > sim::petition_limit_x100(influence) ||
            (offer->flags & ~sim::court::kPetitionParty) != 0) {
            ++report.cap_violations;
            report.note("an emitted court AI petition exceeds an unconditional backing cap");
        }
        const auto found = before.find(command.actor);
        const auto after = finances(world, command.actor);
        // No post-tick balance is presented as an emission-time balance on a settlement or command
        // day. Those cases remain explicitly unaudited here; short unit tests cover the source quote.
        if (!quiet_day || found == before.end() || found->second != after) {
            ++report.unaudited_finances;
            continue;
        }
        ++report.stable_financial_audits;
        const auto share = sim::economy::mul_permille(after.treasury, rules.balance.ai_gift_permille);
        const bool bad_gift = offer->gift_kop > 0 &&
                              (after.debt != 0 || offer->gift_kop > share ||
                               !sim::court::can_pay_petition_gift(world, command.actor, offer->gift_kop));
        const bool bad_push =
            offer->influence_x100 > 0 &&
            sim::influence_shortfall(
                world, command.actor, offer->influence_x100 + influence.ai_reserve_x100) != 0;
        if (bad_gift || bad_push) {
            ++report.financial_violations;
            report.note("an AI backing payment violates an unchanged financial snapshot");
        }
    }
}
bool campaign_requested() {
    const auto* value = std::getenv("PAT_COURT_CAMPAIGN_20Y");
    return value && std::string_view(value) == "1";
}
}  // namespace

TEST_CASE("court campaign: twenty years of decisions in ten M1 worlds" *
          doctest::skip(!campaign_requested())) {
    std::size_t passed = 0, total_overdue = 0, total_overdue_days = 0;
    std::size_t total_late_candidate = 0, total_late_no_candidate = 0;
    pat::core::DurationDistribution ai_time;
    bool ai_metric_present = false;
    for (std::uint64_t seed = 1; seed <= 10; ++seed) {
        Report report;
        report.seed = seed;
        auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, seed, std::nullopt, nullptr);
        if (!prepared) {
            report.note(prepared.error().message);
            report.print();
            continue;
        }
        const auto& setup = prepared.value();
        report.setup_ok = setup.session.has_content && setup.session.campaign && setup.session.court_rules &&
                          setup.commands.empty() && !setup.world.game().setup.present &&
                          setup.world.economy_present() && setup.world.crisis().realm.enabled != 0;
        if (!report.setup_ok) {
            report.note("the prepared campaign is not the unbound full M1 court session");
            report.print();
            continue;
        }
        auto live = content::assemble_session(setup.session, setup.world);
        auto copy = content::assemble_session(setup.session, setup.world);
        const auto& rules = *setup.session.court_rules;
        const auto start = live.world().today();
        const auto finish = sim::anniversary_in_year(start, start.year() + 20);
        const auto ticks = static_cast<std::size_t>(finish - start) + 1;
        if (seed == 1) {
            const auto enabled = live.enable_telemetry(ticks);
            if (!enabled)
                report.note(enabled.error().message);
        }
        report.remember_openings(live.world(), rules);
        std::size_t live_checkpoint = 0, copy_checkpoint = 0;
        int next_year = start.year() + 1;
        for (std::size_t day = 0; day < ticks; ++day) {
            std::map<sim::DynastyId, Finances> before;
            for (std::uint32_t house = 0; house < live.world().dynasties().size(); ++house)
                before.emplace(sim::DynastyId(house), finances(live.world(), sim::DynastyId(house)));
            const auto offset = live.command_log().size();
            const auto& tick = live.tick();
            (void)copy.tick();
            ++report.days;
            const auto orders = live.command_log().entries().subspan(offset);
            observe_orders(report, orders, rules);
            report.remember_openings(live.world(), rules);
            const bool quiet_day =
                !tick.events.new_month && std::ranges::none_of(orders, &sim::LoggedCommand::accepted);
            observe_finances(report, live, before, quiet_day);
            const auto broken = sim::check_court_invariants(live.world(), rules);
            if (!broken.empty()) {
                ++report.court_bad_days;
                report.note(broken.front());
            }
            bool expired = false;
            for (const auto& row : live.world().court().disgraces) {
                const int remaining = row.until - live.world().today();
                report.max_disgrace_remaining = std::max(report.max_disgrace_remaining, remaining);
                expired |= remaining <= 0;
                report.disgrace_cap_violations += remaining > rules.balance.disgrace_max_days;
            }
            report.expired_disgrace_days += expired;
            if (live.world().today() >= sim::anniversary_in_year(start, next_year)) {
                ++report.annual_checks;
                ++next_year;
                report.state_mismatches += live.world().compute_hash() != copy.world().compute_hash();
                report.command_mismatches +=
                    !std::ranges::equal(live.command_log().entries().subspan(live_checkpoint),
                                        copy.command_log().entries().subspan(copy_checkpoint));
                report.pending_mismatches +=
                    !std::ranges::equal(live.pending_internal(), copy.pending_internal());
                live_checkpoint = live.command_log().size();
                copy_checkpoint = copy.command_log().size();
                const auto structural = live.world().check_invariants();
                if (!structural.empty()) {
                    ++report.world_bad_checks;
                    report.note(structural.front());
                }
                report.player_unbound &= !sim::game::player_dynasty(live.world()).valid();
            }
        }
        report.finish_ok = live.world().today() == finish && copy.world().today() == finish;
        for (const auto& vacancy : live.world().court().vacancies) {
            const auto& opening = report.openings.at(vacancy.id);
            if (!opening.overdue)
                continue;
            report.end_overdue_with_candidate += opening.last_decision_had_candidate == 1;
            report.end_overdue_without_candidate += opening.last_decision_had_candidate == 0;
            report.end_overdue_unknown += opening.last_decision_had_candidate == -1;
        }
        if (seed == 1) {
            const auto snapshot = live.telemetry_snapshot();
            if (snapshot) {
                const auto found =
                    std::ranges::find(snapshot->metrics, "system.court.ai", &pat::core::MetricSummary::name);
                if (found != snapshot->metrics.end()) {
                    ai_metric_present = true;
                    ai_time = found->active;
                }
            }
        }
        passed += report.pass();
        total_overdue += report.overdue_openings;
        total_overdue_days += report.overdue_days;
        total_late_candidate += report.late_with_candidate;
        total_late_no_candidate += report.late_without_candidate;
        report.print();
    }
    constexpr std::uint64_t one_ms = 1'000'000;
    const bool ai_time_pass = ai_metric_present && ai_time.samples > 0 && ai_time.mean_ns <= one_ms &&
                              ai_time.max_ns <= one_ms && ai_time.p95_ns <= one_ms;
    std::cout << "court20y total worlds=10 passed=" << passed << " overdue=" << total_overdue
              << " overdue_days=" << total_overdue_days << " late_candidate=" << total_late_candidate
              << " late_no_candidate=" << total_late_no_candidate
              << " system.court.ai active=" << ai_time.samples << std::fixed << std::setprecision(6)
              << " mean_ms=" << static_cast<double>(ai_time.mean_ns) / one_ms
              << " max_ms=" << static_cast<double>(ai_time.max_ns) / one_ms
              << " p95_ms=" << static_cast<double>(ai_time.p95_ns) / one_ms
              << " budget_ms=1 performance_pass=" << ai_time_pass
              << " result=" << (passed == 10 && ai_time_pass ? "PASS" : "FAIL") << std::endl;
    CHECK_MESSAGE(
        passed == 10,
        "The ten per-world court20y lines retain all violations, including vacancies without candidates.");
    CHECK_MESSAGE(ai_time_pass,
                  "The final court20y line reports the single active court.ai timing series against 1 ms.");
}
