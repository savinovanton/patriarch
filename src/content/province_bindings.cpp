#include "pat/content/province_bindings.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/mapdata/province_layer.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

namespace pat::content {
namespace {

data::LoadError map_error(std::string text) {
    return {0, "map", {}, {{0, 0}, data::ErrorCode::ContentRule, std::move(text)}};
}

void sort_errors(std::vector<data::LoadError>& errors) {
    std::sort(errors.begin(), errors.end(), [](const auto& a, const auto& b) {
        return std::tie(
                   a.root, a.file, a.diagnostic.pos.line, a.diagnostic.pos.column, a.diagnostic.message) <
               std::tie(b.root, b.file, b.diagnostic.pos.line, b.diagnostic.pos.column, b.diagnostic.message);
    });
}

std::optional<data::LoadError>
validate_map_keys(const mapdata::MapData& map, std::span<const std::string> keys, bool allow_unkeyed) {
    if (map.province_list.empty() || map.province_list.size() > std::numeric_limits<std::uint16_t>::max()) {
        return map_error("map province count must be in 1..65535");
    }
    if (keys.size() != map.province_list.size() && !(allow_unkeyed && keys.empty())) {
        return map_error("the map must have one province key per province");
    }
    return std::nullopt;
}

template <typename Matches>
std::vector<ProvinceMapKey> match_keyed_provinces(std::span<const std::string> keys, Matches matches) {
    std::vector<ProvinceMapKey> entries;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        std::string id = mapdata::province_content_id(keys[i]);
        if (matches(id)) {
            entries.push_back({static_cast<std::uint16_t>(i + 1), std::move(id)});
        }
    }
    return entries;
}

}  // namespace

ProvinceBindingsResult bind_provinces(const data::ContentRegistry& registry,
                                      std::span<const ProvinceMapKey> keys) {
    std::vector<data::LoadError> errors;
    std::vector<ProvinceBinding> bindings;
    std::map<std::string, std::uint16_t, std::less<>> seen_keys;
    std::set<std::uint16_t> seen_ids;
    for (const ProvinceMapKey& entry : keys) {
        if (entry.map_id == 0) {
            errors.push_back(map_error("map province id 0 is reserved for water"));
        }
        if (entry.key.empty()) {
            errors.push_back(map_error("map province key must not be empty"));
        }
        if (!seen_ids.insert(entry.map_id).second) {
            errors.push_back(map_error(std::format("duplicate map province id {}", entry.map_id)));
        }
        if (!seen_keys.emplace(entry.key, entry.map_id).second) {
            errors.push_back(map_error(std::format("duplicate map province key '{}'", entry.key)));
        }
        const auto* definition = registry.find("province", entry.key);
        if (definition == nullptr) {
            errors.push_back(
                map_error(std::format("map province '{}' has no content definition", entry.key)));
        } else {
            bindings.push_back({entry.map_id, definition->id});
        }
    }
    if (const auto* provinces = registry.table("province")) {
        for (const auto& definition : provinces->objects()) {
            if (!seen_keys.contains(definition.object.id)) {
                errors.push_back(
                    {definition.root,
                     registry.root_name(definition.root),
                     definition.file,
                     {definition.object.pos,
                      data::ErrorCode::ContentRule,
                      std::format("province definition '{}' has no map province", definition.object.id)}});
            }
        }
    }
    if (!errors.empty()) {
        sort_errors(errors);
        return ProvinceBindingsResult::err(std::move(errors));
    }
    std::sort(
        bindings.begin(), bindings.end(), [](const auto& a, const auto& b) { return a.map_id < b.map_id; });
    return ProvinceBindingsResult::ok(std::move(bindings));
}

ProvinceBindingsResult bind_pmd1_provinces(const data::ContentRegistry& registry,
                                           const mapdata::MapData& map) {
    if (map.province_list.empty() || map.province_list.size() > std::numeric_limits<std::uint16_t>::max()) {
        return ProvinceBindingsResult::err({map_error("PMD1 province count must be in 1..65535")});
    }
    std::vector<ProvinceMapKey> keys;
    keys.reserve(map.province_list.size());
    for (std::size_t i = 0; i < map.province_list.size(); ++i) {
        const auto id = static_cast<std::uint16_t>(i + 1);
        if (map.province_list[i].id != id) {
            return ProvinceBindingsResult::err(
                {map_error("PMD1 province table must contain ids 1..N in order")});
        }
        keys.push_back({id, std::format("p{:04}", id)});
    }
    return bind_provinces(registry, keys);
}

ProvinceBindingsResult bind_scenario_provinces(const data::ContentRegistry& registry,
                                               const mapdata::MapData& map,
                                               std::span<const std::string> keys) {
    if (auto error = validate_map_keys(map, keys, /*allow_unkeyed=*/true)) {
        return ProvinceBindingsResult::err({std::move(*error)});
    }
    if (keys.empty()) {
        const auto* provinces = registry.table("province");
        const std::size_t count = provinces == nullptr ? 0 : provinces->objects().size();
        if (count != map.province_list.size()) {
            return ProvinceBindingsResult::err(
                {map_error(std::format("a map without province keys must have one province per definition: "
                                       "{} provinces, {} definitions",
                                       map.province_list.size(),
                                       count))});
        }
        std::vector<ProvinceMapKey> entries;
        entries.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            entries.push_back({static_cast<std::uint16_t>(i + 1), provinces->objects()[i].object.id});
        }
        return bind_provinces(registry, entries);
    }
    const auto entries = match_keyed_provinces(
        keys, [&registry](const std::string& id) { return registry.find("province", id) != nullptr; });
    return bind_provinces(registry, entries);
}

SuccessionProvinceBindingsResult bind_succession_provinces(const mapdata::MapData& map,
                                                           std::span<const std::string> keys) {
    if (auto error = validate_map_keys(map, keys, /*allow_unkeyed=*/false)) {
        return SuccessionProvinceBindingsResult::err({std::move(*error)});
    }
    // make_dynasty_scenario creates one province per house in house order.
    const auto entries = match_keyed_provinces(keys, [](std::string_view id) {
        return std::ranges::find(kSuccessionHouses, id, &SuccessionHouse::holding_key) !=
               kSuccessionHouses.end();
    });
    std::vector<sim::ProvinceId> map_to_world(map.province_list.size() + 1);
    std::array<bool, kSuccessionHouses.size()> seen{};
    std::vector<data::LoadError> errors;
    for (const ProvinceMapKey& entry : entries) {
        const auto house =
            std::ranges::find(kSuccessionHouses, std::string_view(entry.key), &SuccessionHouse::holding_key);
        const auto index = house->dynasty.index();
        if (seen[index]) {
            errors.push_back(map_error(std::format("duplicate map province key '{}'", entry.key)));
        }
        seen[index] = true;
        map_to_world[entry.map_id] = sim::ProvinceId(house->dynasty.value());
    }
    for (std::size_t i = 0; i < seen.size(); ++i) {
        if (!seen[i]) {
            errors.push_back(map_error(std::format("succession holding '{}' has no map province",
                                                   kSuccessionHouses[i].holding_key)));
        }
    }
    if (!errors.empty()) {
        sort_errors(errors);
        return SuccessionProvinceBindingsResult::err(std::move(errors));
    }
    return SuccessionProvinceBindingsResult::ok(std::move(map_to_world));
}

}  // namespace pat::content
