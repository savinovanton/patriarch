#include "ai_only.hpp"

#include "pat/content/ai_content.hpp"
#include "pat/content/campaign.hpp"
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/data/content_source.hpp"
#include "pat/sim/ai/army_planner.hpp"
#include "pat/sim/ai/court_planner.hpp"
#include "pat/sim/ai/dynasty_planner.hpp"
#include "pat/sim/ai/economy_planner.hpp"
#include "pat/sim/ai/political_planner.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/economy/tables.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "ai_campaign_roster.hpp"
#include "ai_command_digest.hpp"
#include "ai_statistics.hpp"
#include "campaign_statistics.hpp"

namespace pat::simcli {
namespace {
using namespace sim;
namespace runtime = sim::ai::runtime;

int failed(std::string_view message) {
    std::cerr << "simcli --ai-only: " << message << '\n';
    return 1;
}

Domain classify(CommandType tag) {
    using enum CommandType;
    switch (tag) {
        case SendMarriageEnvoy:
        case Betroth:
        case RespondMarriage:
        case WithdrawMarriageEnvoy:
        case SetEducation:
        case SetHeir:
            return Domain::Family;
        case PetitionForOffice:
        case GiftToEmperor:
        case HireServant:
        case FireServant:
        case AssignOffice:
            return Domain::Court;
        case StartPlot:
        case JoinPlot:
        case LeavePlot:
        case ContributeToPlot:
        case PressClaim:
        case SupportClaim:
        case WithdrawClaim:
        case Denounce:
        case ExecuteCoup:
            return Domain::Crisis;
        case SetTaxPolicy:
        case SetRecruitPolicy:
        case StartConstruction:
        case TakeLoan:
        case RepayLoan:
        case AssignProvinceAdministrator:
            return Domain::Economy;
        case RaiseArmy:
        case OrderMove:
        case OrderSiege:
        case AssignToFront:
        case RecallFromFront:
        case DisbandArmy:
        case MergeArmies:
        case SplitArmy:
        case AssignCommander:
            return Domain::Army;
        default:
            return Domain::Other;
    }
}

struct Watch {
    Date waiting_since = kNoDate;
    bool counted = false;
    bool bankrupt_this_year = false;
};

struct ActiveHouse {
    HouseRecord record;
    Watch watch;
};

using Roster = std::vector<ActiveHouse>;
ActiveHouse* lookup(Roster& houses, DynastyId id) {
    const auto it = std::ranges::find_if(
        houses, [id](const ActiveHouse& row) { return id.valid() && row.record.id == id.value(); });
    return it == houses.end() ? nullptr : &*it;
}

// Apply the approved manifest, not discovery-order ids or a synthetic agent on the crown.
Roster roster(const content::PreparedCampaign& start,
              const AiOnlyOptions& options,
              const content::CampaignChoice* player,
              std::uint64_t seed,
              const ai::AiRules& rules) {
    const auto profiles = tools::campaign_agents(
        start.world, *start.definition, rules, player ? std::string_view(player->house) : std::string_view{});
    Roster out;
    for (const auto& profile : profiles) {
        ActiveHouse row;
        auto& r = row.record;
        r.id = profile.order.dynasty.value();
        r.key = profile.key;
        r.autopilot = profile.order.mode == HouseAiMode::Autopilot;
        r.scored = profile.scored;
        // Freeze the comparison cohort at the opening. The M1 manifest scores all six houses,
        // while the four initially landed houses supply the approved balance sample.
        r.balance_cohort =
            profile.scored &&
            std::ranges::any_of(start.world.provinces_of(profile.order.dynasty), [&](ProvinceId province) {
                return start.world.economy().provinces.owner_kind[province.index()] ==
                       static_cast<std::uint8_t>(economy::OwnerKind::Dynasty);
            });
        r.honor_start = start.world.dynasties().honor[r.id];
        r.tax_start =
            economy::dynasty_tax_level(start.world, *start.session.economy_rules, profile.order.dynasty);
        r.tax_end = r.tax_start;
        r.debt_start_kop = economy::dynasty_debt(start.world, profile.order.dynasty);
        r.debt_peak_kop = r.debt_start_kop;
        r.archetype = static_cast<int>(profile.order.archetype);
        if (options.rotate)
            r.archetype = 1 + static_cast<int>((seed % ai::kLastArchetype + r.id) % ai::kLastArchetype);
        r.tier = profile.order.base_tier;
        out.push_back(std::move(row));
    }
    return out;
}

bool start_ai(Simulation& game,
              const AiOnlyOptions& options,
              std::span<const Command> opening,
              const Roster& houses,
              const std::shared_ptr<const ai::AiRules>& rules,
              const std::shared_ptr<ai::ScheduleCounters>& counters) {
    runtime::PlannerRegistry planners;
    if (!planners.add(std::make_unique<runtime::DynastyPlanner>()) ||
        !planners.add(std::make_unique<runtime::CourtPlanner>()) ||
        !planners.add(std::make_unique<runtime::PoliticalPlanner>()) ||
        !planners.add(std::make_unique<runtime::EconomyPlanner>()) ||
        (game.world().army_enabled() && !planners.add(std::make_unique<runtime::ArmyPlanner>())))
        return false;
    runtime::AgentRegistry agents;
    if (!agents.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))))
        return false;
    ai::install_ai_systems(game, rules, std::move(agents), counters);
    for (const auto& order : opening)
        if (!game.submit(order))
            return false;
    cmd::SetAiOptions setup;
    setup.difficulty = static_cast<ai::Difficulty>(options.difficulty);
    if (options.autopilot)
        setup.flags = ai::kAllowPlayerAutopilot;
    if (!game.submit({{}, setup}))
        return false;
    for (const auto& house : houses) {
        cmd::ConfigureAgent order;
        order.dynasty = DynastyId(house.record.id);
        order.archetype = static_cast<ai::Archetype>(house.record.archetype);
        order.base_tier = static_cast<std::uint8_t>(house.record.tier);
        if (house.record.autopilot)
            order.mode = HouseAiMode::Autopilot;
        if (!game.submit({{}, order}))
            return false;
    }
    return true;
}

void update_idle(ActiveHouse& house, Date day, bool useful_goal, bool issued) {
    auto& timer = house.watch;
    auto& row = house.record;
    if (issued || !useful_goal || row.extinct_day >= 0) {
        timer.waiting_since = kNoDate;
        timer.counted = false;
        return;
    }
    if (timer.waiting_since == kNoDate)
        timer.waiting_since = day;
    row.longest_idle_days = std::max(row.longest_idle_days, day - timer.waiting_since);
    // Compare calendar months. February and leap years matter to the strict "more than" boundary.
    if (!timer.counted && day > date_plus_months(timer.waiting_since, 6)) {
        ++row.stalled;
        timer.counted = true;
    }
}

// The sink appends the chosen domain orders just before their own AgentDeliberated receipt.
// Neither an order by the background systems nor a duplicated explanation can count as a decision.
bool observe_decisions(CampaignRecord& row,
                       Roster& houses,
                       const Simulation& game,
                       AiCommandDigest& digest,
                       const ai::AiRules& rules) {
    const auto& world = game.world();
    const auto pending = game.pending_internal();
    std::size_t next = 0;
    for (std::size_t i = 0; i < pending.size(); ++i) {
        const auto* receipt = std::get_if<cmd::AgentDeliberated>(&pending[i].payload);
        if (!receipt)
            continue;
        auto* house = lookup(houses, receipt->dynasty);
        if (!house || receipt->issued > i - next)
            return false;
        for (const auto& order : pending.subspan(i - receipt->issued, receipt->issued)) {
            if (order.actor != receipt->dynasty)
                return false;
            const auto tag = type_of(order);
            ++row.commands;
            ++house->record.commands;
            ++house->record.domains[static_cast<std::size_t>(classify(tag))];
            if (tag == CommandType::SendMarriageEnvoy)
                ++house->record.proposals;
            digest.append(world.today(), order);
        }
        next = i + 1;
        if (receipt->outcome == cmd::AgentPassOutcome::Complete || receipt->issued != 0) {
            const bool active = std::ranges::any_of(receipt->goals, [&](const auto& goal) {
                return (goal.flags & ai::kGoalCurrent) != 0 && goal.utility > rules.goals.min_utility;
            });
            update_idle(*house, world.today(), active, receipt->issued != 0);
        }
    }
    return true;
}

bool observe_marriages(CampaignRecord& row,
                       Roster& houses,
                       const World& world,
                       family::MarriageId& marriage,
                       family::NegotiationId& negotiation) {
    const auto& family = world.family();
    if (marriage > family.next_marriage_id || negotiation > family.next_negotiation_id)
        return false;
    for (; marriage < family.next_marriage_id; ++marriage) {
        const auto* record = world.find_family_marriage(marriage);
        if (!record || record->wedding != world.today())
            return false;
        ++row.weddings;
        for (auto& h : houses)
            if (record->groom_house == DynastyId(h.record.id) ||
                record->bride_house == DynastyId(h.record.id))
                ++h.record.weddings;
    }
    const auto player = game::player_dynasty(world);
    if (player.valid()) {
        int open = 0;
        for (const auto& proposal : family.negotiations) {
            if (proposal.initiator == player || family::negotiation_responder(proposal) != player)
                continue;
            ++open;
            if (proposal.id >= negotiation)
                ++row.player_proposals;
        }
        row.player_inbox_peak = std::max(row.player_inbox_peak, open);
    }
    negotiation = family.next_negotiation_id;
    return true;
}

// The last internal-command flush is not another day of taxable production.
struct EstateWindow {
    Date first_end;
    Date last_begin;
    std::uint32_t next_incident;
};

bool observe_estates(Roster& houses,
                     const World& world,
                     const economy::EconomyRules& rules,
                     EstateWindow& window) {
    const auto& state = world.economy();
    const auto today = world.today();
    for (auto& house : houses) {
        auto& row = house.record;
        const auto id = DynastyId(row.id);
        row.observe_finances(
            economy::dynasty_tax_level(world, rules, id), economy::dynasty_debt(world, id), true);
        if (today >= window.first_end && today < window.last_begin)
            continue;
        for (const auto province : world.provinces_of(id)) {
            const auto p = province.index();
            if (state.provinces.last_slot_date[p] != today)
                continue;
            const auto realized = state.provinces.income_last_month[p];
            if (today < window.first_end) {
                ++row.estate_slots_first_year;
                row.estate_income_first_year_kop =
                    economy::saturating_add(row.estate_income_first_year_kop, realized);
            }
            if (today >= window.last_begin) {
                ++row.estate_slots_last_year;
                row.estate_income_last_year_kop =
                    economy::saturating_add(row.estate_income_last_year_kop, realized);
            }
        }
    }
    const auto& log = state.incidents;
    const auto pending = state.meta.next_incident_seq - window.next_incident;
    if (pending > log.size())
        return false;
    for (std::size_t i = log.size() - pending; i < log.size(); ++i) {
        if (log.seq[i] != window.next_incident++)
            return false;
        auto* house = lookup(houses, log.dynasty[i]);
        if (!house)
            continue;
        auto& row = house->record;
        const auto kind = static_cast<economy::IncidentKind>(log.kind[i]);
        if (kind == economy::IncidentKind::Riot) {
            ++row.riots;
            if (row.tax_end > row.tax_start)
                ++row.riots_above_start_tax;
        } else if (kind == economy::IncidentKind::Uprising)
            ++row.uprisings;
    }
    return true;
}

void observe_houses(Roster& houses, const World& world, Date start) {
    for (auto& house : houses) {
        const auto id = DynastyId(house.record.id);
        auto& row = house.record;
        row.honor_end = world.dynasties().honor[id.index()];
        if (row.extinct_day < 0 && world.dynasty_extinct(id))
            row.extinct_day = world.today() - start;
        if (world.today() == anniversary_in_year(start, world.today().year()))
            house.watch.bankrupt_this_year = false;
        if (!house.watch.bankrupt_this_year && world.economy().dynasties.bankrupt[id.index()] != 0) {
            ++row.bankrupt_years;
            house.watch.bankrupt_this_year = true;
        }
        if (house.watch.waiting_since != kNoDate)
            update_idle(house, world.today(), true, false);
    }
}

bool sample_campaign(CampaignRecord& row,
                     Simulation& game,
                     Roster& houses,
                     Date start,
                     int years,
                     const economy::EconomyRules& economy_rules,
                     const ai::AiRules& rules,
                     const ai::ScheduleCounters& counters) {
    using tools::CrisisSample;
    CrisisSample crisis;
    AiCommandDigest digest;
    auto wedding = game.world().family().next_marriage_id;
    auto negotiation = game.world().family().next_negotiation_id;
    const auto finish = anniversary_in_year(start, start.year() + years);
    row.days = finish - start;
    EstateWindow estates{anniversary_in_year(start, start.year() + 1),
                         anniversary_in_year(start, finish.year() - 1),
                         game.world().economy().meta.next_incident_seq};
    std::size_t cursor = 0;
    // Each decision is observed on its issue date. The last tick commits the final pending
    // batch, so that a late command is never counted as a rejection just because the run stopped.
    for (int day = 0; day <= row.days; ++day) {
        const auto& report = game.tick();
        if (report.date != start + day || report.external_commands.rejected != 0 ||
            !game.world().ai_enabled())
            return false;
        const auto& world = game.world();
        const auto entries = game.command_log().entries();
        if (cursor > entries.size())
            return false;
        crisis.observe_commands(entries.subspan(cursor));
        cursor = entries.size();
        if (!crisis.observe(world.crisis(), day) ||
            !observe_marriages(row, houses, world, wedding, negotiation))
            return false;
        if (day == row.days)
            break;
        if (counters.date != world.today() || !observe_decisions(row, houses, game, digest, rules))
            return false;
        row.wu += counters.wu_used;
        row.wu_available += counters.wu_available;
        row.peak_wu = std::max(row.peak_wu, counters.wu_used);
        row.passes += counters.passes;
        row.partial += counters.partial;
        row.deadline_deferrals += counters.deferrals;
        row.overdue_days = std::max(row.overdue_days, counters.oldest_overdue_days);
        row.over_budget += counters.wu_used > counters.wu_available ? 1 : 0;
        if (!observe_estates(houses, world, economy_rules, estates))
            return false;
        observe_houses(houses, world, start);
    }
    const auto& world = game.world();
    const auto& meta = world.ai().meta;
    if (meta.passes != row.passes || meta.partial_passes != row.partial)
        return false;
    row.emit_rejected = meta.emit_rejected;
    row.race_rejected = observed_race_rejections(meta.race_rejected, game.pending_internal());
    row.command_hash = digest.value();
    row.first_window_day = crisis.first_window;
    row.plots = world.crisis().realm.next_plot_id - 1;
    row.denouncements = world.crisis().realm.next_denunciation_id - 1;
    row.coups = crisis.attempts;
    row.coups_won = crisis.success;
    row.coups_partial = crisis.partial;
    row.coups_failed = crisis.failed;
    row.plots_exposed = crisis.exposed;
    row.stability_zero_max_days = crisis.zero.longest;
    row.stability_full_max_days = crisis.full.longest;
    for (auto& house : houses) {
        const auto id = DynastyId(house.record.id);
        if (world.dynasty_extinct(id) && house.record.extinct_day < 0)
            house.record.extinct_day = row.days;
        house.record.honor_end = world.dynasties().honor[id.index()];
        house.record.observe_finances(
            economy::dynasty_tax_level(world, economy_rules, id), economy::dynasty_debt(world, id), false);
        row.houses.push_back(std::move(house.record));
    }
    return true;
}
}  // namespace

int run_ai_only(const AiOnlyOptions& options) {
    std::optional<std::vector<std::uint8_t>> baseline;
    if (options.baseline) {
        auto bytes = sim::read_file(*options.baseline);
        if (!bytes)
            return failed("cannot read the requested baseline");
        baseline = std::move(bytes).value();
    }
    const data::DirectorySource source(options.data_root);
    const auto catalog = sim::events::Catalog::standard();
    auto ai_data = content::load_ai_content(source, {}, &catalog);
    if (!ai_data)
        return failed(content::format_errors(ai_data.error()));
    const auto rules = std::make_shared<const ai::AiRules>(std::move(ai_data.value().rules));
    content::CampaignChoice player;
    if (options.autopilot) {
        if (options.player) {
            player.house = *options.player;
        } else {
            const auto manifest = content::load_scenario(source, content::kCampaignKey);
            if (!manifest || manifest.value().playable.empty())
                return failed("M1 has no playable dynasty for autopilot");
            player.house = manifest.value().playable.front();
        }
    }
    const auto* choice = options.autopilot ? &player : nullptr;
    std::vector<CampaignRecord> worlds;
    for (int i = 0; i < options.seeds; ++i) {
        CampaignRecord row;
        row.seed = options.first_seed + static_cast<std::uint64_t>(i);
        auto loaded = content::prepare_campaign(options.data_root, row.seed, options.map, choice);
        if (!loaded)
            return failed(loaded.error().message);
        auto& start = loaded.value();
        if (options.explain && options.explain->house && !start.world.exists(*options.explain->house))
            return failed("the requested house is absent from this world");
        row.content_hash = start.session.content_hash;
        row.rules_hash = rules->hash();
        if (!start.session.economy_rules || !start.world.economy_present())
            return failed("M1 estate decisions need the campaign economy");
        auto houses = roster(start, options, choice, row.seed, *rules);
        if (houses.empty())
            return failed("cannot bind the campaign agent roster");
        const auto first = start.world.today();
        auto campaign = content::assemble_session(start.session, std::move(start.world));
        auto counters = std::make_shared<ai::ScheduleCounters>();
        if (!start_ai(campaign, options, start.commands, houses, rules, counters))
            return failed("cannot install campaign orders and AI planners");
        if (!sample_campaign(
                row, campaign, houses, first, options.years, *start.session.economy_rules, *rules, *counters))
            return failed(
                std::format("inconsistent campaign, command receipts or counters for seed {} on day {}",
                            row.seed,
                            campaign.world().today() - first));
        if (options.explain) {
            // Explanations use the final bounded log. Keep the aggregate byte-identical on stdout.
            std::cerr << "ai decisions seed=" << row.seed << '\n'
                      << ai_report(campaign.world(), *options.explain, false);
        }
        worlds.push_back(std::move(row));
    }
    const auto report = render_ai_only(options, worlds);
#ifdef _WIN32
    (void)_setmode(_fileno(stdout), _O_BINARY);
#endif
    std::cout << report.text;
    if (!std::cout.flush())
        return failed("cannot write the AI report");
    bool matches = true;
    if (baseline) {
        const auto previous =
            std::string_view(reinterpret_cast<const char*>(baseline->data()), baseline->size());
        if (previous != report.text) {
            const auto first = std::ranges::mismatch(previous, report.text);
            std::cerr << "simcli --ai-only: recorded baseline differs at byte "
                      << first.in1 - previous.begin() << " (expected " << previous.size() << " bytes, got "
                      << report.text.size() << ")\n";
            matches = false;
        }
    }
    if (options.check_limits) {
        for (const auto& issue : report.violations)
            std::cerr << "simcli --ai-only: " << issue << '\n';
        matches = matches && report.violations.empty();
    }
    return matches ? 0 : 3;
}
}  // namespace pat::simcli
