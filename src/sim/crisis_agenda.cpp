#include "pat/core/assert.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/crisis/agenda.hpp"
#include "pat/sim/crisis/agenda_economy.hpp"
#include "pat/sim/crisis/emperor.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/system.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace pat::sim::crisis {
namespace {

const AgendaItem* find_item(const Realm& realm, ProjectKind kind) noexcept {
    const auto it = std::ranges::find(realm.agenda, static_cast<std::uint8_t>(kind), &AgendaItem::project);
    return it == realm.agenda.end() ? nullptr : &*it;
}

bool already_chosen(const Realm& realm, Date date) {
    return realm.agenda_date != kNoDate && court_month(realm.agenda_date) >= court_month(date);
}

std::int16_t project_noise(World& world, const CrisisBalance& balance) {
    // One raw draw for all three projects, even if the configured spread is zero.
    const auto draw = world.rng().stream("crisis.emperor", 0).next_u32();
    const auto span = static_cast<std::uint32_t>(2 * balance.projects_noise_max + 1);
    const auto bucket = static_cast<std::int32_t>((std::uint64_t{draw} * span) >> 32U);
    return static_cast<std::int16_t>(bucket - balance.projects_noise_max);
}

void consider_heir(const World& world, TickContext& context) {
    const auto house = world.crisis().realm.throne_house;
    if (!world.exists(house) || world.dynasties().succession_law[house.index()] != SuccessionLaw::Appointment)
        return;
    if (const auto* row = world.family_succession(house); row && world.is_alive(row->designated_heir))
        return;
    const auto candidate =
        RealmEmperorSource{}.heir(world, succession_or_default(context.content->succession));
    if (!candidate.valid())
        return;
    const Command order{house, cmd::SetHeir{candidate, {}}};
    if (validate(world, order, *context.content, CommandSource::Internal))
        context.emit(order);
}

class AgendaSystem final : public System {
public:
    explicit AgendaSystem(std::shared_ptr<const CrisisRules> rules) : rules_(std::move(rules)) {}

    std::string_view name() const override { return "crisis.emperor"; }
    Cadence cadence() const override { return Cadence::Monthly; }

    void run(World& world, TickContext& context) override {
        const auto& realm = world.crisis().realm;
        if (!realm.enabled || !world.is_alive(realm.emperor) || already_chosen(realm, context.date) ||
            !context.content || !context.content->crisis)
            return;
        cmd::SetEmperorAgenda order;
        order.noise_pm = project_noise(world, rules_->balance);
        const auto outlook = calculate_agenda(world, *rules_, order.noise_pm);
        order.purge_target = outlook.purge_target;
        for (std::size_t i = 0; i < outlook.projects.size(); ++i) {
            const auto& project = outlook.projects[i];
            order.slots[i] = {project.project, project.level, 0};
        }
        context.emit({{}, order});
        if (context.content->court) {
            append_annual_agenda_quotas(world,
                                        *rules_,
                                        *context.content->court,
                                        order.slots[1].level,
                                        order.slots[0].level,
                                        context.emitted);
        }
        consider_heir(world, context);
    }

private:
    std::shared_ptr<const CrisisRules> rules_;
};

}  // namespace

const AgendaItem* agenda_item(const World& world, ProjectKind project) noexcept {
    const auto& realm = world.crisis().realm;
    return realm.enabled && static_cast<std::uint8_t>(project) != 0 ? find_item(realm, project) : nullptr;
}

std::optional<AgendaStatus> agenda_status(const World& world, ProjectKind project) noexcept {
    const auto* item = agenda_item(world, project);
    if (!item)
        return std::nullopt;
    return AgendaStatus{item->level, std::max(0, court_month(world.today()) - court_month(item->since))};
}

std::unique_ptr<System> make_agenda_system(std::shared_ptr<const CrisisRules> rules) {
    PAT_VERIFY(rules != nullptr);
    return std::make_unique<AgendaSystem>(std::move(rules));
}

core::Result<void, CommandError> validate_realm_command(const World& world,
                                                        DynastyId actor,
                                                        const cmd::SetEmperorAgenda& order,
                                                        const CrisisRules* rules) {
    using Result = core::Result<void, CommandError>;
    if (actor.valid())
        return Result::err({Rejection::NotAuthorized, "only the crown may set the agenda", 33});
    const auto& realm = world.crisis().realm;
    if (!rules || !realm.enabled || !world.is_alive(realm.emperor) || world.today().day() != 2 ||
        already_chosen(realm, world.today()))
        return Result::err({Rejection::InvalidState, "the monthly agenda is not due"});
    const auto limit = rules->balance.projects_noise_max;
    if (order.noise_pm < -limit || order.noise_pm > limit ||
        (order.purge_target.valid() &&
         (!world.exists(order.purge_target) || order.purge_target == realm.throne_house)))
        return Result::err({Rejection::InvalidArgument, "invalid agenda target or noise"});
    // The economy and the stability receipt can change between the ballot and this tick boundary.
    // Validate the recorded levels against their data, without drawing again or choosing a new policy.
    for (std::size_t i = 0; i < order.slots.size(); ++i) {
        const auto& slot = order.slots[i];
        const auto* project = rules->find_project(slot.project);
        if (!project || static_cast<std::size_t>(slot.project) != i + 1 || slot.level < project->level_min ||
            slot.level > project->level_max || slot.progress_x100 != 0)
            return Result::err({Rejection::InvalidArgument, "invalid project slot or level"});
    }
    return Result::ok();
}

void apply_realm_command(World& world, const cmd::SetEmperorAgenda& command, const CrisisRules& rules) {
    const auto& previous = world.crisis().realm;
    auto realm = previous;
    realm.agenda_date = world.today() - 1;
    realm.agenda_noise_pm = command.noise_pm;
    realm.purge_target = command.purge_target;
    for (std::size_t i = 0; i < command.slots.size(); ++i) {
        const auto& slot = command.slots[i];
        const auto* old = agenda_item(world, slot.project);
        const auto since = old && old->level == slot.level ? old->since : realm.agenda_date;
        realm.agenda[i] = {static_cast<std::uint8_t>(slot.project), slot.level, since, slot.progress_x100};
        const auto accrue = [&](std::int32_t& pressure, std::string_view effect) {
            const auto amount = project_effect(rules, slot.project, slot.level, effect);
            pressure =
                static_cast<std::int32_t>(std::clamp<std::int64_t>(pressure + amount, 0, kMaxPointsX100));
        };
        // With a live northern front, E16 supplies the actual fatigue once per month.
        // The separate off-map appropriation and recruit quotas are still E12's responsibility.
        if (slot.project == ProjectKind::War &&
            !(world.army_enabled() && world.find_front(army::kNorthFront)))
            accrue(realm.war_fatigue_x100, "war_fatigue_x100");
        else if (slot.project == ProjectKind::Purges)
            accrue(realm.purge_heat_x100, "purge_heat_x100");
    }
    PAT_VERIFY(world.set_crisis_realm(realm));
}

}  // namespace pat::sim::crisis
