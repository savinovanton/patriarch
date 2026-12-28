#include "pat/core/assert.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court/portfolio_pressure.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/system.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <numeric>
#include <string_view>
#include <utility>

namespace pat::sim::crisis {
namespace {

std::int32_t office_weight(std::string_view id) {
    if (id == "guards_colonel")
        return 120;
    if (id == "general")
        return 80;
    if (id == "favourite")
        return 60;
    if (id == "ambassadorial_chief")
        return 50;
    if (id == "duma_boyar")
        return 40;
    return 10;
}

std::int32_t shortfalls(const World& world, DynastyId house) {
    if (!world.economy_present())
        return 0;
    const auto& ring = world.economy().outcomes;
    const auto& realm = world.crisis().realm;
    std::int32_t count = 0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        // E9 starts at zero. Until the first settlement the saved last-seen sequence
        // is also zero. The date of the monthly receipt disambiguates that one row.
        const bool first = ring.seq[i] == 0 && realm.quota_cursor == 0 &&
                           (realm.last_calc == kNoDate || ring.settled_on[i] > realm.last_calc);
        if ((first || ring.seq[i] > realm.quota_cursor) && ring.dynasty[i] == house &&
            ring.settled_on[i] <= world.today() && (ring.flags[i] & economy::kQuotaOutcomeShort) != 0)
            ++count;
    }
    return count;
}

class SuspicionSystem final : public System {
public:
    explicit SuspicionSystem(std::shared_ptr<const PortfolioRules> rules) : portfolios_(std::move(rules)) {}
    std::string_view name() const override { return "crisis.suspicion"; }
    Cadence cadence() const override { return Cadence::Monthly; }
    void run(World& world, TickContext& context) override {
        const auto& realm = world.crisis().realm;
        if (!realm.enabled || !context.content || !context.content->crisis ||
            (realm.last_calc != kNoDate && court_month(realm.last_calc) == court_month(world.today())))
            return;
        // Read the same previous-month inputs as crisis.monthly. The monthly receipt advances
        // quota_cursor at the next boundary, after each unprocessed outcome has been counted.
        for (std::size_t i = 0; i < world.dynasties().size(); ++i) {
            const DynastyId house(static_cast<std::uint32_t>(i));
            if (!world.exists(house) || world.dynasty_extinct(house))
                continue;
            const auto delta = monthly_suspicion(
                world, house, *context.content->crisis, context.content->court, *portfolios_);
            if (delta != 0)
                context.emit(change_suspicion(house, delta, SuspicionReason::Monthly));
        }
    }

private:
    std::shared_ptr<const PortfolioRules> portfolios_;
};

}  // namespace

std::unique_ptr<System> make_suspicion_system(std::shared_ptr<const PortfolioRules> portfolios) {
    PAT_VERIFY(portfolios != nullptr);
    return std::make_unique<SuspicionSystem>(std::move(portfolios));
}

SuspicionStep
suspicion_after(const World& world, DynastyId house, std::int32_t delta_x100, const CrisisBalance& balance) {
    const auto* previous = world.crisis_suspicion_row(house);
    SuspicionStep result{};
    auto& row = result.row;
    row = previous ? *previous : Suspicion{house, 0, 0, world.today()};
    row.value_x100 = static_cast<std::int32_t>(
        std::clamp<std::int64_t>(std::int64_t{row.value_x100} + delta_x100, 0, kMaxPointsX100));
    const auto before = row.band;
    const std::array bands{
        balance.suspicion_band_low, balance.suspicion_band_mid, balance.suspicion_band_high};
    const auto margin = balance.suspicion_band_hysteresis;
    while (row.band < bands.size() &&
           row.value_x100 >= std::min(kMaxPointsX100, (bands[row.band] + margin) * 100))
        ++row.band;
    while (row.band > 0 && row.value_x100 < std::max(1, (bands[row.band - 1] - margin) * 100))
        --row.band;
    if (before != row.band) {
        result.crossed = row.band > before ? 1 : -1;
        result.threshold =
            result.crossed > 0 ? static_cast<std::int32_t>(row.band) : -static_cast<std::int32_t>(before);
        row.since = world.today();
    }
    return result;
}

std::int32_t monthly_suspicion(const World& world,
                               DynastyId house,
                               const CrisisRules& rules,
                               const CourtRules* court_rules,
                               const PortfolioRules& portfolios,
                               economy::Breakdown* details) {
    const auto& b = rules.balance;
    const auto& realm = world.crisis().realm;
    const auto value = world.crisis_suspicion_x100(house);
    std::int32_t seats = 0;
    bool guard = false;
    if (court_rules) {
        for (const auto& office : world.court().offices) {
            if (!world.is_alive(office.holder) || world.characters().dynasty[office.holder.index()] != house)
                continue;
            const auto* def = court_rules->find_office(office.type);
            if (!def || !court::active_office(world, *def, office))
                continue;
            guard = guard || def->guard_commander;
            if (portfolios.find(office.type))
                continue;
            const auto degree = kin::blood_degree(world, office.holder, realm.emperor, 3);
            seats += office_weight(def->id) * (degree > 0 && degree <= 3 ? 3 : 2) / 2;
        }
    }
    const auto positive_favor = std::max(0, world.court_favor_x100(house) - b.suspicion_favor_pivot * 100);
    const auto decay =
        value > 0 ? std::max(b.suspicion_decay_min_x100, value * b.suspicion_decay_pct / 100) : 0;
    const std::array terms{court::portfolio_pressure(world, house, portfolios).suspicion_x100,
                           std::min(b.suspicion_offices_cap * 100, std::max(0, seats - 100) / 2),
                           shortfalls(world, house) * b.suspicion_quota_short_x100,
                           guard && realm.guard_control_x100 < b.suspicion_danger_guard_below * 100
                               ? b.suspicion_danger_x100
                               : 0,
                           -positive_favor * b.suspicion_favor_k_pm / economy::kPermilleOne,
                           -decay};
    const auto delta =
        std::clamp(std::accumulate(terms.begin(), terms.end(), 0), -value, kMaxPointsX100 - value);
    if (details) {
        details->begin(16200, economy::Unit::Hundredths, delta);
        for (std::size_t i = 0; i < terms.size(); ++i)
            details->add_term(economy::kRootNode, static_cast<std::uint16_t>(16201 + i), terms[i]);
        details->add_remainder(economy::kRootNode, 16207);
    }
    return delta;
}

core::Result<void, CommandError> validate_suspicion(const World& world,
                                                    DynastyId actor,
                                                    const cmd::AdjustSuspicion& command,
                                                    const CommandContent& content) {
    using Result = core::Result<void, CommandError>;
    if (actor.valid())
        return Result::err({Rejection::NotAuthorized, "only the crown may change suspicion", 33});
    if (!content.crisis || !world.crisis().realm.enabled)
        return Result::err({Rejection::InvalidState, "crisis is disabled", 1});
    if (!world.exists(command.dynasty))
        return Result::err({Rejection::UnknownEntity, "unknown house"});
    if (command.delta_x100 < -kMaxPointsX100 || command.delta_x100 > kMaxPointsX100 || command.reason < 1 ||
        command.reason > static_cast<std::uint16_t>(SuspicionReason::Front))
        return Result::err({Rejection::InvalidArgument, "invalid suspicion change"});
    if (command.delta_x100 > 0 && !world.crisis_suspicion_row(command.dynasty) &&
        world.crisis().suspicion.size() >= kMaxSuspicionRows)
        return Result::err({Rejection::InvalidState, "suspicion table is full"});
    return Result::ok();
}

Command change_suspicion(DynastyId house, std::int32_t delta_x100, SuspicionReason reason) {
    return {{}, cmd::AdjustSuspicion{house, delta_x100, static_cast<std::uint16_t>(reason), 0}};
}

}  // namespace pat::sim::crisis
