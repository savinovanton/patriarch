#include "pat/sim/ai/view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/economy/administrator.hpp"

#include <tuple>
#include <unordered_set>

namespace pat::sim::ai {

std::optional<cmd::AssignProvinceAdministrator> AiView::administrator_order() const {
    if (!viewer_.valid() || !world_.exists(viewer_) || !world_.economy_present()) {
        return std::nullopt;
    }
    const auto& provinces = world_.economy().provinces;
    ProvinceId target;
    for (const ProvinceId province : world_.provinces_of(viewer_)) {
        const auto row = province.index();
        if (provinces.owner_kind[row] != static_cast<std::uint8_t>(economy::OwnerKind::Dynasty) ||
            provinces.administrator[row].valid()) {
            continue;
        }
        if (!target.valid() || provinces.control[row] < provinces.control[target.index()] ||
            (provinces.control[row] == provinces.control[target.index()] && province < target)) {
            target = province;
        }
    }
    if (!target.valid()) {
        return std::nullopt;
    }

    // Appointment commands permit multiple seats; this planner keeps existing assignments intact.
    std::unordered_set<std::uint32_t> occupied;
    for (const CharacterId administrator : provinces.administrator) {
        if (administrator.valid()) {
            occupied.insert(administrator.value());
        }
    }
    const CommandContent content = content_ ? *content_ : CommandContent{};
    const economy::CourtAdministratorSource source(content.traits, content.court);
    const economy::AdministratorProfile neutral;
    std::optional<cmd::AssignProvinceAdministrator> best;
    std::tuple<std::int32_t, std::int32_t, std::uint32_t> best_rank;
    for (const CharacterId candidate : world_.members_of(viewer_)) {
        if (occupied.contains(candidate.value()) ||
            adulthood_date(world_.characters().birth_date[candidate.index()]) > world_.today()) {
            continue;
        }
        const auto profile = source.profile(world_, candidate);
        if (profile.stewardship < neutral.stewardship || profile.integrity < neutral.integrity ||
            profile == neutral) {
            continue;
        }
        // Prefer combined quality, then control skill, then the smaller stable character id.
        const auto rank = std::tuple{profile.stewardship + profile.integrity,
                                     profile.stewardship,
                                     CharacterId::kInvalid - candidate.value()};
        if (best && rank <= best_rank) {
            continue;
        }
        const cmd::AssignProvinceAdministrator order{target, candidate};
        if (!validate(world_, Command{viewer_, order}, content)) {
            continue;
        }
        best = order;
        best_rank = rank;
    }
    return best;
}

}  // namespace pat::sim::ai
