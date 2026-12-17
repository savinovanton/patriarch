#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court/office_honor.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace pat::sim::court {
namespace {
class OfficeHonorSystem final : public System {
public:
    explicit OfficeHonorSystem(std::shared_ptr<const CourtRules> rules) : rules_(std::move(rules)) {}

    [[nodiscard]] std::string_view name() const override { return kOfficeHonorSystemName; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Monthly; }

    void run(World& world, TickContext& context) override {
        if (!world.dynasty_mode() || rules_ == nullptr || world.court().offices.empty()) {
            return;
        }
        std::array<const OfficeDef*, kMaxOfficeTypeSlot + 1> definitions{};
        for (const auto& def : rules_->offices) {
            if (def.slot < definitions.size()) {
                definitions[def.slot] = &def;
            }
        }
        std::vector<std::int64_t> totals(world.dynasties().size());
        for (const auto& office : world.court().offices) {
            const auto* def = office.type < definitions.size() ? definitions[office.type] : nullptr;
            if (def == nullptr || def->honor_monthly <= 0 || !active_office(world, *def, office)) {
                continue;
            }
            const auto house = world.characters().dynasty[office.holder.index()];
            if (world.exists(house)) {
                totals[house.index()] += def->honor_monthly;
            }
        }
        // One deterministic command per house; the ordinary standing command owns honor clamping.
        for (std::size_t i = 0; i < totals.size(); ++i) {
            if (totals[i] > 0) {
                const auto delta = static_cast<std::int32_t>(
                    std::min(totals[i], std::int64_t{std::numeric_limits<std::int32_t>::max()}));
                context.emit({{},
                              cmd::AdjustHonorWithReason{DynastyId(static_cast<std::uint32_t>(i)),
                                                         delta,
                                                         kOfficeMonthlyHonorReason}});
            }
        }
    }

private:
    std::shared_ptr<const CourtRules> rules_;
};
}  // namespace

std::unique_ptr<System> make_office_honor_system(std::shared_ptr<const CourtRules> rules) {
    return std::make_unique<OfficeHonorSystem>(std::move(rules));
}
}  // namespace pat::sim::court
