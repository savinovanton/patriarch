#include "pat/content/history_map.hpp"

#include "pat/core/file_io.hpp"
#include "pat/core/json_reader.hpp"

#include <algorithm>
#include <utility>

namespace pat::content {

namespace {

using core::Error;
using core::JsonValue;

Error recipe_error(std::string message) {
    return Error{kBadZoneRecipe, "zones recipe: " + std::move(message)};
}

/// A string member, or nullptr when it is missing or not a string.
const std::string* string_member(const JsonValue& object, std::string_view key) {
    const JsonValue* v = object.find(key);
    return v != nullptr && v->is_string() ? &v->text : nullptr;
}

/// "#rrggbb" (lower or upper case) to 0xRRGGBB.
bool parse_hex_color(const std::string& text, std::uint32_t& out) {
    if (text.size() != 7 || text[0] != '#') {
        return false;
    }
    std::uint32_t v = 0;
    for (std::size_t i = 1; i < text.size(); ++i) {
        const char c = text[i];
        std::uint32_t digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<std::uint32_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<std::uint32_t>(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            digit = static_cast<std::uint32_t>(c - 'A' + 10);
        } else {
            return false;
        }
        v = (v << 4U) | digit;
    }
    out = v;
    return true;
}

/// True when `key` is `<zone>-<digits>`.
bool is_zone_piece(std::string_view key, std::string_view zone) {
    if (key.size() <= zone.size() + 1 || !key.starts_with(zone) || key[zone.size()] != '-') {
        return false;
    }
    const std::string_view rest = key.substr(zone.size() + 1);
    return std::ranges::all_of(rest, [](char c) { return c >= '0' && c <= '9'; });
}

/// True when `key` is `<prefix>-<anything>`.
bool has_seed_prefix(std::string_view key, std::string_view prefix) {
    return !prefix.empty() && key.size() > prefix.size() + 1 && key.starts_with(prefix) &&
           key[prefix.size()] == '-';
}

std::uint32_t pack(std::uint32_t rgb, std::uint32_t alpha) {
    // 0xRRGGBB to RGBA8 with red in the lowest byte (the palette layout of IMapView).
    return ((rgb >> 16U) & 0xFFU) | (((rgb >> 8U) & 0xFFU) << 8U) | ((rgb & 0xFFU) << 16U) | (alpha << 24U);
}

}  // namespace

core::Result<ZoneRecipe, Error> parse_zone_recipe(std::string_view json) {
    using R = core::Result<ZoneRecipe, Error>;
    auto parsed = core::parse_json(json);
    if (!parsed) {
        return R::err(recipe_error(parsed.error().message));
    }
    const JsonValue& root = parsed.value();
    const std::string* format = root.is_object() ? string_member(root, "format") : nullptr;
    if (format == nullptr || *format != "patriarch-history-zones-recipe") {
        return R::err(recipe_error("not a patriarch-history-zones-recipe document"));
    }
    const JsonValue* version = root.find("format_version");
    if (version == nullptr || version->as_i64() != 1) {
        return R::err(recipe_error("unsupported format_version (expected 1)"));
    }
    const JsonValue* zones = root.find("zones");
    if (zones == nullptr || !zones->is_array()) {
        return R::err(recipe_error("zones must be an array"));
    }
    ZoneRecipe recipe;
    for (const JsonValue& item : zones->items) {
        const std::string* key = item.is_object() ? string_member(item, "key") : nullptr;
        const std::string* polity = item.is_object() ? string_member(item, "polity") : nullptr;
        const std::string* color = item.is_object() ? string_member(item, "color") : nullptr;
        ZoneRecipeEntry entry;
        if (key == nullptr || key->empty() || polity == nullptr || polity->empty() || color == nullptr ||
            !parse_hex_color(*color, entry.color_rgb)) {
            return R::err(recipe_error("a zone needs key, polity and color (#rrggbb)"));
        }
        entry.key = *key;
        entry.polity = *polity;
        if (const std::string* prefix = string_member(item, "seed_prefix"); prefix != nullptr) {
            entry.seed_prefix = *prefix;
        }
        recipe.zones.push_back(std::move(entry));
    }
    return R::ok(std::move(recipe));
}

core::Result<ZoneRecipe, Error> read_zone_recipe(const std::filesystem::path& file) {
    using R = core::Result<ZoneRecipe, Error>;
    auto text = core::read_file_text(file);
    if (!text) {
        return R::err(Error{kRecipeReadFailed, "cannot read " + file.string()});
    }
    return parse_zone_recipe(text.value());
}

const MapPolity* PolityLayer::polity_of(std::uint32_t province) const noexcept {
    if (province >= province_polity.size() || province_polity[province] == 0) {
        return nullptr;
    }
    return &polities[province_polity[province] - 1U];
}

bool PolityLayer::interactive(std::uint32_t province) const noexcept {
    if (province == 0) {
        return false;
    }
    if (!active()) {
        return true;
    }
    const MapPolity* p = polity_of(province);
    return p != nullptr && p->role == HistPolityRole::Playable;
}

core::Result<PolityLayer, Error>
build_polity_layer(const HistoryAtlas& atlas, const ZoneRecipe& recipe, std::span<const std::string> keys) {
    using R = core::Result<PolityLayer, Error>;
    PolityLayer layer;
    std::vector<std::uint16_t> zone_polity;  // per recipe zone: 1-based index into layer.polities
    zone_polity.reserve(recipe.zones.size());
    for (const ZoneRecipeEntry& zone : recipe.zones) {
        const HistPolity* hp = atlas.polity(zone.polity);
        if (hp == nullptr) {
            return R::err(Error{kUnknownPolity,
                                "zone '" + zone.key + "' names polity '" + zone.polity +
                                    "', which is not a hist_polity"});
        }
        const auto found = std::ranges::find(layer.polities, zone.polity, &MapPolity::id);
        if (found != layer.polities.end()) {
            zone_polity.push_back(static_cast<std::uint16_t>(found - layer.polities.begin() + 1));
            continue;
        }
        if (layer.polities.size() >= 254U) {  // alpha 255 marks land outside all zones in backdrop_colors
            return R::err(recipe_error("more than 254 polities"));
        }
        layer.polities.push_back(MapPolity{hp->id, hp->name_key, hp->role, zone.color_rgb});
        zone_polity.push_back(static_cast<std::uint16_t>(layer.polities.size()));
    }

    layer.province_polity.assign(keys.size() + 1U, 0);
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const std::string& key = keys[i];
        std::size_t best = recipe.zones.size();
        std::size_t best_length = 0;
        for (std::size_t z = 0; z < recipe.zones.size(); ++z) {
            const ZoneRecipeEntry& zone = recipe.zones[z];
            std::size_t length = 0;
            if (is_zone_piece(key, zone.key)) {
                length = zone.key.size();
            } else if (has_seed_prefix(key, zone.seed_prefix)) {
                length = zone.seed_prefix.size();
            }
            if (length > best_length) {
                best = z;
                best_length = length;
            }
        }
        if (best < recipe.zones.size()) {
            layer.province_polity[i + 1U] = zone_polity[best];
            ++layer.matched_provinces;
        }
    }
    return R::ok(std::move(layer));
}

std::vector<std::uint32_t> backdrop_colors(const PolityLayer& layer) {
    if (!layer.active()) {
        return {};
    }
    constexpr std::uint32_t kUnclaimedRgb = 0x8a877c;  // neutral grey-beige: land without a polity
    std::vector<std::uint32_t> out(layer.province_polity.size(), 0U);
    for (std::size_t id = 1; id < out.size(); ++id) {
        if (layer.interactive(static_cast<std::uint32_t>(id))) {
            continue;
        }
        const std::uint16_t index = layer.province_polity[id];
        out[id] = index == 0 ? pack(kUnclaimedRgb, 255U) : pack(layer.polities[index - 1U].color_rgb, index);
    }
    return out;
}

}  // namespace pat::content
