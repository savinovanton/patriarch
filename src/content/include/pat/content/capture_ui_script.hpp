#pragma once

#include "pat/core/result.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Timeline of a teaser scene (docs/dev/capture-howto.md section 7): the real game windows over the map, moved
// by a script that exists only for the video. A script is a list of cues, one text line each:
//
//   "<seconds> <verb> [target] [key=value ...]"
//
//   show <window>[/<selector>] [anim=fade|slide_left|slide_right|slide_up|slide_down|rise] [dur=S]
//   [variant=NAME] hide <window>[/<selector>] [anim=...] [dur=S] pointer <x,y | window:selector | off>
//   [dur=S]      the virtual cursor moves (a gentle arc, eased) click [hold=S] press and release at the
//   cursor count <resource> from=N to=N [dur=S]               a number of the top bar counts up date
//   start=Y.M.D days=N [dur=S]                     the date of the time bar runs select <province number |
//   province key>             the selected province of the map (0 clears it)
//
// Everything here is a pure function of the time: no clock, no GPU, no windows. The spike applies the
// sampled state to the real documents (apps/spike/teaser_scene.cpp). Time is in seconds of the scene.

namespace pat::content {

/// A Julian date written in a cue.
struct UiDate {
    std::int32_t year = 0;
    std::int32_t month = 1;
    std::int32_t day = 1;

    [[nodiscard]] bool operator==(const UiDate&) const = default;
};

enum class UiAnim : std::uint8_t { Fade, SlideLeft, SlideRight, SlideUp, SlideDown, Rise };
enum class UiCueKind : std::uint8_t { Show, Hide, Pointer, Click, Count, Date, Select };

struct UiCue {
    double at = 0.0;
    UiCueKind kind = UiCueKind::Show;
    std::string target;   ///< Show/Hide: `window` or `window/selector`; Pointer: `x,y`, `window:selector` or
                          ///< `off`; Count: resource key
    std::string variant;  ///< Show: what the window opens with (`gift`, `petition`, ...)
    UiAnim anim = UiAnim::Fade;
    double duration = 0.5;  ///< Show/Hide/Pointer/Count/Date: the length; Click: how long the button is held
    std::int64_t from = 0;  ///< Count
    std::int64_t to = 0;
    UiDate start;           ///< Date: the day the time bar starts at
    std::int32_t days = 0;  ///< Date: how many days it runs
    std::int32_t province =
        0;  ///< Select: the number of the province on the map, or 0 when `target` names it by key
};

/// Distance of a slide, in design pixels (1080p), and of the "rise".
inline constexpr float kUiSlidePx = 48.0f;
inline constexpr float kUiRisePx = 18.0f;

/// What one target (a window or a part of it) looks like at a moment.
struct UiTargetState {
    bool visible = false;  ///< false before the first `show` and after a finished `hide`
    float opacity = 0.0f;
    float dx = 0.0f;  ///< offset in design pixels
    float dy = 0.0f;
    std::string variant;
    [[nodiscard]] bool operator==(const UiTargetState&) const = default;
};

struct UiPointerState {
    bool shown = false;
    float opacity = 0.0f;  ///< the cursor fades in and out
    std::string from;      ///< where the current move started (a target text of a pointer cue)
    std::string to;        ///< where it ends
    float u = 1.0f;        ///< eased progress of the move, 0..1
    bool down = false;     ///< the button is held (a `click` cue)
};

/// The whole scene at a moment of its time.
struct UiSceneState {
    std::map<std::string, UiTargetState> targets;  ///< by target text (`window` or `window/selector`)
    UiPointerState pointer;
    std::vector<std::pair<std::string, std::int64_t>> counts;  ///< resource key -> shown value, by key
    std::optional<std::pair<UiDate, std::int32_t>> date;       ///< start day and days elapsed
    std::optional<std::int32_t> selection;                     ///< province, when a `select` cue has passed
    std::string selection_key;  ///< the key of that province, when the cue names it by key
};

/// A parsed list of cues sorted by time (stable among equal times).
class UiScript {
public:
    UiScript() = default;
    explicit UiScript(std::vector<UiCue> cues);

    /// Parses one cue line; the error text names the problem (no position: the caller knows the line).
    [[nodiscard]] static core::Result<UiCue, std::string> parse_cue(std::string_view line);
    /// Parses every line; the error names the 1-based index of the bad cue.
    [[nodiscard]] static core::Result<UiScript, std::string> parse(const std::vector<std::string>& lines);

    [[nodiscard]] const std::vector<UiCue>& cues() const noexcept { return cues_; }
    [[nodiscard]] bool empty() const noexcept { return cues_.empty(); }
    /// The names of the windows the script mentions (the part before `/`), sorted, without repeats.
    [[nodiscard]] std::vector<std::string> windows() const;

    /// State at `seconds` of the scene (a pure function of the time; negative times give the state at 0).
    [[nodiscard]] UiSceneState sample(double seconds) const;

private:
    std::vector<UiCue> cues_;
};

/// Name of the window of a target text: the part before the first `/`.
[[nodiscard]] std::string_view ui_target_window(std::string_view target);
/// The selector of a target text after the first `/`, empty for the whole window.
[[nodiscard]] std::string_view ui_target_part(std::string_view target);

/// Position of the cursor on a move from `a` to `b` at the eased progress `u`: a straight line with a gentle
/// sideways arc that is zero at both ends.
[[nodiscard]] std::pair<float, float>
ui_pointer_arc(std::pair<float, float> a, std::pair<float, float> b, float u);

}  // namespace pat::content
