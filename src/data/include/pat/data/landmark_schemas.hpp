#pragma once

#include "pat/data/schema.hpp"

#include <string_view>

namespace pat::data {

inline constexpr std::string_view kCityLandmarkKind = "city_landmark";
inline constexpr std::string_view kCityLandmarkPath = "ui/map/landmarks.pd";
void add_landmark_schemas(SchemaSet& set);

}  // namespace pat::data
