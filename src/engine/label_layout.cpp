#include "pat/engine/label_layout.hpp"

#include "pat/engine/camera.hpp"
#include "pat/engine/sdf_font.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pat::engine {

namespace {

float smoothstep(float lo, float hi, float v) {
    const float t = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

using Rect = LabelScreenRect;

Rect plate_rect(float x, float y, float viewport_h, const LabelStyle& style, float padding) {
    const float scale = viewport_h / 1080.0f;
    return {x - style.plate_half_width * scale - padding,
            y + style.plate_top * scale - padding,
            x + style.plate_half_width * scale + padding,
            y + style.plate_bottom * scale + padding};
}

struct Candidate {
    const MapLabel* label;
    float rank;  // larger = placed first
    std::size_t first;
    std::size_t count;
};

// A polity has a chord in world space. Project all three landmarks so its lettering
// rotates with the country and stays readable from either side of the table.
bool fit_territory(const MapLabel& label,
                   const LabelLayoutInput& in,
                   const LabelStyle& style,
                   float sx,
                   float sy,
                   float extent,
                   float gaps,
                   float& size,
                   float& tracking,
                   float& alpha,
                   LabelCurve& curve,
                   const LabelTerritoryPath* path = nullptr) {
    const auto left = project_label_anchor(
        in.view_proj, path ? path->start : label.path_start, in.viewport_w, in.viewport_h);
    const auto right =
        project_label_anchor(in.view_proj, path ? path->end : label.path_end, in.viewport_w, in.viewport_h);
    if (!left || !right) {
        return false;
    }
    const float dx = right->x - left->x;
    const float dy = right->y - left->y;
    const float span = std::hypot(dx, dy);
    if (!(span > 1.0f && label.width_per_px > 0.0f)) {
        return false;
    }
    const float sign = dx < 0.0f || (dx == 0.0f && dy > 0.0f) ? -1.0f : 1.0f;
    curve.cosine = sign * dx / span;
    curve.sine = sign * dy / span;
    const float along = ((sx - left->x) * dx + (sy - left->y) * dy) / span;
    const float useful = 1.68f * std::min(along, span - along);
    const float natural_width = label.width_per_px + tracking * gaps;
    if (!(natural_width > 0.0f) || !std::isfinite(natural_width)) {
        return false;
    }
    const float minimum = std::max(13.0f, style.region_min_size * 0.72f);
    if (useful < minimum * label.width_per_px) {
        return false;
    }
    // A name can breathe on a wide territory; never stretch the glyphs themselves.
    const float scale = std::clamp(in.viewport_h / 1080.0f, 0.82f, 1.6f);
    const float nominal = std::clamp(extent * 0.14f, style.region_min_size, style.region_max_size * scale);
    size = std::clamp(useful / natural_width, minimum, std::max(minimum, nominal));
    if (gaps > 0.0f) {
        tracking = std::clamp((useful / size - label.width_per_px) / gaps, 0.0f, 0.31f);
    }
    const float width = size * (label.width_per_px + tracking * gaps);
    const float ratio = width / span;
    const float chord_height = (sx - left->x) * curve.sine - (sy - left->y) * curve.cosine;
    // The projected middle already follows the terrain. Preserve the bend only on the part
    // occupied by the name; avoid a pronounced arch on small, nearly square countries.
    curve.rise_px =
        std::clamp(chord_height * ratio * ratio + 0.018f * width, -0.085f * width, 0.085f * width);
    alpha = smoothstep(style.region_min_px, style.region_full_px, extent) *
            (1.0f - smoothstep(in.viewport_w * 1.04f, in.viewport_w * 1.55f, span));
    return alpha >= style.min_alpha;
}

Rect country_bounds(const PlacedLabel& placed,
                    const LabelLayoutInput& input,
                    const LabelStyle& style,
                    std::vector<TextQuadGeometry>& glyphs) {
    if (input.font_atlas == nullptr) {
        const float rx = placed.width_px * 0.5f;
        const float ry = placed.size_px * 0.61f + std::abs(placed.curve.rise_px);
        const float hw = std::abs(placed.curve.cosine) * rx + std::abs(placed.curve.sine) * ry;
        const float hh = std::abs(placed.curve.sine) * rx + std::abs(placed.curve.cosine) * ry;
        return {placed.x - hw - style.padding,
                placed.text_y - hh - style.padding,
                placed.x + hw + style.padding,
                placed.text_y + hh + style.padding};
    }
    if (!(input.font_atlas->font_px > 0.0f) || !std::isfinite(input.font_atlas->font_px)) {
        return {};
    }
    glyphs.clear();
    layout_text(*input.font_atlas,
                placed.label->text,
                placed.size_px,
                placed.x,
                placed.text_y + placed.size_px * 0.33f,
                glyphs,
                placed.spacing_em);
    if (glyphs.empty()) {
        return {};
    }
    Rect result{std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest()};
    for (auto glyph : glyphs) {
        float ax = 1.0f, ay = 0.0f;
        transform_label_glyph(placed, glyph, ax, ay);
        const float cx = glyph.x + glyph.w * 0.5f, cy = glyph.y + glyph.h * 0.5f;
        const float hw = (std::abs(ax) * glyph.w + std::abs(ay) * glyph.h) * 0.5f;
        const float hh = (std::abs(ay) * glyph.w + std::abs(ax) * glyph.h) * 0.5f;
        result.x0 = std::min(result.x0, cx - hw - style.padding);
        result.y0 = std::min(result.y0, cy - hh - style.padding);
        result.x1 = std::max(result.x1, cx + hw + style.padding);
        result.y1 = std::max(result.y1, cy + hh + style.padding);
    }
    return result;
}

/// Uniform grid over the screen holding the rectangles accepted so far.
class RectGrid {
public:
    RectGrid(float w, float h)
        : cols_(static_cast<int>(w / kCell) + 1), rows_(static_cast<int>(h / kCell) + 1) {
        cells_.resize(static_cast<std::size_t>(cols_) * static_cast<std::size_t>(rows_));
    }

    [[nodiscard]] bool overlaps_any(const Rect& r) const {
        const auto [c0, c1, r0, r1] = range(r);
        for (int y = r0; y <= r1; ++y) {
            for (int x = c0; x <= c1; ++x) {
                for (const Rect& other : cells_[index(x, y)]) {
                    if (other.overlaps(r)) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    void add(const Rect& r) {
        const auto [c0, c1, r0, r1] = range(r);
        for (int y = r0; y <= r1; ++y) {
            for (int x = c0; x <= c1; ++x) {
                cells_[index(x, y)].push_back(r);
            }
        }
    }

private:
    static constexpr float kCell = 128.0f;

    struct Range {
        int c0, c1, r0, r1;
    };
    [[nodiscard]] Range range(const Rect& r) const {
        return {std::clamp(static_cast<int>(r.x0 / kCell), 0, cols_ - 1),
                std::clamp(static_cast<int>(r.x1 / kCell), 0, cols_ - 1),
                std::clamp(static_cast<int>(r.y0 / kCell), 0, rows_ - 1),
                std::clamp(static_cast<int>(r.y1 / kCell), 0, rows_ - 1)};
    }
    [[nodiscard]] std::size_t index(int x, int y) const {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(cols_) + static_cast<std::size_t>(x);
    }

    int cols_;
    int rows_;
    std::vector<std::vector<Rect>> cells_;
};

}  // namespace

void transform_label_glyph(const PlacedLabel& label,
                           TextQuadGeometry& geometry,
                           float& axis_x,
                           float& axis_y) noexcept {
    axis_x = 1.0f;
    axis_y = 0.0f;
    if (label.width_px <= 0.0f || (label.curve.sine == 0.0f && label.curve.rise_px == 0.0f)) {
        return;
    }
    const float along = geometry.x + 0.5f * geometry.w - label.x;
    const float normal = geometry.y + 0.5f * geometry.h - label.text_y;
    const float u = 2.0f * along / label.width_px;
    const float lift = label.curve.rise_px * u * u;
    const float slope = 4.0f * label.curve.rise_px * u / label.width_px;
    const float scale = 1.0f / std::sqrt(1.0f + slope * slope);
    axis_x = (label.curve.cosine - label.curve.sine * slope) * scale;
    axis_y = (label.curve.sine + label.curve.cosine * slope) * scale;
    geometry.x =
        label.x + label.curve.cosine * along - label.curve.sine * lift - axis_y * normal - 0.5f * geometry.w;
    geometry.y = label.text_y + label.curve.sine * along + label.curve.cosine * lift + axis_x * normal -
                 0.5f * geometry.h;
}

bool label_rect_available(LabelScreenRect rect, const LabelLayoutInput& input) noexcept {
    const Rect viewport{0.0f, 0.0f, input.viewport_w, input.viewport_h};
    if (!rect.valid() || !viewport.contains(rect) ||
        (input.content_rect.valid() && !input.content_rect.contains(rect))) {
        return false;
    }
    return std::ranges::none_of(
        input.occlusions, [&](const Rect& blocked) { return blocked.valid() && blocked.overlaps(rect); });
}

std::optional<Vec3>
project_label_anchor(const Mat4& view_proj, Vec3 anchor, float viewport_w, float viewport_h) noexcept {
    const Vec4 clip = view_proj * Vec4{anchor.x, anchor.y, anchor.z, 1.0f};
    if (clip.w <= 1e-4f || clip.z < 0.0f || clip.z > clip.w) {
        return std::nullopt;
    }
    const float inverse_w = 1.0f / clip.w;
    return Vec3{(clip.x * inverse_w * 0.5f + 0.5f) * viewport_w,
                (0.5f - clip.y * inverse_w * 0.5f) * viewport_h,
                clip.z * inverse_w};
}

bool label_plate_visible(
    float x, float y, float viewport_w, float viewport_h, const LabelStyle& style) noexcept {
    return plate_rect(x, y, viewport_h, style, 0.0f).overlaps({0.0f, 0.0f, viewport_w, viewport_h});
}

float city_label_opacity(const OrbitCamera& camera) noexcept {
    const float overview_distance = camera.overview_distance();
    // County area alone leaves the largest Siberian seats and the capital visible from orbit.
    if (!(overview_distance > 0.0f)) {
        return 1.0f;
    }
    return 1.0f - smoothstep(0.52f, 0.78f, camera.distance() / overview_distance);
}

bool label_plate_available(float x,
                           float y,
                           const LabelLayoutInput& input,
                           const LabelStyle& style) noexcept {
    return input.city_opacity > 0.0f && input.city_opacity >= style.min_alpha &&
           label_rect_available(plate_rect(x, y, input.viewport_h, style, 0.0f), input);
}

LabelLayoutStats layout_labels(std::span<const MapLabel> labels,
                               const LabelLayoutInput& in,
                               const LabelStyle& style,
                               std::vector<PlacedLabel>& out) {
    out.clear();
    LabelLayoutStats stats;
    stats.candidates = labels.size();

    std::vector<Candidate> candidates;
    candidates.reserve(labels.size());
    std::vector<PlacedLabel> choices;
    choices.reserve(labels.size());
    std::vector<TextQuadGeometry> glyphs;
    bool have_plate = false;
    float plate_x = 0.0f;
    float plate_y = 0.0f;
    for (const MapLabel& label : labels) {
        if (label.kind == LabelKind::Province && in.city_opacity <= 0.0f) {
            ++stats.hidden_zoom;
            continue;
        }
        const auto projected = project_label_anchor(in.view_proj, label.anchor, in.viewport_w, in.viewport_h);
        if (!projected) {
            ++stats.hidden_offscreen;
            continue;
        }
        const float sx = projected->x;
        const float sy = projected->y;

        const bool bounded_cities = in.content_rect.valid() || !in.occlusions.empty();
        if (in.selected_id != 0 && label.kind == LabelKind::Province && label.id == in.selected_id &&
            (bounded_cities ? label_plate_available(sx, sy, in, style)
                            : label_plate_visible(sx, sy, in.viewport_w, in.viewport_h, style))) {
            ++stats.hidden_selected;
            have_plate = true;
            plate_x = sx;
            plate_y = sy;
            continue;
        }

        const float dist = std::max(length(in.eye - label.anchor), 1e-3f);
        const float extent_px = label.world_extent * in.pixels_per_unit_at_one / dist;

        float alpha = 0.0f;
        float size = 0.0f;
        float priority = 0.0f;
        const bool capital = label.seat_rank == mapdata::SettlementRank::Capital;
        const bool town = label.seat_rank == mapdata::SettlementRank::Town;
        const bool shaped =
            label.kind == LabelKind::Region && length(label.path_end - label.path_start) > 0.0f;
        const float gaps = label.text.size() > 1 ? static_cast<float>(label.text.size() - 1) : 0.0f;
        float spacing =
            label.kind == LabelKind::Province ? style.province_spacing_em : style.region_spacing_em;
        LabelCurve curve;
        if (label.kind == LabelKind::Province) {
            alpha = smoothstep(style.province_min_px, style.province_full_px, extent_px);
            size =
                std::clamp(extent_px * style.size_factor, style.province_min_size, style.province_max_size);
            priority = 1.0f;
            if (capital) {
                size = style.province_max_size;
                priority = 1.9f;
                alpha = 1.0f;
            } else if (town) {
                priority = 1.25f;
                alpha = smoothstep(style.province_min_px * 0.72f, style.province_full_px * 0.83f, extent_px);
            }
        } else if (shaped) {
            if (!fit_territory(label, in, style, sx, sy, extent_px, gaps, size, spacing, alpha, curve)) {
                ++stats.hidden_zoom;
                continue;
            }
            priority = 2.0f;
        } else {
            alpha =
                smoothstep(style.region_min_px, style.region_full_px, extent_px) *
                (1.0f - smoothstep(style.region_fade_out_start_px, style.region_fade_out_end_px, extent_px));
            size = std::clamp(extent_px * style.size_factor, style.region_min_size, style.region_max_size);
            priority = 2.0f;
        }
        if (in.highlighted_id != 0 && label.kind == LabelKind::Province && label.id == in.highlighted_id) {
            alpha = 1.0f;
            priority = 3.0f;
        }
        if (label.kind == LabelKind::Province) {
            alpha *= in.city_opacity;
        }
        if (alpha < style.min_alpha) {
            ++stats.hidden_zoom;
            continue;
        }
        if (label.kind == LabelKind::Region) {
            if (in.font_atlas != nullptr &&
                (!(in.font_atlas->font_px > 0.0f) || !std::isfinite(in.font_atlas->font_px) ||
                 std::ranges::none_of(label.text, [&](char32_t cp) {
                     const auto* glyph = in.font_atlas->find(cp);
                     return glyph != nullptr && glyph->width > 0.0f && glyph->height > 0.0f;
                 }))) {
                ++stats.hidden_offscreen;
                continue;
            }
            Candidate candidate{&label, priority * 1.0e6f + extent_px, choices.size(), 0};
            constexpr std::size_t kMaxChoices = 8;
            const auto consider = [&](const LabelTerritoryPath* path, float shrink) {
                float cx = sx, cy = sy, chosen_size = size, tracking = spacing;
                LabelCurve chosen_curve = curve;
                if (path != nullptr) {
                    const auto middle =
                        project_label_anchor(in.view_proj, path->middle, in.viewport_w, in.viewport_h);
                    if (!middle) {
                        return;
                    }
                    cx = middle->x;
                    cy = middle->y;
                }
                // A whole word cannot be placed behind a panel or outside the view.
                // Reject such centres before glyph layout, including at the later sizes.
                if (!label_rect_available({cx - 0.5f, cy - 0.5f, cx + 0.5f, cy + 0.5f}, in)) {
                    return;
                }
                if (path != nullptr) {
                    float ignored_alpha = alpha;
                    if (!fit_territory(label,
                                       in,
                                       style,
                                       cx,
                                       cy,
                                       extent_px,
                                       gaps,
                                       chosen_size,
                                       tracking,
                                       ignored_alpha,
                                       chosen_curve,
                                       path)) {
                        return;
                    }
                }
                if (!(chosen_size > 0.0f) || !std::isfinite(chosen_size)) {
                    return;
                }
                if (shaped) {
                    const float minimum = std::max(13.0f, style.region_min_size * 0.72f);
                    const float reduced = std::max(minimum, chosen_size * shrink);
                    const float ratio = reduced / chosen_size;
                    chosen_size = reduced;
                    chosen_curve.rise_px *= ratio * ratio;
                }
                const float chosen_width = (label.width_per_px + gaps * tracking) * chosen_size;
                if (!(chosen_width > 0.0f) || !std::isfinite(chosen_width)) {
                    return;
                }
                PlacedLabel placed{
                    &label, cx, cy, chosen_size, alpha, chosen_width, cy, 0.0f, tracking, 0.0f, chosen_curve};
                placed.bounds = country_bounds(placed, in, style, glyphs);
                if (label_rect_available(placed.bounds, in)) {
                    choices.push_back(placed);
                    ++candidate.count;
                }
            };
            for (const float shrink : {1.0f, 0.86f, 0.72f, 0.0f}) {
                consider(nullptr, shrink);
                for (const auto& path : label.alternatives) {
                    if (candidate.count >= kMaxChoices) {
                        break;
                    }
                    consider(&path, shrink);
                }
                if (!shaped || candidate.count >= kMaxChoices) {
                    break;
                }
            }
            if (candidate.count == 0) {
                ++stats.hidden_offscreen;
            } else {
                candidates.push_back(candidate);
            }
            continue;
        }
        const float width = (label.width_per_px + gaps * spacing) * size;
        const bool marker = style.province_marker && label.kind == LabelKind::Province;
        const bool inline_name = marker && label.seat_rank.has_value();
        const float marker_px = marker ? size * (capital ? 1.04f : style.marker_em) : 0.0f;
        float text_y = marker && !inline_name ? sy + size * style.marker_dy_em : sy;
        const float underlay = label.kind == LabelKind::Province ? size * style.province_underlay_em : 0.0f;
        const float offset = inline_name ? 0.5f * (width + marker_px) + size * 0.32f : 0.0f;
        // Put the name to the left only where placing it on the right would clip a word.
        const float right_edge = in.content_rect.valid() ? in.content_rect.x1 : in.viewport_w;
        float tx = sx + (sx + offset + width * 0.5f + underlay <= right_edge ? offset : -offset);
        const float rx = width * 0.5f + underlay;
        const float ry = size * (underlay > 0.0f ? 0.79f : 0.61f) + std::abs(curve.rise_px);
        const float half_w = std::abs(curve.cosine) * rx + std::abs(curve.sine) * ry;
        const float half_h = std::abs(curve.sine) * rx + std::abs(curve.cosine) * ry;
        const float radius = marker_px * 0.5f;
        const auto bounds = [&] {
            return Rect{std::min(tx - half_w, sx - radius) - style.padding,
                        std::min(text_y - half_h, sy - radius) - style.padding,
                        std::max(tx + half_w, sx + radius) + style.padding,
                        std::max(text_y + half_h, sy + radius) + style.padding};
        };
        Rect rect = bounds();
        if (label.kind == LabelKind::Province && bounded_cities) {
            if (!label_rect_available(rect, in) && inline_name) {
                tx = 2.0f * sx - tx;
                rect = bounds();
            } else if (!label_rect_available(rect, in) && marker) {
                text_y = sy - size * style.marker_dy_em;
                rect = bounds();
            }
            if (!label_rect_available(rect, in)) {
                ++stats.hidden_offscreen;
                continue;
            }
        }
        if (!rect.overlaps({0.0f, 0.0f, in.viewport_w, in.viewport_h})) {
            ++stats.hidden_offscreen;
            continue;
        }
        const PlacedLabel placed{
            &label, tx, sy, size, alpha, width, text_y, marker_px, spacing, sx - tx, curve, rect};
        candidates.push_back({&label, priority * 1.0e6f + extent_px, choices.size(), 1});
        choices.push_back(placed);
    }

    // Most important first; ties broken by id so the result is stable between frames.
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (a.rank != b.rank) {
            return a.rank > b.rank;
        }
        return a.label->id < b.label->id;
    });

    RectGrid grid(in.viewport_w, in.viewport_h);
    if (have_plate) {
        grid.add(plate_rect(plate_x, plate_y, in.viewport_h, style, style.padding));
    }
    for (const Candidate& c : candidates) {
        const auto options = std::span<const PlacedLabel>(choices).subspan(c.first, c.count);
        const auto choice =
            std::ranges::find_if(options, [&](const PlacedLabel& p) { return !grid.overlaps_any(p.bounds); });
        if (choice == options.end()) {
            ++stats.hidden_overlap;
            continue;
        }
        grid.add(choice->bounds);
        out.push_back(*choice);
    }
    stats.placed = out.size();
    return stats;
}

}  // namespace pat::engine
