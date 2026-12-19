#pragma once

#include "pat/mapdata/map_places.hpp"

#include <cstdint>
#include <limits>
#include <vector>

namespace pat::mapdata {

// CPU-side presentation data. Landmark plans are never stored in PMD or saved games.
enum class LandmarkKind : std::uint8_t {
    Church,
    Cathedral,
    BellTower,
    TentChurch,
    WoodChapel,
    Hall,
    StoneWall,
    StoneTower,
    Palisade,
    WoodTower,
};

struct LandmarkPoint {
    float x = 0.0f;
    float y = 0.0f;
};

struct LandmarkPart {
    LandmarkKind kind = LandmarkKind::Church;
    LandmarkPoint offset;
    float turn_degrees = 0.0f;
    float size = 1.0f;
    float length = 1.0f;
};

struct LandmarkEnclosure {
    LandmarkKind wall = LandmarkKind::StoneWall;
    LandmarkKind tower = LandmarkKind::StoneTower;
    float wall_size = 1.0f;
    float tower_size = 0.0f;
    std::vector<LandmarkPoint> corners;
};

struct LandmarkPlan {
    bool limewashed = false;
    std::vector<LandmarkPart> parts;
    std::vector<LandmarkEnclosure> enclosures;
};

inline constexpr auto kLandmarkAlwaysVisible = std::numeric_limits<std::int32_t>::min();

struct CityLandmark {
    SettlementSite site;
    /// Dedicated geographical landmark; seats use their existing settlement position and rank.
    bool standalone = false;
    /// Calendar days since 1 January 1700 (Julian), like the map frame date.
    std::int32_t visible_from = kLandmarkAlwaysVisible;
    LandmarkPlan plan;
};

}  // namespace pat::mapdata
