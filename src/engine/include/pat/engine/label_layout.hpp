#pragma once

#include "pat/engine/math.hpp"
#include "pat/mapdata/map_places.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Map label placement (E3-T05): which labels are visible for the current camera, how big they are and
// which of them survive overlap culling. Pure CPU code, independent of the renderer.

namespace pat::engine {

class OrbitCamera;
struct SdfAtlas;
struct TextQuadGeometry;

enum class LabelKind : std::uint8_t {
    Region,    ///< a group of provinces; visible when zoomed out
    Province,  ///< one province; visible when zoomed in
};

struct LabelScreenRect {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    [[nodiscard]] bool valid() const noexcept { return x1 > x0 && y1 > y0; }
    [[nodiscard]] bool overlaps(const LabelScreenRect& other) const noexcept {
        return x0 < other.x1 && other.x0 < x1 && y0 < other.y1 && other.y0 < y1;
    }
    [[nodiscard]] bool contains(const LabelScreenRect& other) const noexcept {
        return other.x0 >= x0 && other.y0 >= y0 && other.x1 <= x1 && other.y1 <= y1;
    }
};

struct LabelTerritoryPath {
    Vec3 start{}, middle{}, end{};
};

struct MapLabel {
    std::uint32_t id = 0;
    LabelKind kind = LabelKind::Province;
    std::u32string text;
    Vec3 anchor;                ///< world position the label is attached to (on the terrain)
    float world_extent = 0.0f;  ///< approximate width of the labelled area in world units
    float width_per_px = 0.0f;  ///< text width at a font size of 1 px (precomputed from the font)
    Vec3 path_start{};          ///< territory chord, with anchor on the centre of its curve
    Vec3 path_end{};
    std::optional<mapdata::SettlementRank> seat_rank{};
    /// Load-time subarcs of the same owned mainland path, nearest to its middle first.
    /// Layout may use these instead of dragging a clipped name in screen space.
    std::vector<LabelTerritoryPath> alternatives;
};

struct LabelStyle {
    // Province labels fade in when the province is this wide on screen (pixels).
    float province_min_px = 45.0f;
    float province_full_px = 75.0f;
    // Region labels fade in at a smaller size and fade out again when provinces take over.
    float region_min_px = 70.0f;
    float region_full_px = 110.0f;
    float region_fade_out_start_px = 520.0f;
    float region_fade_out_end_px = 820.0f;
    // Font size follows the labelled area: size = clamp(extent_px * size_factor, min, max).
    float size_factor = 0.20f;
    float province_min_size = 11.0f;
    float province_max_size = 28.0f;
    float region_min_size = 18.0f;
    float region_max_size = 46.0f;
    float padding = 4.0f;     ///< extra space kept free around a label (pixels)
    float min_alpha = 0.04f;  ///< labels fainter than this are dropped

    // Letter-spacing (tracking) as a fraction of the font size: the region names of the art direction are
    // set wide (board 01: 5 px on 27 px). Zero keeps the glyph advances of the font.
    float region_spacing_em = 0.0f;
    float province_spacing_em = 0.0f;
    // Real settlement names sit beside their marker (a star for the capital). A province without
    // a known settlement keeps its name below the marker at the interior anchor.
    bool province_marker = false;
    float province_underlay_em = 0.0f;  ///< Extra horizontal room per side for the soft text field.
    float marker_em = 1.04f;     ///< marker size relative to the label's font size (24 px on 23 px type)
    float marker_dy_em = 1.35f;  ///< distance from the marker centre to the centre of the name line
    // Room kept free around the UI plate of the selected province (design pixels of a 1080-pixel-high
    // screen, scaled with the screen height): the plate hangs below the marker, see ui::MapOverlays.
    float plate_half_width = 103.5f;
    float plate_top = -12.0f;
    float plate_bottom = 72.0f;
};

struct LabelLayoutInput {
    Mat4 view_proj = Mat4::identity();
    Vec3 eye;
    float viewport_w = 1.0f;
    float viewport_h = 1.0f;
    /// Pixels covered by one world unit at distance 1 (viewport_h / (2 tan(fov_y / 2))).
    float pixels_per_unit_at_one = 1.0f;
    /// The province whose holding plate is shown by the UI (`ui::MapOverlays`): its label is not drawn (the
    /// plate and marker replace it) and the plate's area is kept free of other labels. 0 = none.
    std::uint32_t selected_id = 0;
    /// Selected province when no UI plate replaces it: highest priority within the city layer.
    /// May also equal selected_id; the visible plate still takes precedence.
    std::uint32_t highlighted_id = 0;
    /// Opt-in complete city/marker placement within this framebuffer-pixel rectangle.
    /// Empty retains the legacy partial-edge city policy. Countries always fit the viewport.
    LabelScreenRect content_rect{};
    /// Visible HUD/panel rectangles in framebuffer pixels. Country names must fit
    /// completely, including their curved glyph quads and halo padding.
    std::span<const LabelScreenRect> occlusions{};
    /// Optional real glyph metrics. MapLabelRenderer supplies its atlas automatically.
    const SdfAtlas* font_atlas = nullptr;
    /// Global fade shared by names, marks and selection. Independent of a county's area.
    float city_opacity = 1.0f;
};

/// Fade settlements together on the way to the full extent of the countries.
[[nodiscard]] float city_label_opacity(const OrbitCamera& camera) noexcept;

/// A complete screen rectangle fits the viewport/content area and avoids visible UI.
[[nodiscard]] bool label_rect_available(LabelScreenRect rect, const LabelLayoutInput& input) noexcept;

/// Project a shared world anchor into framebuffer pixels; reject points outside the depth clip range.
[[nodiscard]] std::optional<Vec3>
project_label_anchor(const Mat4& view_proj, Vec3 anchor, float viewport_w, float viewport_h) noexcept;
/// Whether selected plate/marker bounds intersect the viewport, without overlap padding.
[[nodiscard]] bool
label_plate_visible(float x, float y, float viewport_w, float viewport_h, const LabelStyle& style) noexcept;
/// Complete selected UI plate fits the same free area as city labels.
[[nodiscard]] bool
label_plate_available(float x, float y, const LabelLayoutInput& input, const LabelStyle& style) noexcept;

/// Screen basis shared by collision checks and the shaped line of text.
struct LabelCurve {
    float cosine = 1.0f;
    float sine = 0.0f;
    float rise_px = 0.0f;  ///< signed displacement of the two ends from the middle
};

struct PlacedLabel {
    const MapLabel* label = nullptr;
    float x = 0.0f;  ///< screen centre, pixels
    float y = 0.0f;
    float size_px = 0.0f;
    float alpha = 1.0f;
    float width_px = 0.0f;
    float text_y = 0.0f;      ///< vertical centre of the text line, in pixels
    float marker_px = 0.0f;   ///< size of the city marker centred on (x + marker_dx, y); 0 = none
    float spacing_em = 0.0f;  ///< letter-spacing used for `width_px`, as a fraction of `size_px`
    float marker_dx = 0.0f;   ///< marker relative to the centre of an inline city name
    LabelCurve curve{};
    LabelScreenRect bounds{};  ///< Complete collision/visibility bound, including padding.
};

/// One authoritative curved-glyph transform, shared by visibility/collisions and drawing.
void transform_label_glyph(const PlacedLabel& label,
                           TextQuadGeometry& geometry,
                           float& axis_x,
                           float& axis_y) noexcept;

struct LabelLayoutStats {
    std::size_t candidates = 0;
    std::size_t placed = 0;
    std::size_t hidden_offscreen = 0;
    std::size_t hidden_zoom = 0;
    std::size_t hidden_overlap = 0;
    std::size_t hidden_selected = 0;  ///< the label of the selected province (replaced by the UI plate)
};

/// Computes the labels to draw. `out` is cleared first and ordered by descending priority (highlighted
/// province, regions, other provinces). Deterministic for the same input.
LabelLayoutStats layout_labels(std::span<const MapLabel> labels,
                               const LabelLayoutInput& input,
                               const LabelStyle& style,
                               std::vector<PlacedLabel>& out);

}  // namespace pat::engine
