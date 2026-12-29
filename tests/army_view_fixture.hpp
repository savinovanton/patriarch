#pragma once

#include "pat/game/army_context.hpp"

#include "army_route_fixture.hpp"
#include "ui_loc_fixture.hpp"

namespace pat::test::army {

inline pat::game::ArmyContext view_context(const MovementFixture& fixture,
                                           const loc::Localizer& strings = ui_localizer()) {
    return {strings, fixture.world, sim::DynastyId(0), fixture.content()};
}

}  // namespace pat::test::army
