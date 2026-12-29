#pragma once

#include "pat/sim/army/invariants.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/command_log.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>

#include "../src/sim/army/attrition_internal.hpp"
#include "../src/sim/army/battle_internal.hpp"
#include "army_command_target.hpp"

namespace pat::test::army {
namespace military = sim::army;

// Test-only, passive observer. Pass each tick's command-log suffix exactly once. Values are
// integer counts/sums; report consumers choose their denominators (including zero-sample worlds).
class Calibration {
public:
    Calibration(const military::ArmyRules& rules, const military::Routes* routes)
        : rules_(rules), routes_(routes) {}

    void initial(const sim::World& world) {
        latest_ = &world;
        today_ = world.today();
        next_army_ = world.army().meta.next_army_id;
        next_siege_ = world.army().meta.next_siege_id;
        for (const auto& unit : world.army().armies) {
            known_[unit.id] = {unit, true};
            if (unit.owner_kind == military::OwnerKind::Rebels) {
                rebels_[unit.id] = {unit.home, unit.raised_on};
                ++initial_rebels_;
            }
        }
        for (const auto& siege : world.army().sieges)
            sieges_[siege.id] = {siege.province, siege.started, has_artillery(world, siege)};
        if (world.economy_present()) {
            incident_cursor_ = world.economy().meta.next_incident_seq;
            const auto& incidents = world.economy().incidents;
            for (std::size_t n = 0; n < incidents.size(); ++n)
                if (incidents.kind[n] == static_cast<std::uint8_t>(sim::economy::IncidentKind::Uprising))
                    uprising_homes_[incidents.seq[n]] = incidents.province[n];
            ledger_cursor_ = world.economy().meta.open_month_start;
        }
        structural_initial_ = army_structure_errors(world);
        sample(world, false);
    }

    void day(const sim::World& world, std::span<const sim::LoggedCommand> entries) {
        latest_ = &world;
        today_ = world.today();
        ++days_;
        observe_incidents(world);
        for (const auto& entry : entries) {
            const auto& command = entry.command;
            if (choice(sim::type_of(command))) {
                const auto kind = command_owner(command);
                if (kind == military::OwnerKind::Crown || kind == military::OwnerKind::Dynasty) {
                    const auto index = kind == military::OwnerKind::Crown ? 0U : 1U;
                    ++orders_[index];
                    rejected_orders_[index] += !entry.accepted();
                }
            }
            if (!entry.accepted())
                continue;
            if (const auto* spawn = std::get_if<sim::cmd::SpawnInsurgents>(&command.payload)) {
                military::Army unit;
                unit.id = next_army_++;
                unit.home = unit.province = spawn->province;
                unit.raised_on = entry.date;
                unit.owner_kind = military::OwnerKind::Rebels;
                unit.tag = military::ArmyTag::Insurgents;
                unit.pos_kind = military::PosKind::InProvince;
                unit.comp = spawn->comp;
                known_[unit.id] = {unit, spawn->capture_fortress == 0};
                peak_armies_ = std::max(peak_armies_, known_.size());
                rebels_[unit.id] = {unit.home, unit.raised_on};
                ++spawns_;
                spawn_homes_.insert(unit.home);
                const auto incident = uprising_homes_.find(spawn->incident_seq);
                linked_spawns_ += incident != uprising_homes_.end() && incident->second == unit.home;
            } else if (const auto* raise = std::get_if<sim::cmd::RaiseArmy>(&command.payload)) {
                military::Army unit;
                unit.id = next_army_++;
                unit.owner_kind = raise->owner_kind;
                unit.owner = raise->dynasty;
                unit.tag = raise->tag;
                unit.comp = raise->comp;
                unit.home = unit.province = raise->province;
                unit.raised_on = entry.date;
                unit.pos_kind = military::PosKind::InProvince;
                known_[unit.id] = {unit, military::army_size(unit.comp) != 0};
                peak_armies_ = std::max(peak_armies_, known_.size());
            } else if (const auto* split = std::get_if<sim::cmd::SplitArmy>(&command.payload)) {
                const auto parent = known_.find(split->army);
                if (parent != known_.end()) {
                    auto child = parent->second;
                    child.unit.id = next_army_;
                    child.unit.comp = split->comp;
                    child.exact = true;
                    known_[next_army_] = child;
                    peak_armies_ = std::max(peak_armies_, known_.size());
                    if (parent->second.exact)
                        for (std::size_t k = 0; k < split->comp.size(); ++k)
                            parent->second.unit.comp[k] -= split->comp[k];
                }
                ++next_army_;
            } else if (const auto* merge = std::get_if<sim::cmd::MergeArmies>(&command.payload)) {
                if (auto into = known_.find(merge->into); into != known_.end())
                    into->second.exact = false;
                end_rebel(merge->from, entry.date, End::Unknown);
                known_.erase(merge->from);
            } else if (const auto* battle = std::get_if<sim::cmd::ResolveBattle>(&command.payload)) {
                if (!battle->report)
                    continue;
                const auto& report = *battle->report;
                if (report.kind == military::BattleKind::Assault) {
                    ++assaults_;  // AdvanceSiege commits these losses; do not count them twice.
                    continue;
                }
                ++battles_;
                for (std::size_t n = 0; n < report.sides.size(); ++n) {
                    const auto& side = report.sides[n];
                    battle_losses_[owner_index(side.owner_kind)] += military::army_size(side.losses);
                    auto at = known_.find(side.army);
                    if (at == known_.end())
                        continue;
                    at->second.unit.comp = side.comp_before;
                    at->second.exact = true;
                    at->second.unit = military::battle::aftermath(rules_, at->second.unit, report, n);
                    if (at->second.unit.pos_kind == military::PosKind::None) {
                        end_rebel(side.army, entry.date, End::Suppressed);
                        known_.erase(at);
                    }
                }
            } else if (const auto* attrition = std::get_if<sim::cmd::ApplyArmyAttrition>(&command.payload)) {
                for (const auto& loss : attrition->entries) {
                    const auto at = known_.find(loss.army);
                    const auto owner =
                        at == known_.end() ? military::OwnerKind::None : at->second.unit.owner_kind;
                    attrition_losses_[owner_index(owner)] += military::army_size(loss.loss);
                    if (!military::army_size(loss.loss))
                        continue;
                    if (at != known_.end() && at->second.exact) {
                        at->second.unit =
                            military::attrition::aftermath(rules_, at->second.unit, loss, attrition->reason);
                        if (at->second.unit.pos_kind == military::PosKind::None) {
                            end_rebel(loss.army, entry.date, End::Dissolved);
                            known_.erase(at);
                        }
                    }
                }
            } else if (const auto* disband = std::get_if<sim::cmd::DisbandArmy>(&command.payload)) {
                end_rebel(disband->army,
                          entry.date,
                          disband->reason == sim::cmd::ArmyDisbandReason::Defeated    ? End::Suppressed
                          : disband->reason == sim::cmd::ArmyDisbandReason::Dissolved ? End::Dissolved
                                                                                      : End::Unknown);
                known_.erase(disband->army);
            } else if (const auto* order = std::get_if<sim::cmd::OrderSiege>(&command.payload)) {
                if (order->mode == 1) {
                    const auto unit = known_.find(order->army);
                    const bool artillery = unit != known_.end() && unit->second.unit.comp[2] != 0;
                    const auto active = std::ranges::find_if(
                        sieges_, [&](const auto& row) { return row.second.province == order->province; });
                    if (active == sieges_.end())
                        sieges_[next_siege_++] = {order->province, entry.date, artillery};
                    else
                        active->second.artillery |= artillery;
                }
            } else if (const auto* siege = std::get_if<sim::cmd::AdvanceSiege>(&command.payload)) {
                siege_garrison_losses_ += siege->garrison_loss;
                for (const auto& loss : siege->losses) {
                    siege_besieger_losses_ += military::army_size(loss.loss);
                    if (auto at = known_.find(loss.army); at != known_.end() && at->second.exact) {
                        at->second.unit =
                            military::attrition::after_losses(rules_, at->second.unit, loss.loss);
                        if (at->second.unit.pos_kind == military::PosKind::None) {
                            end_rebel(loss.army, entry.date, End::Dissolved);
                            known_.erase(at);
                        }
                    }
                }
                if (siege->end_kind != sim::cmd::SiegeEnd::None) {
                    const bool victory = siege->end_kind == sim::cmd::SiegeEnd::Capitulation ||
                                         siege->end_kind == sim::cmd::SiegeEnd::Assault;
                    end_siege(siege->siege, entry.date, victory);
                }
            } else if (const auto* front = std::get_if<sim::cmd::SetFrontState>(&command.payload)) {
                if (front->front != military::kNorthFront)
                    continue;
                if (front->kind == sim::cmd::FrontStep::Monthly) {
                    ++front_months_;
                    if (front->state == military::FrontState::War) {
                        ++war_months_;
                        monthly_pressure_.add(front->pressure);
                        zero_.add(front->pressure == 0);
                        full_.add(front->pressure == 10000);
                    } else {
                        zero_.add(false);
                        full_.add(false);
                    }
                }
            }
        }
        for (auto& [id, life] : rebels_)
            if (life.end == End::Active && !world.find_army(id))
                end_rebel(id, today_, End::Unknown);
        std::erase_if(known_, [&](const auto& row) { return !world.find_army(row.first); });
        for (const auto& unit : world.army().armies) {
            known_[unit.id] = {unit, true};
            if (unit.owner_kind == military::OwnerKind::Rebels && !rebels_.contains(unit.id)) {
                rebels_[unit.id] = {unit.home, unit.raised_on};
                ++unlogged_rebels_;
            }
        }
        for (const auto& siege : world.army().sieges) {
            auto [at, inserted] = sieges_.try_emplace(siege.id, SiegeLife{siege.province, siege.started});
            (void)inserted;
            at->second.artillery |= has_artillery(world, siege);
        }
        for (auto at = sieges_.begin(); at != sieges_.end();) {
            const auto id = at->first;
            ++at;
            if (!world.find_siege(id))
                end_siege(id, today_, false);
        }
        next_army_ = world.army().meta.next_army_id;
        next_siege_ = world.army().meta.next_siege_id;
        observe_ledger(world);
        sample(world, true);
    }

    [[nodiscard]] std::string line(std::uint64_t seed) const {
        std::ostringstream out;
        out << "army_calibration seed=" << seed << " days=" << days_;
        const auto emit = [&](std::string_view key, auto value) { out << ' ' << key << '=' << value; };
        emit("uprising_incidents", uprisings_);
        emit("uprising_homes", incident_homes_.size());
        emit("spawned", spawns_);
        emit("spawn_homes", spawn_homes_.size());
        emit("spawn_uprising_linked", linked_spawns_);
        emit("spawn_unmatched", spawns_ - linked_spawns_);
        emit("initial_rebels", initial_rebels_);
        emit("unlogged_rebels", unlogged_rebels_);
        Range active;
        std::uint64_t suppressed = 0, dissolved = 0, unknown = 0;
        Range suppression_days, dissolution_days;
        for (const auto& [id, life] : rebels_) {
            (void)id;
            if (life.end == End::Active)
                active.add(std::max(0, today_ - life.raised));
            if (life.end == End::Suppressed) {
                ++suppressed;
                suppression_days.add(life.duration);
            }
            if (life.end == End::Dissolved) {
                ++dissolved;
                dissolution_days.add(life.duration);
            }
            unknown += life.end == End::Unknown;
        }
        emit("suppressed", suppressed);
        emit("dissolved", dissolved);
        emit("rebel_end_unknown", unknown);
        emit("active_rebels", active.samples);
        active.print(out, "active_rebel_days");
        suppression_days.print(out, "suppression_days");
        dissolution_days.print(out, "dissolution_days");
        emit("battles", battles_);
        emit("assaults", assaults_);
        for (std::size_t n = 0; n < 4; ++n) {
            constexpr std::array names{"unknown", "crown", "house", "rebel"};
            emit(std::string("battle_") + names[n] + "_losses", battle_losses_[n]);
            emit(std::string("attrition_") + names[n] + "_losses", attrition_losses_[n]);
        }
        emit("siege_besieger_losses", siege_besieger_losses_);
        emit("siege_garrison_losses", siege_garrison_losses_);
        emit("sieges_active", sieges_.size());
        emit("sieges_lifted", lifted_sieges_);
        // Successful siege durations use artillery present at any observed point. Active sieges
        // are censored observations and keep their ages separate from completed durations.
        siege_days_[0].print(out, "siege_no_artillery_days");
        siege_days_[1].print(out, "siege_artillery_days");
        std::array<Range, 2> active_siege_days;
        for (const auto& [id, life] : sieges_) {
            (void)id;
            active_siege_days[life.artillery ? 1 : 0].add(std::max(0, today_ - life.raised));
        }
        active_siege_days[0].print(out, "active_siege_no_artillery_days");
        active_siege_days[1].print(out, "active_siege_artillery_days");
        emit("peak_armies", peak_armies_);
        emit("army_limit", rules_.limits_world);
        emit("army_rule_error_days", rule_error_days_);
        emit("lost_army_days", lost_army_days_);
        emit("army_rule_initial_errors", rule_initial_errors_);
        emit("route_error_days", route_error_days_);
        emit("structural_initial_errors", structural_initial_);
        emit("structural_final_errors", latest_ ? army_structure_errors(*latest_) : 0);
        emit("front_months", front_months_);
        emit("war_months", war_months_);
        emit("war_days", war_days_);
        emit("pressure_changes", pressure_changes_);
        pressure_.print(out, "pressure_x100");
        monthly_pressure_.print(out, "war_month_pressure_x100");
        emit("war_zero_months", zero_.samples);
        emit("war_full_months", full_.samples);
        emit("war_zero_longest_months", zero_.longest);
        emit("war_full_longest_months", full_.longest);
        emit("war_zero_days", daily_zero_.samples);
        emit("war_full_days", daily_full_.samples);
        emit("war_zero_longest_days", daily_zero_.longest);
        emit("war_full_longest_days", daily_full_.longest);
        stability_.print(out, "stability_x100");
        fatigue_.print(out, "war_fatigue_x100");
        emit("ledger_months", ledger_months_);
        emit("crown_army105_kop", crown_army_);
        emit("crown_expenses_kop", crown_expenses_);
        emit("crown_orders", orders_[0]);
        emit("crown_rejected", rejected_orders_[0]);
        emit("house_orders", orders_[1]);
        emit("house_rejected", rejected_orders_[1]);
        return out.str();
    }

private:
    struct Range {
        std::uint64_t samples = 0;
        std::int64_t sum = 0, minimum = 0, maximum = 0;
        void add(std::int64_t value) {
            if (!samples)
                minimum = maximum = value;
            minimum = std::min(minimum, value);
            maximum = std::max(maximum, value);
            sum += value;
            ++samples;
        }
        void print(std::ostream& out, std::string_view prefix) const {
            out << ' ' << prefix << "_samples=" << samples << ' ' << prefix << "_sum=" << sum << ' ' << prefix
                << "_min=" << minimum << ' ' << prefix << "_max=" << maximum;
        }
    };
    struct Run {
        std::uint64_t samples = 0, current = 0, longest = 0;
        void add(bool match) {
            samples += match;
            current = match ? current + 1 : 0;
            longest = std::max(longest, current);
        }
    };
    enum class End { Active, Suppressed, Dissolved, Unknown };
    struct RebelLife {
        sim::ProvinceId home;
        sim::Date raised;
        End end = End::Active;
        std::int32_t duration = 0;
    };
    struct Known {
        military::Army unit;
        bool exact = false;
    };
    struct SiegeLife {
        sim::ProvinceId province;
        sim::Date raised;
        bool artillery = false;
    };

    static std::size_t owner_index(military::OwnerKind owner) {
        const auto index = static_cast<std::size_t>(owner);
        return index < 4 ? index : 0;
    }
    static bool choice(sim::CommandType type) {
        return type == sim::CommandType::OrderMove || type == sim::CommandType::OrderSiege ||
               type == sim::CommandType::AssignToFront || type == sim::CommandType::RecallFromFront ||
               type == sim::CommandType::RaiseArmy || type == sim::CommandType::DisbandArmy;
    }
    military::OwnerKind command_owner(const sim::Command& command) const {
        if (command.actor.valid())
            return military::OwnerKind::Dynasty;
        if (const auto* raise = std::get_if<sim::cmd::RaiseArmy>(&command.payload))
            return raise->owner_kind;
        const auto id = ordered_army(command);
        const auto at = known_.find(id);
        return at == known_.end() ? military::OwnerKind::None : at->second.unit.owner_kind;
    }
    static bool has_artillery(const sim::World& world, const military::Siege& siege) {
        return std::ranges::any_of(world.army().armies, [&](const auto& unit) {
            const auto* orders = world.find_army_orders(unit.id);
            return unit.side() == siege.side() && unit.province == siege.province && unit.comp[2] && orders &&
                   orders->count && orders->items[0].kind == military::OrderKind::Siege;
        });
    }
    void end_rebel(military::ArmyId id, sim::Date date, End end) {
        if (auto at = rebels_.find(id); at != rebels_.end() && at->second.end == End::Active) {
            at->second.end = end;
            at->second.duration = std::max(0, date - at->second.raised);
        }
    }
    void end_siege(military::SiegeId id, sim::Date date, bool victory) {
        if (const auto at = sieges_.find(id); at != sieges_.end()) {
            if (victory)
                siege_days_[at->second.artillery ? 1 : 0].add(std::max(0, date - at->second.raised));
            else
                ++lifted_sieges_;
            sieges_.erase(at);
        }
    }
    static std::size_t army_structure_errors(const sim::World& world) {
        const auto errors = world.check_invariants();
        return static_cast<std::size_t>(
            std::ranges::count_if(errors, [](const auto& error) { return error.starts_with("A-"); }));
    }
    void sample(const sim::World& world, bool day) {
        peak_armies_ = std::max(peak_armies_, world.army().armies.size());
        const auto errors = military::check_army_invariants(world, rules_, routes_);
        if (day) {
            rule_error_days_ += !errors.empty();
            lost_army_days_ +=
                std::ranges::any_of(errors, [](const auto& e) { return e.starts_with("A-3:"); });
            route_error_days_ +=
                std::ranges::any_of(errors, [](const auto& e) { return e.starts_with("A-8:"); });
        } else {
            rule_initial_errors_ = errors.size();
        }
        if (const auto* front = world.find_front(military::kNorthFront)) {
            if (day && pressure_.samples && previous_pressure_ != front->pressure_x100)
                ++pressure_changes_;
            pressure_.add(front->pressure_x100);
            previous_pressure_ = front->pressure_x100;
            war_days_ += day && front->state == military::FrontState::War;
            if (day) {
                daily_zero_.add(front->state == military::FrontState::War && front->pressure_x100 == 0);
                daily_full_.add(front->state == military::FrontState::War && front->pressure_x100 == 10000);
            }
        }
        if (world.crisis().realm.enabled) {
            stability_.add(world.crisis().realm.stability_x100);
            fatigue_.add(world.crisis().realm.war_fatigue_x100);
        }
    }
    void observe_incidents(const sim::World& world) {
        if (!world.economy_present())
            return;
        const auto& log = world.economy().incidents;
        for (std::size_t n = 0; n < log.size(); ++n)
            if (log.seq[n] >= incident_cursor_ &&
                log.kind[n] == static_cast<std::uint8_t>(sim::economy::IncidentKind::Uprising)) {
                ++uprisings_;
                incident_homes_.insert(log.province[n]);
                uprising_homes_[log.seq[n]] = log.province[n];
            }
        incident_cursor_ = world.economy().meta.next_incident_seq;
    }
    void observe_ledger(const sim::World& world) {
        if (!world.economy_present())
            return;
        const auto account = world.resolve_account(sim::economy::AccountRef::crown());
        if (!account)
            return;
        const auto& economy = world.economy();
        for (std::size_t n = 0; n < economy.meta.closed_months; ++n) {
            if (economy.accounts.ring_month_start(n) < ledger_cursor_)
                continue;
            ++ledger_months_;
            const auto lines = economy.accounts.ring_lines(*account, n);
            crown_army_ -= lines[*sim::economy::ledger_index(sim::economy::LedgerCode::ArmyUpkeep)];
            for (std::size_t k = 0; k < lines.size(); ++k) {
                const auto code = sim::economy::ledger_code_at(k);
                if (code >= sim::economy::LedgerCode::Embezzlement &&
                    code <= sim::economy::LedgerCode::EventExpense)
                    crown_expenses_ -= lines[k];
            }
        }
        ledger_cursor_ = economy.meta.open_month_start;
    }

    military::ArmyRules rules_;
    const military::Routes* routes_ = nullptr;
    const sim::World* latest_ = nullptr;
    sim::Date today_, ledger_cursor_;
    military::ArmyId next_army_ = 1;
    military::SiegeId next_siege_ = 1;
    std::uint32_t incident_cursor_ = 0;
    std::map<military::ArmyId, Known> known_;
    std::map<military::ArmyId, RebelLife> rebels_;
    std::map<military::SiegeId, SiegeLife> sieges_;
    std::map<std::uint32_t, sim::ProvinceId> uprising_homes_;
    std::set<sim::ProvinceId> incident_homes_, spawn_homes_;
    std::uint64_t days_ = 0, uprisings_ = 0, spawns_ = 0, linked_spawns_ = 0, initial_rebels_ = 0,
                  unlogged_rebels_ = 0;
    std::uint64_t battles_ = 0, assaults_ = 0, siege_garrison_losses_ = 0, siege_besieger_losses_ = 0,
                  lifted_sieges_ = 0;
    std::array<std::uint64_t, 4> battle_losses_{}, attrition_losses_{};
    std::array<std::uint64_t, 2> orders_{}, rejected_orders_{};
    std::array<Range, 2> siege_days_{};
    std::size_t peak_armies_ = 0, structural_initial_ = 0, rule_initial_errors_ = 0;
    std::uint64_t rule_error_days_ = 0, lost_army_days_ = 0, route_error_days_ = 0;
    std::uint64_t front_months_ = 0, war_months_ = 0, war_days_ = 0, pressure_changes_ = 0,
                  ledger_months_ = 0;
    std::int32_t previous_pressure_ = 0;
    std::int64_t crown_army_ = 0, crown_expenses_ = 0;
    Range pressure_, monthly_pressure_, stability_, fatigue_;
    Run zero_, full_, daily_zero_, daily_full_;
};

}  // namespace pat::test::army
