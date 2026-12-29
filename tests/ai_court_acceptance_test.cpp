#include "pat/content/campaign.hpp"
#include "pat/sim/ai/court_planner.hpp"
#include "pat/sim/ai/invariants.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/ai/utility.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/court/ai.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/game/query.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "ai_campaign_roster.hpp"

namespace {
using namespace pat;
using namespace pat::sim;
namespace runtime = pat::sim::ai::runtime;

bool acceptance_requested() {
    const auto* value = std::getenv("PAT_AI_COURT_ACCEPTANCE");
    return value != nullptr && std::string_view(value) == "1";
}

struct HouseResult {
    std::uint64_t emitted = 0, accepted = 0, rejected = 0;
    std::uint64_t won = 0, failed = 0, pending = 0, queued = 0;
    std::uint64_t withdrawn_voluntary = 0, withdrawn_candidate = 0, withdrawn_closed = 0;
    std::uint64_t gifts = 0, hires = 0, loans = 0;
    economy::Kopecks petition_gifts = 0, patronage_gifts = 0;
    economy::Kopecks expenses = 0, gifts_net = 0;
    economy::Kopecks initial_treasury = 0, final_treasury = 0;
    economy::Kopecks initial_debt = 0, final_debt = 0, peak_debt = 0;

    std::uint64_t decided() const { return won + failed; }
    std::uint64_t withdrawn() const { return withdrawn_voluntary + withdrawn_candidate + withdrawn_closed; }
};

struct Offer {
    DynastyId house;
    cmd::PetitionForOffice order;
};

struct Opening {
    Date opened = kNoDate;
    court::OfficeTypeId type = 0;
    bool overdue = false;
    int last_candidate = -1;
};

struct Series {
    std::map<DynastyId, HouseResult> houses;
    std::map<court::PetitionId, Offer> pending;
    std::map<court::VacancyId, Opening> claimed;
    std::map<std::pair<CommandType, Rejection>, std::uint64_t> rejected;
    std::map<std::uint16_t, std::uint64_t> planner_rejections;
    std::map<std::pair<std::uint16_t, std::uint16_t>, std::uint64_t> journal_rejections;
    std::uint64_t excluded_petitions = 0, bad_quotes = 0, bad_payments = 0, unexplained = 0;
    std::uint64_t explained = 0, missing_offers = 0, overdue_claimed = 0;
    std::uint64_t end_open = 0, end_overdue = 0, end_overdue_candidate = 0;
    std::uint64_t end_overdue_no_candidate = 0, end_overdue_unknown = 0;
    std::uint64_t expired_disgrace_days = 0, invariant_failures = 0;
    std::uint64_t passes = 0, complete_passes = 0, issued = 0, max_daily_passes = 0;
    std::uint64_t decision_day_passes = 0;
    std::vector<std::uint64_t> pass_day_ns, decision_day_ns;
    bool telemetry_ok = true;
};

void print_ratio(std::uint64_t won, std::uint64_t decided) {
    if (decided == 0)
        std::cout << "undefined";
    else
        std::cout << static_cast<double>(won) / static_cast<double>(decided);
}

bool court_choice(CommandType tag) {
    return tag == CommandType::PetitionForOffice || tag == CommandType::GiftToEmperor ||
           tag == CommandType::HireServant || tag == CommandType::FireServant;
}

void remember_claim(Series& result, const World& world, court::VacancyId id) {
    if (const auto* seat = world.find_court_vacancy(id))
        result.claimed.try_emplace(id, Opening{seat->opened, seat->type});
}

void observe_age(Series& result, Opening& opening, Date today, const CourtRules& rules) {
    const auto* office = rules.find_office(opening.type);
    if (!office)
        return;
    const int limit = rules.balance.relax_after_days + office->decision_delay_days +
                      rules.balance.postpone_days * rules.balance.max_postponements;
    if (today - opening.opened > limit && !opening.overdue) {
        opening.overdue = true;
        ++result.overdue_claimed;
    }
}

void observe_applied(Series& result,
                     std::span<const LoggedCommand> entries,
                     court::PetitionId next_petition,
                     const CourtRules& rules) {
    for (const auto& entry : entries) {
        const auto tag = type_of(entry.command);
        const auto found = result.houses.find(entry.command.actor);
        if (!entry.accepted()) {
            if (found != result.houses.end() && court_choice(tag)) {
                ++result.rejected[{tag, entry.outcome}];
                if (tag == CommandType::PetitionForOffice)
                    ++found->second.rejected;
            }
            continue;
        }
        if (const auto* bid = std::get_if<cmd::PetitionForOffice>(&entry.command.payload)) {
            // Correlate monotonic IDs with accepted log entries, including non-cohort submissions.
            // An offer can be submitted and consumed by the court within this same tick.
            const auto id = next_petition++;
            if (found == result.houses.end()) {
                ++result.excluded_petitions;
                continue;
            }
            auto& house = found->second;
            ++house.accepted;
            house.petition_gifts += bid->gift_kop;
            result.pending.emplace(id, Offer{entry.command.actor, *bid});
        } else if (const auto* withdrawal = std::get_if<cmd::WithdrawPetition>(&entry.command.payload)) {
            const auto offer = result.pending.find(withdrawal->petition);
            if (offer == result.pending.end())
                continue;
            auto& house = result.houses.at(offer->second.house);
            house.withdrawn_voluntary += withdrawal->reason == cmd::WithdrawPetition::kVoluntary;
            house.withdrawn_candidate += withdrawal->reason == cmd::WithdrawPetition::kCandidateLeft;
            house.withdrawn_closed += withdrawal->reason == cmd::WithdrawPetition::kVacancyClosed;
            result.pending.erase(offer);
        } else if (const auto* decision = std::get_if<cmd::DecideAppointment>(&entry.command.payload)) {
            const auto opening = result.claimed.find(decision->vacancy);
            if (opening != result.claimed.end()) {
                opening->second.last_candidate = decision->contenders.empty() ? 0 : 1;
                observe_age(result, opening->second, entry.date, rules);
            }
            // Postponed and NoCandidate decisions do not consume petitions. Only a final grant
            // belongs in the success-rate denominator; withdrawals are reported separately.
            if (decision->result != court::DecisionResult::Appointed)
                continue;
            for (auto offer = result.pending.begin(); offer != result.pending.end();) {
                if (offer->second.order.vacancy != decision->vacancy) {
                    ++offer;
                    continue;
                }
                const bool won = !decision->contenders.empty() &&
                                 decision->contenders.front().candidate == offer->second.order.candidate &&
                                 decision->contenders.front().dynasty == offer->second.house;
                auto& house = result.houses.at(offer->second.house);
                house.won += won;
                house.failed += !won;
                offer = result.pending.erase(offer);
            }
        } else if (found != result.houses.end()) {
            auto& house = found->second;
            if (const auto* gift = std::get_if<cmd::GiftToEmperor>(&entry.command.payload)) {
                ++house.gifts;
                house.patronage_gifts += gift->amount_kop;
            }
            house.hires += tag == CommandType::HireServant;
            house.loans += tag == CommandType::TakeLoan;
        }
        if (const auto* rejection = std::get_if<cmd::AgentCommandRejected>(&entry.command.payload))
            ++result.planner_rejections[rejection->denial];
    }
}

bool has_term(const ai::LogEntry& detail, std::uint16_t code, std::int32_t value) {
    return std::ranges::any_of(detail.top,
                               [&](const auto& term) { return term.code == code && term.value == value; });
}

bool explained_petition(std::span<const Command> commands,
                        DynastyId house,
                        const court::PetitionPlan& quote) {
    for (const auto& command : commands) {
        const auto* pass = std::get_if<cmd::AgentDeliberated>(&command.payload);
        if (!pass || pass->dynasty != house)
            continue;
        for (std::size_t i = 0; i + 1 < pass->log.size(); ++i) {
            const auto& receipt = pass->log[i];
            const auto& detail = pass->log[i + 1];
            if (receipt.outcome != ai::Outcome::Issued ||
                receipt.tag != static_cast<std::uint16_t>(CommandType::PetitionForOffice) ||
                receipt.object != ai::object_key(ai::ObjKind::Vacancy, quote.order.vacancy))
                continue;
            return receipt.reason != 0 && receipt.utility > 0 && detail.reason == 150 &&
                   detail.object == ai::object_key(ai::ObjKind::Person, quote.order.candidate.value()) &&
                   has_term(detail, ai::term::kPetitionGap, quote.gap) &&
                   has_term(
                       detail, ai::term::kPetitionGift, static_cast<std::int32_t>(quote.order.gift_kop)) &&
                   has_term(detail, ai::term::kPetitionInfluence, quote.order.influence_x100);
        }
    }
    return false;
}

std::pair<std::uint64_t, std::uint64_t>
observe_pending(Series& result, const Simulation& simulation, bool agents, const ai::AiRules& rules) {
    const auto& world = simulation.world();
    const auto content = simulation.installed_rules();
    const auto commands = simulation.pending_internal();
    std::uint64_t passes = 0, issued = 0;
    for (const auto& command : commands) {
        if (const auto* pass = std::get_if<cmd::AgentDeliberated>(&command.payload)) {
            ++passes;
            issued += pass->issued;
            result.complete_passes += pass->outcome == cmd::AgentPassOutcome::Complete;
            for (const auto& row : pass->log)
                if (row.outcome == ai::Outcome::Rejected)
                    ++result.journal_rejections[{row.tag, row.reason}];
        }
        const auto found = result.houses.find(command.actor);
        if (found == result.houses.end())
            continue;
        const ai::AiView view(world, command.actor, rules, nullptr, nullptr, &content);
        if (const auto* bid = std::get_if<cmd::PetitionForOffice>(&command.payload)) {
            ++found->second.emitted;
            remember_claim(result, world, bid->vacancy);
            const auto legal = validate(world, command, content, CommandSource::Internal);
            const auto quote = agents ? view.office_bid(bid->vacancy)
                                      : court::suggest_petition(world,
                                                                command.actor,
                                                                content,
                                                                bid->vacancy,
                                                                content.court->balance.ai_gift_permille);
            const bool valid_quote = legal && quote && quote->order == *bid &&
                                     quote->score >= content.court->balance.ai_min_utility &&
                                     (!agents || quote->remaining == 0);
            result.bad_quotes += !valid_quote;
            if (agents) {
                const bool explained = quote && explained_petition(commands, command.actor, *quote);
                result.explained += explained;
                result.unexplained += !explained;
            }
            result.bad_payments +=
                bid->gift_kop > 0 &&
                (economy::dynasty_debt(world, command.actor) != 0 ||
                 bid->gift_kop >
                     court::gift_amount(
                         world, command.actor, *content.court, content.court->balance.ai_gift_permille));
        } else if (const auto* gift = std::get_if<cmd::GiftToEmperor>(&command.payload)) {
            // Use the canonical quote and debt policy, rather than a second payment calculation.
            result.bad_payments += economy::dynasty_debt(world, command.actor) != 0 ||
                                   (agents && gift->amount_kop != view.emperor_gift());
        }
    }
    result.passes += passes;
    result.issued += issued;
    result.max_daily_passes = std::max(result.max_daily_passes, passes);
    return {passes, issued};
}

void add_statement(HouseResult& house, std::span<const economy::Kopecks> lines) {
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const auto code = economy::ledger_code_at(index);
        // Net expense lines include refunds; loan principal remains a separate debt observation.
        if (code >= economy::LedgerCode::Embezzlement && code <= economy::LedgerCode::EventExpense)
            house.expenses -= lines[index];
        if (code == economy::LedgerCode::GiftsBribes)
            house.gifts_net -= lines[index];
    }
}

void observe_finances(Series& result, const World& world, bool closed_month, bool final) {
    for (auto& [id, house] : result.houses) {
        house.final_treasury = world.treasury(economy::AccountRef::of(id));
        house.final_debt = economy::dynasty_debt(world, id);
        house.peak_debt = std::max(house.peak_debt, house.final_debt);
        const auto account = world.resolve_account(economy::AccountRef::of(id));
        if (!account)
            continue;
        if (closed_month)
            add_statement(house, world.economy().accounts.ring_lines(*account, 0));
        if (final)
            add_statement(house, world.economy().accounts.open_lines(*account));
    }
}

void print_series(std::uint64_t seed, bool agents, const Series& result) {
    const std::string_view mode = agents ? "planner" : "court.ai";
    for (const auto& [id, house] : result.houses) {
        std::cout << "ai_court_house seed=" << seed << " mode=" << mode << " house=" << id.value()
                  << " emitted=" << house.emitted << " accepted=" << house.accepted
                  << " rejected=" << house.rejected << " matured_won=" << house.won
                  << " matured_failed=" << house.failed << " decided=" << house.decided()
                  << " accepted_pending=" << house.pending << " queued_unapplied=" << house.queued
                  << " withdrawn_voluntary=" << house.withdrawn_voluntary
                  << " withdrawn_candidate_left=" << house.withdrawn_candidate
                  << " withdrawn_vacancy_closed=" << house.withdrawn_closed << " success_ratio=";
        print_ratio(house.won, house.decided());
        std::cout << " petition_gifts_kop=" << house.petition_gifts
                  << " patronage_gifts_kop=" << house.patronage_gifts << " patronage_gifts=" << house.gifts
                  << " hires=" << house.hires << " accepted_loans=" << house.loans
                  << " net_expenses_kop=" << house.expenses << " net_gifts_ledger_kop=" << house.gifts_net
                  << " treasury_initial=" << house.initial_treasury
                  << " treasury_final=" << house.final_treasury << " debt_initial=" << house.initial_debt
                  << " debt_final=" << house.final_debt << " debt_peak=" << house.peak_debt << '\n';
    }
    std::cout << "ai_court_acceptance seed=" << seed << " mode=" << mode
              << " interval=[1703-01-01,1723-01-01) calendar=Julian player=absent cohort="
              << result.houses.size() << " excluded_accepted_petitions=" << result.excluded_petitions
              << " bad_quotes=" << result.bad_quotes << " bad_payments=" << result.bad_payments
              << " explained=" << result.explained << " unexplained=" << result.unexplained
              << " missing_offers=" << result.missing_offers << " claimed_vacancies=" << result.claimed.size()
              << " overdue_claimed=" << result.overdue_claimed << " end_open_claimed=" << result.end_open
              << " end_overdue_claimed=" << result.end_overdue
              << " end_overdue_last_candidate=" << result.end_overdue_candidate
              << " end_overdue_last_no_candidate=" << result.end_overdue_no_candidate
              << " end_overdue_last_unknown=" << result.end_overdue_unknown
              << " expired_disgrace_days=" << result.expired_disgrace_days
              << " invariant_failures=" << result.invariant_failures << " passes=" << result.passes
              << " complete_passes=" << result.complete_passes << " issued=" << result.issued << '\n';
    for (const auto& [key, count] : result.rejected)
        std::cout << "ai_court_rejection seed=" << seed << " mode=" << mode
                  << " command=" << to_string(key.first) << " reason=" << to_string(key.second)
                  << " count=" << count << '\n';
    for (const auto& [denial, count] : result.planner_rejections)
        std::cout << "ai_court_planner_rejection seed=" << seed << " denial=" << denial << " count=" << count
                  << '\n';
    for (const auto& [key, count] : result.journal_rejections)
        std::cout << "ai_court_journal_rejection seed=" << seed << " tag=" << key.first
                  << " reason=" << key.second << " count=" << count << '\n';
}

Series run_series(const content::PreparedCampaign& prepared,
                  std::uint64_t seed,
                  bool agents,
                  std::span<const tools::CampaignAgent> roster,
                  const std::shared_ptr<const ai::AiRules>& rules) {
    auto world = prepared.world;
    REQUIRE_FALSE(game::player_dynasty(world).valid());
    REQUIRE(world.court().petitions.empty());
    Series result;
    for (const auto& row : roster) {
        auto& house = result.houses[row.order.dynasty];
        house.initial_treasury = world.treasury(economy::AccountRef::of(row.order.dynasty));
        house.initial_debt = economy::dynasty_debt(world, row.order.dynasty);
        house.peak_debt = house.initial_debt;
    }
    if (agents) {
        REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
        const CommandContent commands{.ai = rules.get()};
        for (const auto& row : roster) {
            const Command order{{}, row.order};
            REQUIRE(validate(world, order, commands));
            apply(world, order, commands);
        }
    } else {
        REQUIRE_FALSE(world.ai_enabled());
    }
    auto simulation = content::assemble_session(prepared.session, std::move(world));
    if (agents) {
        runtime::PlannerRegistry planners;
        REQUIRE(planners.add(std::make_unique<runtime::CourtPlanner>()));
        runtime::AgentRegistry registry;
        REQUIRE(registry.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
        ai::install_ai_systems(simulation, rules, std::move(registry));
    }
    const auto finish = Date::from_ymd(1723, 1, 1);
    const bool timed = agents && seed == 1;
    if (timed)
        REQUIRE(simulation.enable_telemetry(static_cast<std::size_t>(finish - simulation.world().today()) + 1)
                    .has_value());
    std::vector<std::pair<bool, bool>> active_days;
    int next_year = 1704;
    while (simulation.next_tick_date() < finish) {
        const auto begin = simulation.command_log().size();
        const auto next_petition = simulation.world().court().meta.next_petition_id;
        const auto month_before = simulation.world().economy().meta.open_month_start;
        (void)simulation.tick();
        const auto& current = simulation.world();
        observe_applied(result,
                        simulation.command_log().entries().subspan(begin),
                        next_petition,
                        *prepared.session.court_rules);
        const auto [passes, issued] = observe_pending(result, simulation, agents, *rules);
        if (timed) {
            active_days.emplace_back(passes != 0, issued != 0);
            if (issued != 0)
                result.decision_day_passes += passes;
        }
        observe_finances(result, current, month_before != current.economy().meta.open_month_start, false);
        for (auto& [id, opening] : result.claimed)
            if (current.find_court_vacancy(id))
                observe_age(result, opening, current.today(), *prepared.session.court_rules);
        result.expired_disgrace_days += std::ranges::any_of(
            current.court().disgraces, [&](const auto& row) { return row.until <= current.today(); });
        if (current.today().year() >= next_year) {
            ++next_year;
            result.invariant_failures += !current.check_invariants().empty();
            result.invariant_failures +=
                !check_court_invariants(current, *prepared.session.court_rules).empty();
            if (agents)
                result.invariant_failures += !ai::check_ai_invariants(current, *rules).empty();
        }
    }
    const auto& final = simulation.world();
    observe_finances(result, final, false, true);
    result.invariant_failures += !final.check_invariants().empty();
    result.invariant_failures += !check_court_invariants(final, *prepared.session.court_rules).empty();
    CHECK_FALSE(game::player_dynasty(final).valid());
    for (const auto& [id, offer] : result.pending) {
        ++result.houses.at(offer.house).pending;
        result.missing_offers += final.find_court_petition(id) == nullptr;
    }
    for (const auto& command : simulation.pending_internal())
        if (std::holds_alternative<cmd::PetitionForOffice>(command.payload) &&
            result.houses.contains(command.actor))
            ++result.houses.at(command.actor).queued;
    for (const auto& [id, opening] : result.claimed) {
        if (!final.find_court_vacancy(id))
            continue;
        ++result.end_open;
        if (!opening.overdue)
            continue;
        ++result.end_overdue;
        result.end_overdue_candidate += opening.last_candidate == 1;
        result.end_overdue_no_candidate += opening.last_candidate == 0;
        result.end_overdue_unknown += opening.last_candidate == -1;
    }
    if (timed) {
        const auto snapshot = simulation.telemetry()->snapshot(true);
        const auto metric = std::ranges::find(snapshot.metrics, "system.ai.run", &core::MetricSummary::name);
        result.telemetry_ok =
            metric != snapshot.metrics.end() && metric->history.size() == active_days.size();
        if (result.telemetry_ok) {
            for (std::size_t i = 0; i < active_days.size(); ++i) {
                if (active_days[i].first)
                    result.pass_day_ns.push_back(metric->history[i].duration_ns);
                if (active_days[i].second)
                    result.decision_day_ns.push_back(metric->history[i].duration_ns);
            }
        }
    }
    print_series(seed, agents, result);
    CHECK(result.bad_quotes == 0);
    CHECK(result.bad_payments == 0);
    CHECK(result.unexplained == 0);
    CHECK(result.missing_offers == 0);
    CHECK(result.expired_disgrace_days == 0);
    CHECK(result.invariant_failures == 0);
    if (agents) {
        CHECK(result.overdue_claimed == 0);
        CHECK(result.rejected.empty());
        CHECK(result.planner_rejections.empty());
        CHECK(result.journal_rejections.empty());
        CHECK(final.ai().meta.emit_rejected == 0);
        CHECK(ai::check_ai_invariants(final, *rules).empty());
        CHECK(result.passes > 0);
        CHECK(result.explained > 0);
    }
    for (const auto& [id, house] : result.houses) {
        CAPTURE(id.value());
        CHECK(house.emitted == house.accepted + house.rejected + house.queued);
        CHECK(house.accepted == house.decided() + house.withdrawn() + house.pending);
    }
    return result;
}

void print_timing(const Series& result) {
    constexpr std::uint64_t target = 500000;
    const auto passes = core::duration_distribution(result.pass_day_ns);
    const auto decisions = core::duration_distribution(result.decision_day_ns);
    const auto print = [&](std::string_view denominator,
                           const core::DurationDistribution& timing,
                           std::uint64_t sample_passes) {
        std::cout << "ai_court_timing seed=1 metric=system.ai.run denominator=" << denominator
                  << " samples=" << timing.samples << " mean_ns=" << timing.mean_ns
                  << " p95_ns=" << timing.p95_ns << " max_ns=" << timing.max_ns << " passes=" << sample_passes
                  << " complete_passes_total=" << result.complete_passes
                  << " issued_decisions_total=" << result.issued
                  << " max_simultaneous_passes=" << result.max_daily_passes
                  << " mean_ns_per_pass=" << (sample_passes == 0 ? 0 : timing.total_ns / sample_passes)
                  << " active_day_target_ns=" << target
                  << " target_met=" << (result.telemetry_ok && timing.samples > 0 && timing.mean_ns <= target)
                  << '\n';
    };
    print("days_with_passes", passes, result.passes);
    print("days_with_issued_decisions", decisions, result.decision_day_passes);
    CHECK(result.telemetry_ok);
    CHECK(passes.samples > 0);
    CHECK(decisions.samples > 0);
    CHECK(passes.mean_ns <= target);
    CHECK(decisions.mean_ns <= target);
}
}  // namespace

TEST_CASE("ai court acceptance: paired M1 twenty year court.ai and CourtPlanner series") {
    if (!acceptance_requested())
        return;
    const auto rules = std::make_shared<const ai::AiRules>(ai::AiRules::defaults());
    std::uint64_t baseline_won = 0, baseline_decided = 0, planner_won = 0, planner_decided = 0;
    for (std::uint64_t seed = 1; seed <= 10; ++seed) {
        auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, seed, std::nullopt, nullptr);
        REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
        REQUIRE(prepared.value().commands.empty());
        REQUIRE(prepared.value().session.court_rules != nullptr);
        REQUIRE(prepared.value().world.today() == Date::from_ymd(1703, 1, 1));
        const auto roster =
            tools::campaign_agents(prepared.value().world, *prepared.value().definition, *rules);
        REQUIRE(!roster.empty());
        const auto baseline = run_series(prepared.value(), seed, false, roster, rules);
        const auto planner = run_series(prepared.value(), seed, true, roster, rules);
        for (const auto& row : roster) {
            const auto& before = baseline.houses.at(row.order.dynasty);
            const auto& after = planner.houses.at(row.order.dynasty);
            baseline_won += before.won;
            baseline_decided += before.decided();
            planner_won += after.won;
            planner_decided += after.decided();
            std::cout << "ai_court_pair seed=" << seed << " house=" << row.order.dynasty.value()
                      << " key=" << row.key << " scored=" << row.scored << " court_ai_success=";
            print_ratio(before.won, before.decided());
            std::cout << " planner_success=";
            print_ratio(after.won, after.decided());
            std::cout << " court_ai_decided=" << before.decided() << " planner_decided=" << after.decided()
                      << '\n';
        }
        if (seed == 1)
            print_timing(planner);
    }
    const bool defined = baseline_decided > 0 && planner_decided > 0;
    const bool ratio_pass =
        defined && static_cast<long double>(planner_won) * static_cast<long double>(baseline_decided) >=
                       static_cast<long double>(baseline_won) * static_cast<long double>(planner_decided);
    std::cout
        << "ai_court_total worlds=10 years=20 seeds=1-10 denominator=decided_cohort_petitions court_ai_won="
        << baseline_won << " court_ai_decided=" << baseline_decided << " court_ai_success=";
    print_ratio(baseline_won, baseline_decided);
    std::cout << " planner_won=" << planner_won << " planner_decided=" << planner_decided
              << " planner_success=";
    print_ratio(planner_won, planner_decided);
    std::cout << " ratio_defined=" << defined << " ratio_pass=" << ratio_pass << std::endl;
    CHECK_MESSAGE(defined, "Both identical-house cohorts need matured offers; zero attempts are undefined.");
    CHECK_MESSAGE(ratio_pass,
                  "CourtPlanner's aggregate decided-petition success share must be at least court.ai's.");
}
