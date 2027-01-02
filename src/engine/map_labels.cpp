#include "pat/engine/map_labels.hpp"

#include "pat/mapdata/map_places.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>

#include "polity_lettering.hpp"

namespace pat::engine {

namespace {

// Placeholder toponyms for the test map. Not historical data.
constexpr std::array<const char*, 48> kProvinceNames = {
    "Новгородский", "Псковский",    "Тверской",     "Ярославский",  "Костромской",  "Нижегородский",
    "Рязанский",    "Тульский",     "Калужский",    "Смоленский",   "Брянский",     "Курский",
    "Белгородский", "Воронежский",  "Тамбовский",   "Пензенский",   "Симбирский",   "Казанский",
    "Вятский",      "Пермский",     "Вологодский",  "Устюжский",    "Холмогорский", "Олонецкий",
    "Ладожский",    "Выборгский",   "Астраханский", "Азовский",     "Белозерский",  "Тобольский",
    "Томский",      "Енисейский",   "Якутский",     "Иркутский",    "Нерчинский",   "Охотский",
    "Камчатский",   "Мангазейский", "Верхотурский", "Тюменский",    "Уфимский",     "Саратовский",
    "Самарский",    "Царицынский",  "Орловский",    "Владимирский", "Суздальский",  "Московский"};

constexpr std::array<const char*, 24> kRegionNames = {
    "Поморье",       "Заонежье",        "Новгородчина",    "Залесье",         "Поволжье",    "Приуралье",
    "Зауралье",      "Западная Сибирь", "Приобье",         "Енисейский край", "Прибайкалье", "Забайкалье",
    "Приамурье",     "Приморье",        "Колыма",          "Камчатка",        "Подонье",     "Слобожанщина",
    "Причерноморье", "Предкавказье",    "Нижнее Поволжье", "Смоленщина",      "Литва",       "Печора"};

std::string province_name(std::uint32_t id) {
    const std::size_t pool = kProvinceNames.size();
    const std::string base = kProvinceNames[id % pool];
    const std::size_t round = id / pool;  // 0 for the first pass through the pool
    return round == 0 ? base : base + " " + std::to_string(round + 1);
}

std::string region_name(std::size_t index) {
    const std::size_t pool = kRegionNames.size();
    const std::string base = kRegionNames[index % pool];
    return index < pool ? base : base + " " + std::to_string(index / pool + 1);
}

struct Anchor {
    float x = 0.0f;
    float y = 0.0f;
};

/// The province pixel closest to the province's centroid (mapdata::province_anchor), at its centre.
Anchor anchor_pixel(const mapdata::MapData& map, const mapdata::Province& p) {
    const mapdata::PixelPoint a = mapdata::province_anchor(map, p);
    return {static_cast<float>(a.x) + 0.5f, static_cast<float>(a.y) + 0.5f};
}

Vec3 terrain_label_anchor(const Anchor& anchor, const HeightfieldPicker& picker) {
    return {anchor.x, anchor.y, picker.height_at(anchor.x, anchor.y) + 2.0f};
}

const mapdata::SettlementSite* city_seat(const mapdata::Province& province,
                                         const HeightfieldPicker& picker,
                                         std::span<const mapdata::SettlementSite> seats) {
    for (const auto& seat : seats) {
        if (seat.province == province.id && std::isfinite(seat.x) && std::isfinite(seat.y) &&
            picker.province_at(seat.x, seat.y) == province.id) {
            return &seat;
        }
    }
    return nullptr;
}

Vec3 city_anchor(const mapdata::MapData& map,
                 const mapdata::Province& province,
                 const HeightfieldPicker& picker,
                 const mapdata::SettlementSite* seat) {
    return terrain_label_anchor(seat ? Anchor{seat->x, seat->y} : anchor_pixel(map, province), picker);
}

MapLabel make_province_label(const mapdata::Province& province,
                             Vec3 anchor,
                             const SdfAtlas& atlas,
                             std::string_view name) {
    MapLabel label;
    label.id = province.id;
    label.kind = LabelKind::Province;
    label.text = utf8_to_utf32(name);
    label.anchor = anchor;
    label.world_extent = std::sqrt(static_cast<float>(province.area_px));
    label.width_per_px = measure_text(atlas, label.text, 1.0f);
    return label;
}

}  // namespace

Vec3 province_label_anchor(const mapdata::MapData& map,
                           const mapdata::Province& province,
                           const HeightfieldPicker& picker,
                           std::span<const mapdata::SettlementSite> seats) {
    return city_anchor(map, province, picker, city_seat(province, picker, seats));
}

MapLabelSet make_test_map_labels(const mapdata::MapData& map,
                                 const TerrainGeometry& geometry,
                                 const HeightfieldPicker& picker,
                                 const SdfAtlas& atlas) {
    (void)geometry;
    MapLabelSet set;
    const std::size_t n = map.province_list.size();
    if (n == 0) {
        return set;
    }

    std::vector<Anchor> anchors(n);
    for (std::size_t i = 0; i < n; ++i) {
        anchors[i] = anchor_pixel(map, map.province_list[i]);
    }

    // Province labels.
    for (std::size_t i = 0; i < n; ++i) {
        const mapdata::Province& p = map.province_list[i];
        set.labels.push_back(
            make_province_label(p, terrain_label_anchor(anchors[i], picker), atlas, province_name(p.id)));
    }
    set.province_labels = n;

    // Regions: farthest-point seeds over the province anchors, then a few k-means steps weighted by area.
    const std::size_t k =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(std::sqrt(static_cast<double>(n)))));
    std::vector<Anchor> centres;
    centres.push_back(anchors[0]);
    while (centres.size() < k) {
        std::size_t best_i = 0;
        float best_d = -1.0f;
        for (std::size_t i = 0; i < n; ++i) {
            float nearest = std::numeric_limits<float>::max();
            for (const Anchor& c : centres) {
                nearest = std::min(nearest,
                                   (anchors[i].x - c.x) * (anchors[i].x - c.x) +
                                       (anchors[i].y - c.y) * (anchors[i].y - c.y));
            }
            if (nearest > best_d) {
                best_d = nearest;
                best_i = i;
            }
        }
        centres.push_back(anchors[best_i]);
    }
    std::vector<std::size_t> region_of(n, 0);
    for (int iteration = 0; iteration < 4; ++iteration) {
        for (std::size_t i = 0; i < n; ++i) {
            float best = std::numeric_limits<float>::max();
            for (std::size_t c = 0; c < centres.size(); ++c) {
                const float d = (anchors[i].x - centres[c].x) * (anchors[i].x - centres[c].x) +
                                (anchors[i].y - centres[c].y) * (anchors[i].y - centres[c].y);
                if (d < best) {
                    best = d;
                    region_of[i] = c;
                }
            }
        }
        std::vector<double> sx(centres.size(), 0.0);
        std::vector<double> sy(centres.size(), 0.0);
        std::vector<double> sw(centres.size(), 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            const double w = map.province_list[i].area_px;
            sx[region_of[i]] += anchors[i].x * w;
            sy[region_of[i]] += anchors[i].y * w;
            sw[region_of[i]] += w;
        }
        for (std::size_t c = 0; c < centres.size(); ++c) {
            if (sw[c] > 0.0) {
                centres[c] = {static_cast<float>(sx[c] / sw[c]), static_cast<float>(sy[c] / sw[c])};
            }
        }
    }
    // One label per non-empty region, attached to the member province closest to the cluster centre.
    std::size_t region_index = 0;
    for (std::size_t c = 0; c < centres.size(); ++c) {
        double area = 0.0;
        std::size_t anchor_member = n;
        float best = std::numeric_limits<float>::max();
        for (std::size_t i = 0; i < n; ++i) {
            if (region_of[i] != c) {
                continue;
            }
            area += map.province_list[i].area_px;
            const float d = (anchors[i].x - centres[c].x) * (anchors[i].x - centres[c].x) +
                            (anchors[i].y - centres[c].y) * (anchors[i].y - centres[c].y);
            if (d < best) {
                best = d;
                anchor_member = i;
            }
        }
        if (anchor_member == n) {
            continue;
        }
        MapLabel label;
        label.id = static_cast<std::uint32_t>(100000 + c);
        label.kind = LabelKind::Region;
        label.text =
            to_upper(utf8_to_utf32(region_name(region_index++)));  // region names are set in capitals
        label.anchor = terrain_label_anchor(anchors[anchor_member], picker);
        label.world_extent = std::sqrt(static_cast<float>(area));
        label.width_per_px = measure_text(atlas, label.text, 1.0f);
        set.labels.push_back(std::move(label));
        ++set.region_labels;
    }
    return set;
}

MapLabelSet make_province_labels(const mapdata::MapData& map,
                                 const HeightfieldPicker& picker,
                                 const SdfAtlas& atlas,
                                 std::span<const std::string> names,
                                 std::span<const mapdata::SettlementSite> seats) {
    MapLabelSet set;
    // The label set is rebuilt on data changes. Keep this pass linear even on a large registry.
    std::vector<const mapdata::SettlementSite*> by_id(names.size(), nullptr);
    for (const auto& seat : seats) {
        if (seat.province < by_id.size() && !by_id[seat.province]) {
            if (const auto* p = map.province(seat.province)) {
                by_id[seat.province] = city_seat(*p, picker, std::span(&seat, 1));
            }
        }
    }
    set.labels.reserve(map.province_list.size());
    for (const mapdata::Province& province : map.province_list) {
        if (province.id != 0 && province.id < names.size() && !names[province.id].empty()) {
            const auto* seat = by_id[province.id];
            auto label = make_province_label(
                province, city_anchor(map, province, picker, seat), atlas, names[province.id]);
            if (seat) {
                label.seat_rank = seat->rank;
            }
            set.labels.push_back(std::move(label));
        }
    }
    set.province_labels = set.labels.size();
    return set;
}

MapLabelSet make_region_labels(const mapdata::MapData& map,
                               const HeightfieldPicker& picker,
                               const SdfAtlas& atlas,
                               std::span<const std::uint16_t> region_of,
                               std::span<const std::string> names) {
    MapLabelSet set;
    if (names.empty() || region_of.empty()) {
        return set;
    }
    const auto paths = detail::polity_lettering(map, picker, region_of, names.size());
    const bool complete_surface = map.heights.size() == map.pixel_count() &&
                                  (map.water_body.empty() || map.water_body.size() == map.pixel_count());
    for (std::size_t g = 1; g < names.size(); ++g) {
        const auto& path = paths[g];
        if (path.area <= 0.0f || names[g].empty()) {
            continue;
        }
        MapLabel label;
        label.id = static_cast<std::uint32_t>(200000 + g);
        label.kind = LabelKind::Region;
        label.text = utf8_to_utf32(names[g]);
        label.anchor = path.middle;
        label.path_start = path.start;
        label.path_end = path.end;
        label.world_extent = std::sqrt(path.area);
        label.width_per_px = measure_text(atlas, label.text, 1.0f);
        if (complete_surface) {
            // These are subarcs of mapdata's already checked mainland curve, not
            // independent anchors in another province or on a detached island.
            const auto point = [&](float t) {
                const Vec3 p = path.start * ((1.0f - t) * (1.0f - 2.0f * t)) +
                               path.middle * (4.0f * t * (1.0f - t)) + path.end * (t * (2.0f * t - 1.0f));
                return Vec3{p.x, p.y, picker.height_at(p.x, p.y) + 2.0f};
            };
            const auto owned = [&](Vec3 p) {
                if (p.x < 0.0f || p.y < 0.0f || p.x >= static_cast<float>(map.width) ||
                    p.y >= static_cast<float>(map.height)) {
                    return false;
                }
                const auto province = picker.province_at(p.x, p.y);
                const auto pixel =
                    map.index(static_cast<std::uint32_t>(p.x), static_cast<std::uint32_t>(p.y));
                return province < region_of.size() && region_of[province] == g && map.is_land(pixel);
            };
            for (int step = 1; step <= 7; ++step) {
                for (const float sign : {-1.0f, 1.0f}) {
                    const float t = 0.5f + sign * static_cast<float>(step) / 16.0f;
                    const float reach = std::min(t, 1.0f - t);
                    const LabelTerritoryPath alternative{point(t - reach), point(t), point(t + reach)};
                    if (owned(alternative.start) && owned(alternative.middle) && owned(alternative.end)) {
                        label.alternatives.push_back(alternative);
                    }
                }
            }
        }
        set.labels.push_back(std::move(label));
        ++set.region_labels;
    }
    return set;
}

MapLabelSet make_named_map_labels(const mapdata::MapData& map,
                                  const HeightfieldPicker& picker,
                                  const SdfAtlas& atlas,
                                  std::span<const std::string> province_names,
                                  std::span<const std::uint16_t> region_of,
                                  std::span<const std::string> region_names,
                                  std::span<const mapdata::SettlementSite> seats) {
    MapLabelSet set = make_province_labels(map, picker, atlas, province_names, seats);
    MapLabelSet regions = make_region_labels(map, picker, atlas, region_of, region_names);
    set.region_labels = regions.region_labels;
    for (MapLabel& label : regions.labels) {
        set.labels.push_back(std::move(label));
    }
    return set;
}

core::Result<std::unique_ptr<MapLabelRenderer>>
MapLabelRenderer::create(IRenderer& renderer, SdfAtlas atlas, MapLabelSet labels) {
    using R = core::Result<std::unique_ptr<MapLabelRenderer>>;
    auto text = renderer.create_text_renderer(atlas);
    if (!text) {
        return R::err(text.error());
    }
    std::unique_ptr<MapLabelRenderer> out(new MapLabelRenderer());
    out->atlas_ = std::move(atlas);
    out->labels_ = std::move(labels);
    out->text_ = std::move(text).value();
    return R::ok(std::move(out));
}

void MapLabelRenderer::replace_labels(MapLabelSet labels) {
    placed_.clear();
    labels_ = std::move(labels);
}

LabelTheme cream_label_theme() {
    return {};
}

LabelTheme ink_label_theme() {
    LabelTheme t;
    t.region_fill = {0.141f, 0.180f, 0.161f, 1.0f};  // #242e29
    t.province_fill = t.region_fill;
    t.region_halo = {0.933f, 0.898f, 0.824f, 0.62f};  // #eee5d2 snow-cream underlay
    t.province_halo = {0.933f, 0.898f, 0.824f, 0.72f};
    t.halo_shape = {0.05f, 0.11f};
    return t;
}

LabelStyle ink_label_style() {
    LabelStyle s;
    s.region_spacing_em = 5.0f / 27.0f;  // board 01: letter-spacing 5 on 27 px
    s.province_marker = true;
    return s;
}

LabelTheme legible_label_theme() {
    LabelTheme theme;
    theme.province_fill = {1.0f, 0.973f, 0.894f, 1.0f};         // ivory ink
    theme.province_underlay = {0.045f, 0.097f, 0.085f, 0.75f};  // soft pine-green wash
    theme.region_fill = {0.056f, 0.083f, 0.075f, 0.93f};
    theme.province_halo = {0.070f, 0.100f, 0.082f, 0.92f};
    theme.region_halo = {0.973f, 0.922f, 0.775f, 0.63f};
    theme.selected_fill = {1.0f, 0.867f, 0.569f, 1.0f};
    theme.selected_halo = {0.125f, 0.110f, 0.090f, 1.0f};
    theme.halo_shape = {0.055f, 0.048f};
    return theme;
}

LabelStyle legible_label_style() {
    LabelStyle style;
    style.province_min_size = 16.0f;
    style.province_max_size = 19.0f;
    style.province_min_px = 68.0f;
    style.province_full_px = 105.0f;
    style.province_underlay_em = 0.78f;
    style.region_min_size = 24.0f;
    style.region_max_size = 69.0f;
    style.region_spacing_em = 0.085f;
    style.province_spacing_em = 0.015f;
    style.province_marker = true;
    style.marker_em = 0.52f;
    style.marker_dy_em = 1.05f;
    style.padding = 6.0f;
    return style;
}

LabelLayoutStats
MapLabelRenderer::draw(const LabelLayoutInput& input, const LabelStyle& style, const LabelTheme& theme) {
    LabelLayoutInput placement = input;
    placement.font_atlas = &atlas_;
    const LabelLayoutStats stats = layout_labels(labels_.labels, placement, style, placed_);
    quads_.clear();
    const bool have_marker = atlas_.find(kMarkerGlyph) != nullptr;
    for (const PlacedLabel& p : placed_) {
        const bool region = p.label->kind == LabelKind::Region;
        const bool capital = p.label->seat_rank == mapdata::SettlementRank::Capital;
        Color fill = region ? theme.region_fill : theme.province_fill;
        Color halo = region ? theme.region_halo : theme.province_halo;
        if (!region && input.highlighted_id != 0 && p.label->id == input.highlighted_id) {
            fill = theme.selected_fill;
            halo = theme.selected_halo;
        }
        fill.a *= p.alpha;
        halo.a *= p.alpha;
        if (!region && theme.province_underlay.a > 0.0f && style.province_underlay_em > 0.0f) {
            const float margin = style.province_underlay_em * p.size_px;
            const float width = p.width_px + 2.0f * margin;
            const float height = p.size_px * 1.57f;
            Color wash = theme.province_underlay;
            wash.a *= p.alpha * (capital ? 1.0f : 0.78f);
            const TextQuadGeometry field{
                p.x - width * 0.5f, p.text_y - height * 0.5f, width, height, 0.0f, 0.0f, 1.0f, 1.0f};
            quads_.push_back({field, wash, {}, std::min(0.48f, margin * 1.18f / width)});
        }
        geometry_.clear();
        // Centre the text vertically on its line: the baseline sits a bit below it.
        layout_text(
            atlas_, p.label->text, p.size_px, p.x, p.text_y + p.size_px * 0.33f, geometry_, p.spacing_em);
        const std::size_t letters = geometry_.size();
        if (p.marker_px > 0.0f && have_marker) {
            const char32_t glyph =
                capital && atlas_.find(kCapitalMarkerGlyph) ? kCapitalMarkerGlyph : kMarkerGlyph;
            layout_text(
                atlas_, std::u32string_view(&glyph, 1), p.marker_px, p.x + p.marker_dx, p.y, geometry_);
        }
        for (std::size_t i = 0; i < geometry_.size(); ++i) {
            TextQuad q{geometry_[i], fill, halo};
            if (i >= letters && theme.province_underlay.a > 0.0f) {
                q.color = theme.selected_fill;
                q.color.a *= p.alpha;
            }
            if (region) {
                transform_label_glyph(p, q.geometry, q.axis_x, q.axis_y);
            }
            quads_.push_back(q);
        }
    }
    if (!quads_.empty()) {
        text_->set_halo(theme.halo_shape);
        text_->draw(quads_);
    }
    return stats;
}

}  // namespace pat::engine
