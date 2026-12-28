#include "pat/sim/court/servant_market.hpp"

#include "pat/core/hash_stream.hpp"
#include "pat/core/rng.hpp"
#include "pat/sim/economy/settlement.hpp"

#include <algorithm>
#include <limits>

#include "sorted_rows.hpp"

namespace pat::sim {

std::optional<MarketCandidate> market_candidate(const court::Meta& market,
                                                DynastyId dynasty,
                                                const ServantRoleDef& role,
                                                std::uint8_t index,
                                                const ServantNames& names) {
    if (market.market_month < 0 || !dynasty.valid() || index >= kServantMarketCandidates || !names.pools ||
        names.ids.size() != names.pools->given_names.size()) {
        return std::nullopt;
    }
    const int year = kCourtMonthEpochYear + market.market_month / 12;
    if (year > std::numeric_limits<std::uint16_t>::max()) {
        return std::nullopt;
    }

    core::HashStream key;
    key.u64(market.market_seed);
    key.u32(dynasty.value());
    key.u8(role.slot);
    key.u8(index);
    // Expand the tuple hash into independent samples without touching a world RNG stream.
    auto sample = key.value();
    const auto skill_range = static_cast<std::uint64_t>(role.skill_max - role.skill_min + 1);
    const auto skill = static_cast<std::uint8_t>(
        role.skill_min + static_cast<int>(core::split_mix64_next(sample) % skill_range));
    const auto loyalty = static_cast<std::uint8_t>(40 + core::split_mix64_next(sample) % 41);
    const int age = 20 + static_cast<int>(core::split_mix64_next(sample) % 30);
    constexpr Sex sex = Sex::Male;  // M1 role data permits men only.
    const std::size_t name = choose_given_name(
        *names.pools, static_cast<std::uint32_t>(core::split_mix64_next(sample)), NamingContext(sex));
    if (name == kNoName || !names.ids[name].valid()) {
        return std::nullopt;
    }
    const auto portrait = choose_portrait(*names.pools,
                                          static_cast<std::uint32_t>(core::split_mix64_next(sample)),
                                          sex,
                                          life_stage(kDefaultDemography, age));
    const auto wage = role.wage_kop(skill);
    return MarketCandidate{names.ids[name],
                           sex,
                           static_cast<std::uint16_t>(year - age),
                           skill,
                           loyalty,
                           static_cast<std::uint16_t>(wage),
                           wage * role.fee_months,
                           portrait <= std::numeric_limits<std::uint8_t>::max()
                               ? static_cast<std::uint8_t>(portrait)
                               : std::uint8_t{0}};
}

economy::Breakdown hire_cost(const MarketCandidate& candidate) {
    economy::Breakdown breakdown;
    breakdown.begin(14300, economy::Unit::Kopecks, candidate.fee_kop);
    breakdown.add_term(economy::kRootNode, 14301, candidate.fee_kop);
    return breakdown;
}

namespace {
HireCheck check_hire_capacity(const World& world,
                              const CourtRules& rules,
                              const ServantNames* names,
                              DynastyId dynasty,
                              court::ServantRole role,
                              std::uint8_t index,
                              std::size_t released) {
    HireCheck result;
    const auto slot = static_cast<std::uint8_t>(role);
    const auto* definition =
        slot >= 1 && slot <= court::kLastServantRole ? rules.find_servant_role(slot) : nullptr;
    if (definition == nullptr) {
        result.denials.push_back({CourtDenial::NoSuchRole});
    } else {
        if (world.court_servants_of(dynasty, role).size() - released >=
            static_cast<std::size_t>(definition->slots)) {
            result.denials.push_back({CourtDenial::RoleOccupied});
        }
        if (names != nullptr) {
            result.candidate = market_candidate(world.court().meta, dynasty, *definition, index, *names);
        }
    }
    if (index >= kServantMarketCandidates) {
        result.denials.push_back({CourtDenial::MarketIndexInvalid});
    }
    if (!world.economy_present()) {
        result.denials.push_back({CourtDenial::NoEconomy});
    } else if (result.candidate) {
        const auto payer = economy::AccountRef::of(dynasty);
        const auto fee = result.candidate->fee_kop;
        if (!economy::can_afford(world, payer, fee) ||
            world.preview_money_posting(payer, economy::LedgerCode::CourtUpkeep, -fee) != -fee) {
            const auto funds = std::clamp<economy::Kopecks>(world.treasury(payer),
                                                            std::numeric_limits<std::int32_t>::min(),
                                                            std::numeric_limits<std::int32_t>::max());
            result.denials.push_back({CourtDenial::CannotAfford,
                                      static_cast<std::int32_t>(fee),
                                      static_cast<std::int32_t>(funds)});
        }
    }
    const auto& state = world.court();
    if (state.servants.size() - released >= court::kMaxServants ||
        state.meta.next_servant_id == detail::kMaxCounter) {
        result.denials.push_back({CourtDenial::WorldServantCap});
    }
    return result;
}
}  // namespace

HireCheck check_hire(const World& world,
                     const CourtRules& rules,
                     const ServantNames* names,
                     DynastyId dynasty,
                     court::ServantRole role,
                     std::uint8_t index) {
    return check_hire_capacity(world, rules, names, dynasty, role, index, 0);
}

HireCheck check_servant_replacement(const World& world,
                                    const CourtRules& rules,
                                    const ServantNames* names,
                                    DynastyId dynasty,
                                    court::ServantId servant,
                                    std::uint8_t index) {
    const auto row = world.find_court_servant(servant);
    if (!world.exists(dynasty) || world.dynasty_extinct(dynasty) || !row || row->dynasty != dynasty) {
        HireCheck result;
        result.denials.push_back({row ? CourtDenial::NotYourServant : CourtDenial::ServantNotFound});
        return result;
    }
    return check_hire_capacity(world, rules, names, dynasty, row->role, index, 1);
}

}  // namespace pat::sim
