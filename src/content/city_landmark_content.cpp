#include "pat/content/city_landmark_content.hpp"

#include "pat/core/rng.hpp"
#include "pat/data/landmark_schemas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {
namespace {

using mapdata::LandmarkKind;

float number(const data::TypedBlock& block, std::string_view field, float fallback = 0.0f) {
    const auto* value = detail::value_of<core::Fixed32>(block, field);
    return value != nullptr ? static_cast<float>(value->to_double()) : fallback;
}

mapdata::LandmarkPoint point(const data::TypedBlock& block) {
    return {number(block, "x"), number(block, "y")};
}

mapdata::LandmarkPart part_of(const data::TypedBlock& block) {
    // Order matches the part enum in the schema. Enclosure wall and tower kinds are selected in pairs.
    constexpr std::array kinds{LandmarkKind::Church,
                               LandmarkKind::Cathedral,
                               LandmarkKind::BellTower,
                               LandmarkKind::TentChurch,
                               LandmarkKind::WoodChapel,
                               LandmarkKind::Hall,
                               LandmarkKind::StoneTower,
                               LandmarkKind::WoodTower};
    const auto* kind = detail::value_of<data::EnumValue>(block, "kind");
    return {kinds[kind->index],
            point(block),
            number(block, "turn"),
            number(block, "size", 1.0f),
            number(block, "length", 1.0f)};
}

mapdata::LandmarkEnclosure enclosure_of(const data::TypedBlock& block) {
    const bool stone = detail::value_of<data::EnumValue>(block, "wall")->name == "stone";
    mapdata::LandmarkEnclosure enclosure;
    enclosure.wall = stone ? LandmarkKind::StoneWall : LandmarkKind::Palisade;
    enclosure.tower = stone ? LandmarkKind::StoneTower : LandmarkKind::WoodTower;
    enclosure.wall_size = number(block, "wall_size", 1.0f);
    enclosure.tower_size = number(block, "tower_size");
    for (const auto* corner : block.find_all("corner")) {
        enclosure.corners.push_back(point(*corner->get_if<data::TypedBlock>()));
    }
    return enclosure;
}

bool valid_enclosure(const mapdata::LandmarkEnclosure& enclosure) {
    const auto& corners = enclosure.corners;
    if (corners.size() < 3 || corners.size() > 12) {
        return false;
    }
    float twice_area = 0.0f;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto a = corners[i];
        const auto b = corners[(i + 1U) % corners.size()];
        const float side = std::hypot(a.x - b.x, a.y - b.y);
        if (side < 0.25f || side > 14.0f) {
            return false;
        }
        twice_area += a.x * b.y - a.y * b.x;
    }
    return std::abs(twice_area) >= 0.25f;
}

std::optional<std::vector<SeatPoint>> read_landmark_seats(std::span<const data::ContentSource* const> roots,
                                                          std::vector<data::LoadError>& errors) {
    constexpr auto path = "history/1703/seats.geojson";
    for (std::size_t i = roots.size(); i > 0; --i) {
        const auto& root = *roots[i - 1];
        const auto text = root.read_file(path);
        if (text) {
            auto seats = parse_seat_points(text.value());
            if (seats) {
                return std::move(seats).value();
            }
            errors.push_back({static_cast<std::uint32_t>(i - 1),
                              root.name(),
                              path,
                              {{}, data::ErrorCode::ContentRule, seats.error().message}});
            break;
        }
        const auto paths = root.list_files();
        if (paths && std::ranges::find(paths.value(), path) != paths.value().end()) {
            errors.push_back(
                {static_cast<std::uint32_t>(i - 1),
                 root.name(),
                 path,
                 {{}, data::ErrorCode::UnreadableSource, "cannot read the file: " + text.error()}});
            break;
        }
    }
    return std::nullopt;
}

LandmarkDefinitionsResult build_city_landmarks(const data::ContentRegistry& registry,
                                               const std::optional<std::vector<SeatPoint>>& seats) {
    std::vector<LandmarkDefinition> out;
    const auto* table = registry.table(data::kCityLandmarkKind);
    if (table == nullptr) {
        return LandmarkDefinitionsResult::ok(std::move(out));
    }
    ErrorSink errors(registry);
    for (const auto& object : table->objects()) {
        LandmarkDefinition landmark;
        landmark.key = object.object.id;
        const auto& body = object.object.body;
        if (const auto* position = detail::block_of(body, "position")) {
            landmark.location =
                mapdata::LonLat{number(*position, "longitude"), number(*position, "latitude")};
            landmark.visible_from = detail::date_of(*position, "visible_from").days();
        } else if (seats && std::ranges::find(*seats, landmark.key, &SeatPoint::key) == seats->end()) {
            errors.fail(
                object, object.object.pos, "landmark id must match a key in history/1703/seats.geojson");
        }
        if (const auto* limewashed = detail::value_of<bool>(body, "limewashed")) {
            landmark.plan.limewashed = *limewashed;
        }
        for (const auto* part : body.find_all("part")) {
            landmark.plan.parts.push_back(part_of(*part->get_if<data::TypedBlock>()));
        }
        for (const auto* value : body.find_all("enclosure")) {
            auto enclosure = enclosure_of(*value->get_if<data::TypedBlock>());
            if (!valid_enclosure(enclosure)) {
                errors.fail(
                    object, value->pos, "enclosure needs 3..12 corners, nonzero area and sides 0.25..14");
            }
            landmark.plan.enclosures.push_back(std::move(enclosure));
        }
        const auto parts = landmark.plan.parts.size();
        const auto enclosures = landmark.plan.enclosures.size();
        if ((parts == 0 && enclosures == 0) || parts > 16 || enclosures > 2) {
            errors.fail(
                object, object.object.pos, "landmark needs at least one part or enclosure (max 16 and 2)");
        }
        out.push_back(std::move(landmark));
    }
    if (!errors.empty()) {
        return LandmarkDefinitionsResult::err(errors.take());
    }
    return LandmarkDefinitionsResult::ok(std::move(out));
}

}  // namespace

LandmarkDefinitionsResult load_city_landmarks(std::span<const data::ContentSource* const> roots,
                                              bool check_seat_keys) {
    // Expose just this UI resource to the standard .pd loader so version checks, positions,
    // duplicate detection and mod precedence retain the ordinary content semantics.
    constexpr auto file = "landmarks.pd";
    std::vector<data::MemorySource> sources;
    sources.reserve(roots.size());
    for (const auto* root : roots) {
        auto& source = sources.emplace_back(root->name());
        auto text = root->read_file(data::kCityLandmarkPath);
        if (text) {
            source.add(file, std::move(text).value());
        } else if (const auto paths = root->list_files();
                   paths &&
                   std::ranges::find(paths.value(), data::kCityLandmarkPath) != paths.value().end()) {
            source.add_unreadable(file, text.error());
        }
    }
    std::vector<const data::ContentSource*> scoped;
    for (const auto& source : sources) {
        scoped.push_back(&source);
    }

    data::SchemaSet schemas;
    data::add_landmark_schemas(schemas);
    auto loaded = data::load_content(scoped, schemas);
    if (loaded.ok()) {
        const auto* table = loaded.registry.table(data::kCityLandmarkKind);
        std::optional<std::vector<SeatPoint>> seats;
        if (check_seat_keys && table != nullptr &&
            std::ranges::any_of(table->objects(), [](const auto& object) {
                return detail::block_of(object.object.body, "position") == nullptr;
            })) {
            seats = read_landmark_seats(roots, loaded.errors);
            if (!loaded.ok()) {
                return LandmarkDefinitionsResult::err(std::move(loaded.errors));
            }
        }
        const auto result = build_city_landmarks(loaded.registry, seats);
        if (result) {
            return result;
        }
        loaded.errors = result.error();
    }
    for (auto& error : loaded.errors) {
        if (error.file == file) {
            error.file = data::kCityLandmarkPath;
        }
    }
    return LandmarkDefinitionsResult::err(std::move(loaded.errors));
}

LandmarkDefinitionsResult load_city_landmarks(const data::ContentSource& root) {
    const data::ContentSource* roots[] = {&root};
    return load_city_landmarks(roots);
}

std::vector<mapdata::CityLandmark> bind_city_landmarks(std::vector<LandmarkDefinition> definitions,
                                                       const mapdata::MapData& map,
                                                       const SettlementInputs& inputs,
                                                       std::span<const mapdata::SettlementSite> settlements) {
    std::vector<mapdata::CityLandmark> out;
    if (inputs.seats.empty()) {
        return out;
    }
    for (auto& definition : definitions) {
        mapdata::CityLandmark landmark;
        if (definition.location) {
            if (inputs.projection == nullptr || map.width < 3 || map.height < 3) {
                continue;
            }
            const auto p = inputs.projection->lonlat_raster(*definition.location);
            constexpr int kSnapRadius = 3;
            if (!(p.x >= -kSnapRadius && p.y >= -kSnapRadius && p.x < map.width + kSnapRadius &&
                  p.y < map.height + kSnapRadius)) {
                continue;
            }
            const auto land = mapdata::nearest_map_pixel(map,
                                                         static_cast<std::int64_t>(std::floor(p.x)),
                                                         static_cast<std::int64_t>(std::floor(p.y)),
                                                         kSnapRadius,
                                                         [&](mapdata::PixelPoint pixel) {
                                                             return pixel.x > 0 && pixel.y > 0 &&
                                                                    pixel.x < map.width - 1 &&
                                                                    pixel.y < map.height - 1 &&
                                                                    map.is_land(map.index(pixel.x, pixel.y));
                                                         });
            if (!land) {
                continue;
            }
            landmark.standalone = true;
            landmark.site = {static_cast<float>(land->x) + 0.5f,
                             static_cast<float>(land->y) + 0.5f,
                             0,
                             mapdata::SettlementRank::Ostrog,
                             static_cast<std::uint32_t>(core::fnv1a64(definition.key))};
        } else {
            const auto site =
                std::ranges::find_if(settlements, [&](const mapdata::SettlementSite& candidate) {
                    return candidate.province > 0 && candidate.province <= inputs.keys.size() &&
                           inputs.keys[candidate.province - 1U] == definition.key;
                });
            if (site == settlements.end()) {
                continue;
            }
            landmark.site = *site;
        }
        landmark.visible_from = definition.visible_from;
        landmark.plan = std::move(definition.plan);
        out.push_back(std::move(landmark));
    }
    return out;
}

}  // namespace pat::content
