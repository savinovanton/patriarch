#pragma once

#include "pat/engine/math.hpp"

namespace pat::engine {

class HeightfieldPicker;

/// Axis-aligned extent in map world units. An empty extent leaves navigation unrestricted.
struct CameraBounds {
    float min_x = 0.0f;
    float min_y = 0.0f;
    float max_x = 0.0f;
    float max_y = 0.0f;

    [[nodiscard]] bool valid() const noexcept { return max_x > min_x && max_y > min_y; }
};

struct CameraLimits {
    float map_width = 1000.0f;  ///< The focus point is kept inside the map (plus `margin`).
    float map_height = 500.0f;
    float margin = 0.0f;
    float min_distance = 40.0f;  ///< Closest zoom: eye-to-focus distance.
    float max_distance = 4000.0f;
    float far_pitch = 1.30f;   ///< Pitch (radians above the horizon) when fully zoomed out (almost top-down).
    float near_pitch = 0.62f;  ///< Pitch when fully zoomed in.
    float min_pitch = 0.20f;   ///< Hard limits for the player's manual tilt.
    float max_pitch =
        1.50f;  ///< Geographic tabletop navigation extends the upper limit to exactly 90 degrees.
    /// Optional distance at which automatic tilt and map fading reach their near values.
    /// Zooming in further changes only the distance, preserving existing camera paths.
    float near_style_distance = 0.0f;
    float far_style_distance = 0.0f;  ///< Zero follows max_distance, even for custom capture limits.
    CameraBounds gameplay_bounds;     ///< Union of all polity extents; empty for unrestricted captures.
    /// Opt-in full physical raster for geographic panning with valid gameplay_bounds,
    /// independent of the polity zoom limit.
    /// Intentional edge pans may expose at most 12% of the viewport per physical boundary.
    /// With gameplay_bounds, strategic views are top-down and ease to near_pitch on approach.
    CameraBounds geographic_bounds;

    /// Constrain the visible ground to the polity extent, preserving the existing map detail curve.
    /// Without an extent, retain the regional zoom limit used by generated and simple test maps.
    void limit_gameplay_zoom(CameraBounds bounds = {}) noexcept;
};

/// Orbit camera around a focus point on the ground. Zooming moves towards the cursor and automatically
/// tilts the view (almost top-down when far, oblique when close); the player can add a tilt bias and
/// rotate freely. Panning has inertia. Everything is in world units (see terrain.hpp).
class OrbitCamera {
public:
    explicit OrbitCamera(const CameraLimits& limits);

    [[nodiscard]] Vec3 focus() const noexcept { return focus_; }
    [[nodiscard]] float distance() const noexcept { return distance_; }
    /// Reference distance for the political overview. The complete geographic map has
    /// a tighter, aspect-dependent cutoff than the far end of the terrain style curve.
    [[nodiscard]] float overview_distance() const noexcept {
        return tabletop_distance_ > 0.0f ? tabletop_distance_ : limits_.max_distance;
    }
    [[nodiscard]] float yaw() const noexcept { return yaw_; }
    [[nodiscard]] float pitch() const noexcept;
    [[nodiscard]] float fov_y() const noexcept { return fov_y_; }
    /// 0 = near style or closer, 1 = fully zoomed out (logarithmic).
    [[nodiscard]] float zoom_fraction() const noexcept;

    [[nodiscard]] Vec3 eye() const noexcept;
    [[nodiscard]] Mat4 view() const noexcept;
    [[nodiscard]] Mat4 projection(float aspect) const noexcept;
    [[nodiscard]] Mat4 view_projection(float aspect) const noexcept { return projection(aspect) * view(); }
    [[nodiscard]] float near_plane() const noexcept;
    [[nodiscard]] float far_plane() const noexcept;
    /// Ground footprint on the horizontal plane through the focus, including automatic/manual tilt.
    /// Empty when the horizon is in view (only possible for unrestricted capture cameras).
    [[nodiscard]] CameraBounds visible_ground_bounds() const noexcept;
    /// Call before navigation when the drawable viewport changes. Does not affect capture limits.
    void set_viewport_aspect(float aspect) noexcept;

    void set_focus(float x, float y);
    /// Height of the ground below the focus; keeps the orbit centre on the terrain.
    void set_focus_height(float z) noexcept;
    /// Ease over uneven terrain during navigation. Explicit set_focus jumps start at ground level.
    void follow_terrain(const HeightfieldPicker& picker, float dt) noexcept;
    void set_distance(float d);
    void set_yaw(float yaw) noexcept;
    /// Tilt over the automatic pitch, radians (positive: towards the top-down view; clamped like `rotate`).
    void set_tilt_bias(float tilt) noexcept;

    /// Drags the ground with the cursor. `dt` (seconds) feeds the inertia estimate.
    void drag_pan(float dx_pixels, float dy_pixels, float viewport_height_pixels, float dt);
    /// Call when the pan drag ends: the camera keeps gliding and slows down.
    void release_pan() noexcept { dragging_ = false; }
    void begin_pan() noexcept {
        dragging_ = true;
        velocity_x_ = velocity_y_ = 0.0f;
    }
    /// Keyboard/edge scrolling in screen directions (right, forward) at `speed` world units per second.
    void move(float right, float forward, float speed, float dt);

    void rotate(float delta_yaw, float delta_tilt);
    /// Zooms by `steps` wheel notches (positive = closer) keeping `ground_point` under the cursor.
    void zoom_towards(Vec3 ground_point, float steps);

    /// Advances inertia.
    void update(float dt);

private:
    [[nodiscard]] bool tabletop_navigation() const noexcept;
    [[nodiscard]] float zoom_fraction_at(float distance) const noexcept;
    [[nodiscard]] float normal_pitch_at(float distance) const noexcept;
    [[nodiscard]] float pitch_at(float distance) const noexcept;
    [[nodiscard]] float navigation_pitch_floor() const noexcept;
    [[nodiscard]] CameraBounds
    ground_offsets(float distance, float plane_height, float outside_fraction = 0.0f) const noexcept;
    [[nodiscard]] CameraBounds ground_offsets_at_pitch(float distance,
                                                       float plane_height,
                                                       float pitch,
                                                       float outside_fraction = 0.0f) const noexcept;
    [[nodiscard]] CameraBounds navigation_offsets(float distance, float outside_fraction) const noexcept;
    [[nodiscard]] CameraBounds navigation_bounds() const noexcept;
    void constrain_view() noexcept;
    void clamp_focus(bool intentional_pan = false) noexcept;

    CameraLimits limits_;
    Vec3 focus_;
    float distance_;
    float yaw_ = 0.0f;
    float tilt_bias_ = 0.0f;
    float tabletop_distance_ = 0.0f;  // Cached original polity cap, invalidated by aspect/yaw/manual tilt.
    float fov_y_ = 0.8f;              // ~46 degrees
    float viewport_aspect_ = 16.0f / 9.0f;
    float velocity_x_ = 0.0f;
    float velocity_y_ = 0.0f;
    bool dragging_ = false;
    float height_velocity_ = 0.0f;
    bool height_initialized_ = false;
    bool edge_pan_ = false;
};

/// World-space ray through a pixel of a viewport. Returns false if the matrix is singular.
[[nodiscard]] bool make_pick_ray(const Mat4& view_proj,
                                 float pixel_x,
                                 float pixel_y,
                                 float viewport_w,
                                 float viewport_h,
                                 Vec3& origin,
                                 Vec3& direction);

}  // namespace pat::engine
