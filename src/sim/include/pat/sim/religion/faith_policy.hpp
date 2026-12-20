#pragma once

#include "pat/sim/marriage_check.hpp"

namespace pat::sim::religion {

/// A policy borrowed for the lifetime of one tick or snapshot query. No reference is kept in
/// SimulationConfig or in World, so moving a simulation or loading a save cannot retain the old world.
class ChurchFaithPolicy final : public FaithPolicy {
public:
    explicit ChurchFaithPolicy(const World& world) noexcept : world_(world) {}
    ChurchFaithPolicy(World&&) = delete;

    [[nodiscard]] std::string_view faith_of(DynastyId house) const noexcept override;
    [[nodiscard]] bool allows(const World& world, CharacterId a, CharacterId b) const override;
    [[nodiscard]] const FaithPolicy* active_or(const FaithPolicy* legacy) const& noexcept;
    const FaithPolicy* active_or(const FaithPolicy*) const&& = delete;

private:
    const World& world_;
};

/// External E8 score component. Returns a positive penalty; the marriage score owns the cap and sign.
[[nodiscard]] std::int32_t
mixed_marriage_penalty(const World& world, DynastyId view, DynastyId other) noexcept;

/// The house in support of the Church, evaluated at the wedding boundary before either spouse moves.
[[nodiscard]] DynastyId mixed_marriage_recipient(const World& world, DynastyId a, DynastyId b) noexcept;

}  // namespace pat::sim::religion
