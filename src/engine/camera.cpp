#include "pat/engine/camera.hpp"

#include "pat/engine/terrain.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace pat::engine {

namespace {

constexpr float kZoomStep = 0.86f;  // distance multiplier per wheel notch
// Leave half a percentage point below the 12% limit for projection round-off at
// close zoom, especially in the far corner of an ultra-wide geographic map.
constexpr float kEdgeAreaFraction = 0.115f;
constexpr float kTopDownPitch = 1.5707963267948966f;

// On a horizontal plane a screen ray's coordinate is (a*u + b*v + c)/(d + e*v).
// Its boundary is a straight line in screen space, so clipping the square gives an exact
// projected area, including perspective and arbitrary camera rotation.
struct GroundCoordinate {
    float a, b, c, d, e;

    float at(float u, float v) const noexcept { return (a * u + b * v + c) / std::max(d + e * v, 0.001f); }

    float area_below(float coordinate) const noexcept {
        struct Point {
            float x, y;
        };
        constexpr std::array<Point, 4> square{{{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}}};
        std::array<Point, 8> clipped{};
        std::size_t count = 0;
        const auto side = [&](Point p) { return a * p.x + (b - coordinate * e) * p.y + c - coordinate * d; };
        Point previous = square.back();
        float previous_side = side(previous);
        for (const Point current : square) {
            const float current_side = side(current);
            if ((previous_side <= 0.0f) != (current_side <= 0.0f)) {
                const float t = previous_side / (previous_side - current_side);
                clipped[count++] = {previous.x + (current.x - previous.x) * t,
                                    previous.y + (current.y - previous.y) * t};
            }
            if (current_side <= 0.0f) {
                clipped[count++] = current;
            }
            previous = current;
            previous_side = current_side;
        }
        float twice_area = 0.0f;
        for (std::size_t i = 0; i < count; ++i) {
            const Point p = clipped[i];
            const Point q = clipped[(i + 1) % count];
            twice_area += p.x * q.y - q.x * p.y;
        }
        return std::abs(twice_area) * 0.125f;  // square area is four
    }

    float quantile(float fraction, float lo, float hi) const noexcept {
        for (int i = 0; i < 24; ++i) {
            const float mid = (lo + hi) * 0.5f;
            if (area_below(mid) < fraction) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        // Conservative endpoints keep the permitted outside area at or below the fraction.
        return fraction < 0.5f ? lo : hi;
    }
};

float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

}  // namespace

void CameraLimits::limit_gameplay_zoom(CameraBounds bounds) noexcept {
    if (far_style_distance <= 0.0f) {
        far_style_distance = max_distance;
    }
    gameplay_bounds = bounds;
    if (gameplay_bounds.valid()) {
        return;
    }
    const float regional_view = 0.6f * std::min(map_width, map_height);
    max_distance = std::max(min_distance, std::min(regional_view, max_distance));
}

OrbitCamera::OrbitCamera(const CameraLimits& limits)
    : limits_(limits), focus_{limits.map_width * 0.5f, limits.map_height * 0.5f, 0.0f},
      distance_(limits.max_distance) {
    constrain_view();
}

float OrbitCamera::zoom_fraction() const noexcept {
    return zoom_fraction_at(distance_);
}

float OrbitCamera::zoom_fraction_at(float distance) const noexcept {
    const float far_style =
        limits_.far_style_distance > 0.0f ? limits_.far_style_distance : limits_.max_distance;
    if (far_style <= limits_.min_distance) {
        return 0.0f;
    }
    const float near_style = limits_.near_style_distance < far_style
                                 ? std::max(limits_.min_distance, limits_.near_style_distance)
                                 : limits_.min_distance;
    const float lo = std::log(near_style);
    const float hi = std::log(far_style);
    return std::clamp((std::log(distance) - lo) / (hi - lo), 0.0f, 1.0f);
}

float OrbitCamera::pitch() const noexcept {
    return pitch_at(distance_);
}

float OrbitCamera::navigation_pitch_floor() const noexcept {
    // Keep the entire gameplay viewport below the horizon. Capture cameras retain their full tilt.
    return limits_.gameplay_bounds.valid()
               ? std::min(limits_.max_pitch,
                          std::max({limits_.min_pitch, limits_.near_pitch, fov_y_ * 0.5f + 0.05f}))
               : limits_.min_pitch;
}

bool OrbitCamera::tabletop_navigation() const noexcept {
    return limits_.gameplay_bounds.valid() && limits_.geographic_bounds.valid();
}

float OrbitCamera::normal_pitch_at(float distance) const noexcept {
    const float automatic = lerp(limits_.near_pitch, limits_.far_pitch, zoom_fraction_at(distance));
    return std::clamp(automatic + tilt_bias_, navigation_pitch_floor(), limits_.max_pitch);
}

float OrbitCamera::pitch_at(float distance) const noexcept {
    if (!tabletop_navigation() || tabletop_distance_ <= limits_.min_distance) {
        return normal_pitch_at(distance);
    }
    const float near_style = limits_.near_style_distance < tabletop_distance_
                                 ? std::max(limits_.min_distance, limits_.near_style_distance)
                                 : limits_.min_distance;
    // Reach a flat strategic plateau before the polity cap. Both ends of the
    // logarithmic approach have zero slope, including the near facade view.
    const float fraction = std::clamp(
        std::log(distance / near_style) / std::log(tabletop_distance_ / near_style) / 0.75f, 0.0f, 1.0f);
    const float blend = fraction * fraction * (3.0f - 2.0f * fraction);
    const float automatic = fraction == 1.0f ? kTopDownPitch : lerp(limits_.near_pitch, kTopDownPitch, blend);
    return std::clamp(
        automatic + tilt_bias_, std::min(navigation_pitch_floor(), kTopDownPitch), kTopDownPitch);
}

Vec3 OrbitCamera::eye() const noexcept {
    const float p = pitch();
    const float horizontal = distance_ * (p == kTopDownPitch ? 0.0f : std::cos(p));
    // Forward on the ground (the way the camera looks) is (sin yaw, -cos yaw): yaw 0 looks north.
    return {focus_.x - std::sin(yaw_) * horizontal,
            focus_.y + std::cos(yaw_) * horizontal,
            focus_.z + distance_ * std::sin(p)};
}

Mat4 OrbitCamera::view() const noexcept {
    if (tabletop_navigation()) {
        const float p = pitch();
        // The orbit's own north/up basis remains defined at exactly 90 degrees.
        // World-Z up would become parallel to the viewing direction there.
        const Vec3 up{std::sin(yaw_) * std::sin(p),
                      -std::cos(yaw_) * std::sin(p),
                      p == kTopDownPitch ? 0.0f : std::cos(p)};
        return look_at(eye(), focus_, up);
    }
    return look_at(eye(), focus_, {0.0f, 0.0f, 1.0f});
}

float OrbitCamera::near_plane() const noexcept {
    return std::max(0.5f, distance_ * 0.02f);
}

float OrbitCamera::far_plane() const noexcept {
    return distance_ + std::max(limits_.map_width, limits_.map_height) * 2.0f;
}

Mat4 OrbitCamera::projection(float aspect) const noexcept {
    return perspective(fov_y_, aspect, near_plane(), far_plane());
}

void OrbitCamera::clamp_focus(bool intentional_pan) noexcept {
    CameraBounds allowed{-limits_.margin,
                         -limits_.margin,
                         limits_.map_width + limits_.margin,
                         limits_.map_height + limits_.margin};
    if (limits_.gameplay_bounds.valid() && limits_.geographic_bounds.valid()) {
        const CameraBounds& bounds = limits_.geographic_bounds;
        const CameraBounds full = navigation_offsets(distance_, 0.0f);
        const bool inside = focus_.x + full.min_x >= bounds.min_x && focus_.x + full.max_x <= bounds.max_x &&
                            focus_.y + full.min_y >= bounds.min_y && focus_.y + full.max_y <= bounds.max_y;
        if (intentional_pan || inside) {
            edge_pan_ = !inside;
        }
        const CameraBounds offsets = edge_pan_ ? navigation_offsets(distance_, kEdgeAreaFraction) : full;
        allowed = {std::max(bounds.min_x, bounds.min_x - offsets.min_x),
                   std::max(bounds.min_y, bounds.min_y - offsets.min_y),
                   std::min(bounds.max_x, bounds.max_x - offsets.max_x),
                   std::min(bounds.max_y, bounds.max_y - offsets.max_y)};
    } else if (limits_.gameplay_bounds.valid()) {
        const CameraBounds bounds = navigation_bounds();
        const CameraBounds offsets = ground_offsets(distance_, focus_.z);
        allowed = {bounds.min_x - offsets.min_x,
                   bounds.min_y - offsets.min_y,
                   bounds.max_x - offsets.max_x,
                   bounds.max_y - offsets.max_y};
    }
    // A tiny map can be smaller than the minimum zoom's footprint. Centre that axis.
    if (allowed.min_x > allowed.max_x) {
        allowed.min_x = allowed.max_x = (allowed.min_x + allowed.max_x) * 0.5f;
    }
    if (allowed.min_y > allowed.max_y) {
        allowed.min_y = allowed.max_y = (allowed.min_y + allowed.max_y) * 0.5f;
    }
    if (limits_.geographic_bounds.valid() && limits_.gameplay_bounds.valid()) {
        const CameraBounds& bounds = limits_.geographic_bounds;
        allowed.min_x = std::clamp(allowed.min_x, bounds.min_x, bounds.max_x);
        allowed.max_x = std::clamp(allowed.max_x, bounds.min_x, bounds.max_x);
        allowed.min_y = std::clamp(allowed.min_y, bounds.min_y, bounds.max_y);
        allowed.max_y = std::clamp(allowed.max_y, bounds.min_y, bounds.max_y);
    }
    const float x = std::clamp(focus_.x, allowed.min_x, allowed.max_x);
    const float y = std::clamp(focus_.y, allowed.min_y, allowed.max_y);
    if (x != focus_.x) {
        velocity_x_ = 0.0f;
    }
    if (y != focus_.y) {
        velocity_y_ = 0.0f;
    }
    focus_.x = x;
    focus_.y = y;
}

CameraBounds
OrbitCamera::ground_offsets(float distance, float plane_height, float outside_fraction) const noexcept {
    return ground_offsets_at_pitch(distance, plane_height, pitch_at(distance), outside_fraction);
}

CameraBounds OrbitCamera::ground_offsets_at_pitch(float distance,
                                                  float plane_height,
                                                  float p,
                                                  float outside_fraction) const noexcept {
    const float sine = std::sin(p);
    const float cosine = p == kTopDownPitch ? 0.0f : std::cos(p);
    const float yaw_sine = std::sin(yaw_);
    const float yaw_cosine = std::cos(yaw_);
    const float tangent = std::tan(fov_y_ * 0.5f);
    const float height = focus_.z - plane_height;
    const float eye_height = distance * sine + height;
    const float forward_slope = tangent * (distance + height * sine);
    const GroundCoordinate x{yaw_cosine * viewport_aspect_ * tangent * eye_height,
                             yaw_sine * forward_slope,
                             yaw_sine * height * cosine,
                             sine,
                             -tangent * cosine};
    const GroundCoordinate y{yaw_sine * viewport_aspect_ * tangent * eye_height,
                             -yaw_cosine * forward_slope,
                             -yaw_cosine * height * cosine,
                             sine,
                             -tangent * cosine};
    CameraBounds result;
    for (const float sy : {-1.0f, 1.0f}) {
        for (const float sx : {-1.0f, 1.0f}) {
            result.min_x = std::min(result.min_x, x.at(sx, sy));
            result.min_y = std::min(result.min_y, y.at(sx, sy));
            result.max_x = std::max(result.max_x, x.at(sx, sy));
            result.max_y = std::max(result.max_y, y.at(sx, sy));
        }
    }
    if (outside_fraction > 0.0f) {
        result = {x.quantile(outside_fraction, result.min_x, result.max_x),
                  y.quantile(outside_fraction, result.min_y, result.max_y),
                  x.quantile(1.0f - outside_fraction, result.min_x, result.max_x),
                  y.quantile(1.0f - outside_fraction, result.min_y, result.max_y)};
    }
    return result;
}

CameraBounds OrbitCamera::navigation_offsets(float distance, float outside_fraction) const noexcept {
    CameraBounds result = ground_offsets(distance, focus_.z, outside_fraction);
    if (limits_.geographic_bounds.valid() && focus_.z > 0.0f) {
        const CameraBounds coast = ground_offsets(distance, 0.0f, outside_fraction);
        result.min_x = std::min(result.min_x, coast.min_x);
        result.min_y = std::min(result.min_y, coast.min_y);
        result.max_x = std::max(result.max_x, coast.max_x);
        result.max_y = std::max(result.max_y, coast.max_y);
    }
    return result;
}

CameraBounds OrbitCamera::visible_ground_bounds() const noexcept {
    if (pitch() <= fov_y_ * 0.5f) {
        return {};  // A capture with the horizon in view has no finite ground footprint.
    }
    const CameraBounds offsets = ground_offsets(distance_, focus_.z);
    return {focus_.x + offsets.min_x,
            focus_.y + offsets.min_y,
            focus_.x + offsets.max_x,
            focus_.y + offsets.max_y};
}

CameraBounds OrbitCamera::navigation_bounds() const noexcept {
    const float p = navigation_pitch_floor();
    const float tangent = std::tan(fov_y_ * 0.5f);
    const float denominator = std::max(std::sin(p) - tangent * std::cos(p), 0.001f);
    // A fixed close-view gutter lets every border county be centred at minimum zoom, at any yaw.
    // It never grows with the current distance, so panning far out cannot uncover large empty areas.
    const float gutter =
        limits_.min_distance * tangent / denominator * std::hypot(viewport_aspect_ * std::sin(p), 1.0f);
    const CameraBounds& bounds = limits_.gameplay_bounds;
    return {bounds.min_x - gutter, bounds.min_y - gutter, bounds.max_x + gutter, bounds.max_y + gutter};
}

void OrbitCamera::constrain_view() noexcept {
    if (limits_.gameplay_bounds.valid()) {
        const CameraBounds bounds = navigation_bounds();
        const auto fitting_limit = [&](const auto& fits) {
            if (fits(limits_.max_distance)) {
                return limits_.max_distance;
            }
            float lo = limits_.min_distance;
            float hi = limits_.max_distance;
            for (int i = 0; i < 24; ++i) {
                const float mid = (lo + hi) * 0.5f;
                if (fits(mid)) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            return lo;
        };
        if (tabletop_navigation() && tabletop_distance_ == 0.0f) {
            // Uprighting the camera must not enlarge the accepted polity zoom.
            // Reuse the same footprint and bracket as the original oblique view.
            tabletop_distance_ = fitting_limit([&](float distance) {
                const auto offsets = ground_offsets_at_pitch(distance, focus_.z, normal_pitch_at(distance));
                return offsets.max_x - offsets.min_x <= bounds.max_x - bounds.min_x &&
                       offsets.max_y - offsets.min_y <= bounds.max_y - bounds.min_y;
            });
        }
        const auto fits = [&](float distance) {
            if (tabletop_navigation() && distance > tabletop_distance_) {
                return false;
            }
            const CameraBounds offsets = ground_offsets(distance, focus_.z);
            if (offsets.max_x - offsets.min_x > bounds.max_x - bounds.min_x ||
                offsets.max_y - offsets.min_y > bounds.max_y - bounds.min_y) {
                return false;
            }
            if (limits_.geographic_bounds.valid()) {
                const CameraBounds physical =
                    navigation_offsets(distance, edge_pan_ ? kEdgeAreaFraction : 0.0f);
                const CameraBounds& raster = limits_.geographic_bounds;
                return physical.max_x - physical.min_x <= raster.max_x - raster.min_x &&
                       physical.max_y - physical.min_y <= raster.max_y - raster.min_y;
            }
            return true;
        };
        if (!fits(distance_)) {
            // Use the same bracket for wheel, resize and rotation, so repeated capped zooms have
            // exactly the same distance and cannot slowly slide the cursor anchor along a border.
            // Re-evaluate the automatic pitch at every candidate distance, not just at the old zoom.
            distance_ = std::min(distance_, fitting_limit(fits));
        }
    }
    clamp_focus();
}

void OrbitCamera::set_viewport_aspect(float aspect) noexcept {
    if (std::isfinite(aspect) && aspect > 0.0f && aspect != viewport_aspect_) {
        viewport_aspect_ = aspect;
        tabletop_distance_ = 0.0f;
        constrain_view();
    }
}

void OrbitCamera::set_focus(float x, float y) {
    bool outward = true;
    if (limits_.geographic_bounds.valid() && limits_.gameplay_bounds.valid()) {
        const CameraBounds& bounds = limits_.geographic_bounds;
        const float centre_x = (bounds.min_x + bounds.max_x) * 0.5f;
        const float centre_y = (bounds.min_y + bounds.max_y) * 0.5f;
        outward = std::abs(x - centre_x) > std::abs(focus_.x - centre_x) ||
                  std::abs(y - centre_y) > std::abs(focus_.y - centre_y);
        // Explicitly returning towards the interior must not inherit a previous edge-pan allowance.
        // In particular, the game's initial centre focus precedes its starting distance assignment.
        edge_pan_ = false;
    }
    focus_.x = x;
    focus_.y = y;
    clamp_focus(outward);
    height_initialized_ = false;
}

void OrbitCamera::set_focus_height(float z) noexcept {
    focus_.z = z;
    height_velocity_ = 0.0f;
    height_initialized_ = true;
    if (limits_.geographic_bounds.valid()) {
        constrain_view();
    }
}

void OrbitCamera::follow_terrain(const HeightfieldPicker& picker, float dt) noexcept {
    const float ground = picker.height_at(focus_.x, focus_.y);
    if (!height_initialized_) {
        set_focus_height(ground);
    } else if (dt > 0.0f) {
        // Exact solution of a critically damped spring for a constant target over this frame.
        // Leave the actual terrain and picking surface intact. Only the orbit centre is filtered.
        constexpr float kRate = 13.0f;
        const float delta = focus_.z - ground;
        const float slope = height_velocity_ + kRate * delta;
        const float decay = std::exp(-kRate * dt);
        focus_.z = ground + (delta + slope * dt) * decay;
        height_velocity_ = (height_velocity_ - kRate * slope * dt) * decay;
    }

    // The eye may be over a higher slope behind the focus. Do not let the lag put it underground.
    const Vec3 position = eye();
    const float clearance = picker.height_at(position.x, position.y) + 2.0f * near_plane();
    if (position.z < clearance) {
        set_focus_height(focus_.z + (clearance - position.z));
    }
    if (limits_.geographic_bounds.valid()) {
        constrain_view();
    }
}

void OrbitCamera::set_distance(float d) {
    distance_ = std::clamp(d, limits_.min_distance, limits_.max_distance);
    constrain_view();
}

void OrbitCamera::drag_pan(float dx, float dy, float viewport_h, float dt) {
    const float world_per_pixel = 2.0f * distance_ * std::tan(fov_y_ * 0.5f) / std::max(viewport_h, 1.0f);
    const float right_x = std::cos(yaw_);
    const float right_y = std::sin(yaw_);
    const float fwd_x = std::sin(yaw_);
    const float fwd_y = -std::cos(yaw_);
    const float foreshortening = 1.0f / std::max(std::sin(pitch()), 0.2f);
    // The ground follows the cursor, so the focus moves the opposite way horizontally and with the
    // cursor vertically (dragging down pulls the map towards the viewer).
    const float mx = -right_x * dx * world_per_pixel + fwd_x * dy * world_per_pixel * foreshortening;
    const float my = -right_y * dx * world_per_pixel + fwd_y * dy * world_per_pixel * foreshortening;
    const Vec3 before = focus_;
    focus_.x += mx;
    focus_.y += my;
    clamp_focus(dx != 0.0f || dy != 0.0f);
    if (dt > 1e-5f) {
        const float blend = std::min(1.0f, dt * 20.0f);  // smooth the velocity estimate
        velocity_x_ = lerp(velocity_x_, (focus_.x - before.x) / dt, blend);
        velocity_y_ = lerp(velocity_y_, (focus_.y - before.y) / dt, blend);
    }
}

void OrbitCamera::move(float right, float forward, float speed, float dt) {
    const float sx = std::cos(yaw_) * right + std::sin(yaw_) * forward;
    const float sy = std::sin(yaw_) * right - std::cos(yaw_) * forward;
    focus_.x += sx * speed * dt;
    focus_.y += sy * speed * dt;
    clamp_focus(right != 0.0f || forward != 0.0f);
}

void OrbitCamera::rotate(float delta_yaw, float delta_tilt) {
    if (delta_yaw != 0.0f || delta_tilt != 0.0f) {
        tabletop_distance_ = 0.0f;
    }
    yaw_ += delta_yaw;
    tilt_bias_ += delta_tilt;
    // Keep the bias reasonable so the automatic tilt stays meaningful.
    tilt_bias_ = std::clamp(tilt_bias_, -1.0f, 1.0f);
    constrain_view();
}

void OrbitCamera::set_yaw(float yaw) noexcept {
    if (yaw != yaw_) {
        tabletop_distance_ = 0.0f;
    }
    yaw_ = yaw;
    constrain_view();
}

void OrbitCamera::set_tilt_bias(float tilt) noexcept {
    const float bias = std::clamp(tilt, -1.0f, 1.0f);
    if (bias != tilt_bias_) {
        tabletop_distance_ = 0.0f;
    }
    tilt_bias_ = bias;
    constrain_view();
}

void OrbitCamera::zoom_towards(Vec3 ground_point, float steps) {
    const float old_distance = distance_;
    set_distance(distance_ * std::pow(kZoomStep, steps));
    const float actual = distance_ / old_distance;
    // Keep the point under the cursor roughly fixed on screen by sliding the focus towards it.
    focus_.x += (ground_point.x - focus_.x) * (1.0f - actual);
    focus_.y += (ground_point.y - focus_.y) * (1.0f - actual);
    clamp_focus();
}

void OrbitCamera::update(float dt) {
    if (dragging_) {
        return;
    }
    focus_.x += velocity_x_ * dt;
    focus_.y += velocity_y_ * dt;
    clamp_focus();
    const float damping = std::exp(-5.0f * dt);
    velocity_x_ *= damping;
    velocity_y_ *= damping;
    if (std::fabs(velocity_x_) < 0.01f) {
        velocity_x_ = 0.0f;
    }
    if (std::fabs(velocity_y_) < 0.01f) {
        velocity_y_ = 0.0f;
    }
}

bool make_pick_ray(const Mat4& view_proj,
                   float pixel_x,
                   float pixel_y,
                   float viewport_w,
                   float viewport_h,
                   Vec3& origin,
                   Vec3& direction) {
    Mat4 inverse;
    if (!invert(view_proj, inverse) || viewport_w <= 0.0f || viewport_h <= 0.0f) {
        return false;
    }
    const float ndc_x = 2.0f * pixel_x / viewport_w - 1.0f;
    const float ndc_y = 1.0f - 2.0f * pixel_y / viewport_h;
    const Vec3 near_point = transform_point(inverse, {ndc_x, ndc_y, 0.0f});
    const Vec3 far_point = transform_point(inverse, {ndc_x, ndc_y, 1.0f});
    origin = near_point;
    direction = normalize(far_point - near_point);
    return true;
}

}  // namespace pat::engine
