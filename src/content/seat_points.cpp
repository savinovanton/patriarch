#include "pat/content/settlement_sites.hpp"
#include "pat/core/file_io.hpp"
#include "pat/core/json_reader.hpp"

#include <charconv>
#include <cmath>
#include <optional>
#include <utility>

namespace pat::content {

namespace {

using core::Error;
using core::JsonValue;

std::optional<double> number_of(const JsonValue& v) {
    if (v.type != JsonValue::Type::number) {
        return std::nullopt;
    }
    double out = 0.0;
    const char* first = v.text.data();
    const char* last = first + v.text.size();
    const auto [end, ec] = std::from_chars(first, last, out);
    if (ec != std::errc{} || end != last) {
        return std::nullopt;
    }
    return out;
}

std::optional<SeatKind> kind_of(std::string_view text) {
    if (text == "town") {
        return SeatKind::Town;
    }
    if (text == "ostrog") {
        return SeatKind::Ostrog;
    }
    if (text == "split") {
        return SeatKind::Split;
    }
    return std::nullopt;
}

}  // namespace

core::Result<std::vector<SeatPoint>, Error> parse_seat_points(std::string_view geojson) {
    using R = core::Result<std::vector<SeatPoint>, Error>;
    const auto bad = [](std::string message) {
        return R::err(Error{kBadSeats, "seats: " + std::move(message)});
    };
    auto root = core::parse_json(geojson);
    if (!root) {
        return bad(root.error().message);
    }
    const JsonValue* features = root.value().find("features");
    if (features == nullptr || !features->is_array()) {
        return bad("no features array");
    }
    std::vector<SeatPoint> out;
    for (const JsonValue& feature : features->items) {
        const JsonValue* geometry = feature.find("geometry");
        const JsonValue* type = geometry != nullptr ? geometry->find("type") : nullptr;
        if (type == nullptr || !type->is_string() || type->text != "Point") {
            continue;  // coverage polygons and the like
        }
        const JsonValue* props = feature.find("properties");
        const JsonValue* key = props != nullptr ? props->find("key") : nullptr;
        const JsonValue* kind = props != nullptr ? props->find("kind") : nullptr;
        const JsonValue* coords = geometry->find("coordinates");
        if (key == nullptr || !key->is_string() || key->text.empty()) {
            return bad("a point without a key");
        }
        const auto k = kind != nullptr && kind->is_string() ? kind_of(kind->text) : std::nullopt;
        if (!k) {
            return bad("point '" + key->text + "': kind must be town, ostrog or split");
        }
        if (coords == nullptr || !coords->is_array() || coords->items.size() < 2) {
            return bad("point '" + key->text + "': no coordinates");
        }
        const auto lon = number_of(coords->items[0]);
        const auto lat = number_of(coords->items[1]);
        if (!lon || !lat || std::abs(*lat) > 90.0 || std::abs(*lon) > 180.0) {
            return bad("point '" + key->text + "': bad coordinates");
        }
        out.push_back({key->text, *k, *lon, *lat});
    }
    return R::ok(std::move(out));
}

core::Result<std::vector<SeatPoint>, Error> read_seat_points(const std::filesystem::path& file) {
    using R = core::Result<std::vector<SeatPoint>, Error>;
    auto text = core::read_file_text(file);
    if (!text) {
        return R::err(Error{kSeatsReadFailed, "cannot read " + file.string()});
    }
    return parse_seat_points(text.value());
}

}  // namespace pat::content
