#pragma once

#include "pat/core/ids.hpp"

namespace pat::ui {

/// Opaque character key. Zero is a valid id. Never index the people vector by this value.
using FamilyId = core::StrongId<struct FamilyIdTag>;

}  // namespace pat::ui
