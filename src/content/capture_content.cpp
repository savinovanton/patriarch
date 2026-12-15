#include "pat/content/capture_content.hpp"

#include "pat/data/capture_schemas.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/schema.hpp"

#include <algorithm>
#include <format>
#include <tuple>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {

namespace {

using detail::enum_index_of;
using detail::field_pos;
using detail::has_field;
using detail::text_of;
using detail::value_of;

using data::ContentObject;
using data::ContentTable;

/// Fixed32 of a field as a float (capture is a tool of the spike: no simulation state depends on it).
std::optional<float> number_of(const ContentObject& object, std::string_view name) {
    if (const auto* value = value_of<core::Fixed32>(object.object.body, name)) {
        return static_cast<float>(value->to_double());
    }
    return std::nullopt;
}

float number_or(const ContentObject& object, std::string_view name, float fallback) {
    return number_of(object, name).value_or(fallback);
}

std::optional<bool> flag_of(const ContentObject& object, std::string_view name) {
    if (const auto* value = value_of<bool>(object.object.body, name)) {
        return *value;
    }
    return std::nullopt;
}

class Builder {
public:
    explicit Builder(const data::ContentRegistry& registry) : registry_(registry), errors_(registry) {}

    CaptureSetResult build() {
        if (const ContentTable* table = registry_.table(data::kCapturePresetKind)) {
            for (const ContentObject& object : table->objects()) {
                add_preset(object);
            }
        }
        if (const ContentTable* table = registry_.table(data::kCaptureFlythroughKind)) {
            for (const ContentObject& object : table->objects()) {
                add_flythrough(object);
            }
        }
        if (const ContentTable* table = registry_.table(data::kCaptureUiSceneKind)) {
            for (const ContentObject& object : table->objects()) {
                add_ui_scene(object);
            }
        }
        if (!errors_.empty()) {
            return CaptureSetResult::err(errors_.take());
        }
        std::ranges::sort(set_.presets, {}, &CapturePreset::id);
        std::ranges::sort(set_.flythroughs, {}, &CaptureFlythrough::id);
        std::ranges::sort(set_.ui_scenes, {}, &CaptureUiScene::id);
        return CaptureSetResult::ok(std::move(set_));
    }

private:
    const data::ContentRegistry& registry_;
    ErrorSink errors_;
    CaptureSet set_;

    void add_preset(const ContentObject& object) {
        CapturePreset preset;
        preset.id = object.object.id;
        preset.title = text_of(object, "title");
        preset.pose.focus_x = number_or(object, "focus_x", 0.5f);
        preset.pose.focus_y = number_or(object, "focus_y", 0.5f);
        preset.pose.distance = number_or(object, "distance", 0.62f);
        preset.pose.yaw_deg = number_or(object, "yaw", 0.0f);
        preset.pose.tilt_deg = number_or(object, "tilt", 0.0f);
        if (const auto* date = value_of<data::DateValue>(object.object.body, "date")) {
            preset.date = CaptureDate{date->year, date->month, date->day};
        }
        preset.season = static_cast<CaptureSeason>(enum_index_of(object, "season"));
        preset.lighting = static_cast<CaptureLighting>(enum_index_of(object, "lighting"));
        preset.time_hour = number_of(object, "time");
        preset.haze = number_of(object, "haze");
        preset.capture_dof = number_of(object, "capture_dof");
        preset.mode = static_cast<CaptureMode>(enum_index_of(object, "mode"));
        preset.select = detail::i32_of(object, "select", 0);
        preset.labels = flag_of(object, "labels");
        preset.borders = flag_of(object, "borders");
        set_.presets.push_back(std::move(preset));
    }

    void add_flythrough(const ContentObject& object) {
        CaptureFlythrough flight;
        flight.id = object.object.id;
        flight.title = text_of(object, "title");
        flight.seconds = number_or(object, "seconds", 10.0f);
        flight.loop = flag_of(object, "loop").value_or(false);
        flight.blend_dates = flag_of(object, "blend_dates").value_or(false);
        flight.ground_smooth = number_or(object, "ground_smooth", 0.0f);
        if (const auto* list = value_of<data::TypedList>(object.object.body, "times")) {
            for (const data::TypedValue& value : *list) {
                if (const auto* number = value.get_if<core::Fixed32>()) {
                    flight.times.push_back(static_cast<float>(number->to_double()));
                }
            }
        }
        if (const auto* list = value_of<data::TypedList>(object.object.body, "poses")) {
            for (const data::TypedValue& value : *list) {
                if (const auto* ref = value.get_if<data::RefValue>()) {
                    flight.poses.push_back(ref->id);
                }
            }
        }
        if (flight.poses.size() < 2) {
            errors_.fail(object,
                         field_pos(object, "poses"),
                         std::format("flythrough '{}' needs at least two poses", flight.id));
        }
        if (!flight.times.empty()) {
            bool ok = flight.times.size() == flight.poses.size() && flight.times.front() == 0.0f;
            for (std::size_t i = 1; ok && i < flight.times.size(); ++i) {
                ok = flight.times[i] > flight.times[i - 1];
            }
            if (!ok) {
                errors_.fail(
                    object,
                    field_pos(object, "times"),
                    std::format("flythrough '{}': times must match the poses, start at 0 and increase",
                                flight.id));
            }
            flight.seconds = flight.times.back();
        }
        set_.flythroughs.push_back(std::move(flight));
    }

    void add_ui_scene(const ContentObject& object) {
        CaptureUiScene scene;
        scene.id = object.object.id;
        scene.title = text_of(object, "title");
        scene.seconds = number_or(object, "seconds", 6.0f);
        if (const auto* ref = value_of<data::RefValue>(object.object.body, "preset")) {
            scene.preset = ref->id;
        }
        if (const auto* ref = value_of<data::RefValue>(object.object.body, "preset_to")) {
            scene.preset_to = ref->id;
        }
        std::vector<std::string> lines;
        if (const auto* list = value_of<data::TypedList>(object.object.body, "cues")) {
            for (const data::TypedValue& value : *list) {
                if (const auto* text = value.get_if<std::string>()) {
                    lines.push_back(*text);
                }
            }
        }
        auto script = UiScript::parse(lines);
        if (!script.has_value()) {
            errors_.fail(
                object, field_pos(object, "cues"), std::format("scene '{}': {}", scene.id, script.error()));
        } else {
            scene.script = std::move(script).value();
            for (const UiCue& cue : scene.script.cues()) {
                if (cue.at > static_cast<double>(scene.seconds)) {
                    errors_.fail(object,
                                 field_pos(object, "cues"),
                                 std::format("scene '{}': a cue at {} s is after the end of the scene ({} s)",
                                             scene.id,
                                             cue.at,
                                             scene.seconds));
                    break;
                }
            }
        }
        set_.ui_scenes.push_back(std::move(scene));
    }
};

}  // namespace

const CapturePreset* CaptureSet::find_preset(std::string_view id) const noexcept {
    const auto it = std::ranges::find(presets, id, &CapturePreset::id);
    return it == presets.end() ? nullptr : &*it;
}

const CaptureFlythrough* CaptureSet::find_flythrough(std::string_view id) const noexcept {
    const auto it = std::ranges::find(flythroughs, id, &CaptureFlythrough::id);
    return it == flythroughs.end() ? nullptr : &*it;
}

const CaptureUiScene* CaptureSet::find_ui_scene(std::string_view id) const noexcept {
    const auto it = std::ranges::find(ui_scenes, id, &CaptureUiScene::id);
    return it == ui_scenes.end() ? nullptr : &*it;
}

CaptureSetResult build_capture_set(const data::ContentRegistry& registry) {
    return Builder(registry).build();
}

CaptureSetResult load_capture_content(std::span<const data::ContentSource* const> roots) {
    const data::SchemaSet schemas = data::content_schemas();
    data::LoadResult loaded = data::load_content(roots, schemas);
    if (!loaded.ok()) {
        return CaptureSetResult::err(std::move(loaded.errors));
    }
    return build_capture_set(loaded.registry);
}

CaptureSetResult load_capture_content(const data::ContentSource& root) {
    const data::ContentSource* roots[] = {&root};
    return load_capture_content(roots);
}

}  // namespace pat::content
