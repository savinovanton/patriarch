#include "pat/core/assert.hpp"
#include "pat/sim/crisis/emperor.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/traits.hpp"

#include <algorithm>
#include <utility>

namespace pat::sim::crisis {
namespace {

using core::Fixed32;

// All thresholds apply to the effective value, including fractional trait adjustments.
// A recovering sovereign may leave both bands on the same day.
Illness next_stage(const World& world, const CrisisBalance& balance, const TraitCatalog* traits) {
    const auto& realm = world.crisis().realm;
    const auto health = effective_health(world, realm.emperor, traits);
    const auto heavy =
        realm.illness == Illness::Grave ? balance.emperor_heavy_exit : balance.emperor_heavy_enter;
    if (health < Fixed32::from_int(heavy) && !world.mortality_shielded(realm.emperor, world.today()))
        return Illness::Grave;
    const auto ill = realm.illness == Illness::Healthy ? balance.emperor_ill_enter : balance.emperor_ill_exit;
    return health < Fixed32::from_int(ill) ? Illness::Unwell : Illness::Healthy;
}

class HoldersSystem final : public System {
public:
    explicit HoldersSystem(EmperorDeathHandler handoff) : handoff_(std::move(handoff)) {}

    std::string_view name() const override { return "crisis.holders"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& context) override {
        const auto& realm = world.crisis().realm;
        const auto id = realm.emperor;
        if (!realm.enabled || !id.valid())
            return;
        context.budget.spend(1);
        // Die has already marked the character. The same row survives a world-only restore,
        // even if the command that originally killed the sovereign is no longer in this tick's log.
        if (!world.is_alive(id)) {
            handoff_(world, context, id);
            return;
        }
        const auto& content = *context.content;
        const auto& balance = content.crisis->balance;
        const auto stage = next_stage(world, balance, content.traits);
        if (stage != realm.illness) {
            cmd::SetRealmState change;
            change.kind = cmd::SetRealmState::kIllness;
            change.emperor = id;
            change.illness = stage;
            // Mortality may run first on the day the illness worsens. Let the warning
            // reach the player before Die invalidates this holder, without moving the death.
            const auto death = std::ranges::find_if(context.emitted, [id](const Command& command) {
                const auto* die = std::get_if<cmd::Die>(&command.payload);
                return die && die->character == id;
            });
            context.emitted.insert(death, Command{{}, change});
        }
        if (context.events.new_month && world.mortality_shielded(id, context.date)) {
            const auto delta = health_floor_delta(
                world, id, content.traits, Fixed32::from_int(balance.protect_health_floor));
            if (delta > Fixed32::zero())
                context.emit(Command{{}, cmd::AdjustHealth{id, delta}});
        }
    }

private:
    EmperorDeathHandler handoff_;
};

}  // namespace

CharacterId RealmEmperorSource::current(const World& world) const {
    const auto& realm = world.crisis().realm;
    if (!realm.enabled)
        return EmperorSource::current(world);
    return world.is_alive(realm.emperor) ? realm.emperor : CharacterId{};
}

CharacterId RealmEmperorSource::actor(const World& world) const {
    const auto sovereign = current(world);
    const auto& realm = world.crisis().realm;
    if (!realm.enabled || !sovereign.valid()) {
        return sovereign;
    }

    const auto& birth_dates = world.characters().birth_date;
    const auto* regency = world.family_regency(realm.throne_house);
    if (world.today() >= adulthood_date(birth_dates[sovereign.index()])) {
        return regency != nullptr && regency->ward == sovereign
                   ? family_acting_head(world, realm.throne_house)
                   : sovereign;
    }
    if (regency != nullptr && regency->kind == family::RegencyKind::Imperial) {
        return {};
    }
    const auto acting_head = family_acting_head(world, realm.throne_house);
    return acting_head.valid() && world.today() >= adulthood_date(birth_dates[acting_head.index()])
               ? acting_head
               : CharacterId{};
}

CharacterId RealmEmperorSource::heir(const World& world, const SuccessionRules& rules) const {
    const auto& realm = world.crisis().realm;
    if (!realm.enabled || !world.is_alive(realm.emperor)) {
        return {};
    }
    const auto result = resolve_successor(world, rules, realm.throne_house, realm.emperor);
    return result.order.empty() ? CharacterId{} : result.order.front().character;
}

void install_emperor_system(Simulation& simulation,
                            std::shared_ptr<const CrisisRules> rules,
                            EmperorDeathHandler handoff) {
    PAT_VERIFY(rules != nullptr && validate(*rules).has_value() && static_cast<bool>(handoff));
    simulation.set_crisis_content(std::move(rules));
    simulation.add_system(std::make_unique<HoldersSystem>(std::move(handoff)));
}

core::Result<void, CommandError> validate_illness(const World& world,
                                                  DynastyId actor,
                                                  const cmd::SetRealmState& c,
                                                  const CommandContent& content) {
    using Result = core::Result<void, CommandError>;
    if (actor.valid())
        return Result::err(
            {Rejection::NotAuthorized, "only the system may update the emperor's health stage"});
    const auto& realm = world.crisis().realm;
    if (!realm.enabled || !content.crisis || c.emperor != realm.emperor || !world.is_alive(c.emperor))
        return Result::err({Rejection::InvalidState, "emperor is absent or has changed"});
    if (c.illness == realm.illness || c.illness != next_stage(world, content.crisis->balance, content.traits))
        return Result::err({Rejection::InvalidArgument, "stale or invalid emperor health stage"});
    return Result::ok();
}

void apply_illness(World& world, const cmd::SetRealmState& c) {
    auto realm = world.crisis().realm;
    const bool worse = c.illness > realm.illness;
    realm.illness = c.illness;
    realm.illness_since = c.illness == Illness::Healthy ? kNoDate : world.today();
    PAT_VERIFY(world.set_crisis_realm(realm));

    const auto recipient = game::player_dynasty(world);
    if (!worse || !recipient.valid())
        return;
    events::JournalEntry warning;
    warning.date = world.today();
    warning.recipient = recipient;
    warning.kind = events::JournalKind::Notify;
    warning.urgency = static_cast<std::uint8_t>(events::Urgency::Critical);
    warning.key =
        events::event_key(c.illness == Illness::Grave ? "journal.emperor_grave" : "journal.emperor_unwell");
    warning.a = static_cast<std::int32_t>(c.emperor.value());
    warning.param = static_cast<std::int32_t>(c.illness);
    PAT_VERIFY(world.append_event_journal(warning).has_value());
}

}  // namespace pat::sim::crisis
