#include "pat/content/capture_ui_script.hpp"

#include "pat/sim/date.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <set>
#include <system_error>

namespace pat::content {

namespace {

constexpr double kPointerFadeIn = 0.25;
constexpr double kPointerFadeOut = 0.3;

double clamp01(double v) {
    return std::clamp(v, 0.0, 1.0);
}

double progress(double t, double at, double duration) {
    return duration <= 0.0 ? (t >= at ? 1.0 : 0.0) : clamp01((t - at) / duration);
}

double ease_out(double u) {
    const double v = 1.0 - u;
    return 1.0 - v * v * v;
}

double ease_in(double u) {
    return u * u * u;
}

double ease_in_out(double u) {
    return u * u * (3.0 - 2.0 * u);
}

std::vector<std::string_view> split_words(std::string_view text) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) {
            ++i;
        }
        const std::size_t begin = i;
        while (i < text.size() && text[i] != ' ' && text[i] != '\t') {
            ++i;
        }
        if (i > begin) {
            out.push_back(text.substr(begin, i - begin));
        }
    }
    return out;
}

bool parse_double(std::string_view text, double& out) {
    const char* first = text.data();
    const char* last = first + text.size();
    const auto [ptr, ec] = std::from_chars(first, last, out);
    return ec == std::errc{} && ptr == last && std::isfinite(out);
}

bool parse_int(std::string_view text, std::int64_t& out) {
    const char* first = text.data();
    const char* last = first + text.size();
    const auto [ptr, ec] = std::from_chars(first, last, out);
    return ec == std::errc{} && ptr == last;
}

bool parse_date(std::string_view text, UiDate& out) {
    std::int64_t parts[3] = {};
    std::size_t begin = 0;
    for (int i = 0; i < 3; ++i) {
        const std::size_t end = i < 2 ? text.find('.', begin) : text.size();
        if (end == std::string_view::npos || end == begin ||
            !parse_int(text.substr(begin, end - begin), parts[i])) {
            return false;
        }
        begin = end + 1;
    }
    if (parts[0] < 1700 || parts[0] > 1800 ||
        !sim::Date::is_valid_ymd(
            static_cast<int>(parts[0]), static_cast<int>(parts[1]), static_cast<int>(parts[2]))) {
        return false;
    }
    out = UiDate{static_cast<std::int32_t>(parts[0]),
                 static_cast<std::int32_t>(parts[1]),
                 static_cast<std::int32_t>(parts[2])};
    return true;
}

bool parse_anim(std::string_view text, UiAnim& out) {
    static constexpr std::pair<std::string_view, UiAnim> kNames[] = {{"fade", UiAnim::Fade},
                                                                     {"slide_left", UiAnim::SlideLeft},
                                                                     {"slide_right", UiAnim::SlideRight},
                                                                     {"slide_up", UiAnim::SlideUp},
                                                                     {"slide_down", UiAnim::SlideDown},
                                                                     {"rise", UiAnim::Rise}};
    for (const auto& [name, anim] : kNames) {
        if (name == text) {
            out = anim;
            return true;
        }
    }
    return false;
}

bool parse_pixel_pair(std::string_view text, float& x, float& y) {
    const std::size_t comma = text.find(',');
    double a = 0.0;
    double b = 0.0;
    if (comma == std::string_view::npos || !parse_double(text.substr(0, comma), a) ||
        !parse_double(text.substr(comma + 1), b)) {
        return false;
    }
    x = static_cast<float>(a);
    y = static_cast<float>(b);
    return true;
}

/// State of one show or hide cue alone at `t` (the cue that follows it is the caller's business).
UiTargetState cue_state(const UiCue& cue, double t) {
    UiTargetState st;
    st.variant = cue.variant;
    const double u = progress(t, cue.at, cue.duration);
    const bool hide = cue.kind == UiCueKind::Hide;
    const double e = hide ? ease_in(u) : ease_out(u);
    st.opacity = static_cast<float>(hide ? 1.0 - e : e);
    // The remaining distance of the slide: 1 at the hidden end, 0 at the shown end.
    const float away = static_cast<float>(hide ? e : 1.0 - e);
    switch (cue.anim) {
        case UiAnim::Fade:
            break;
        case UiAnim::SlideLeft:
            st.dx = -kUiSlidePx * away;
            break;
        case UiAnim::SlideRight:
            st.dx = kUiSlidePx * away;
            break;
        case UiAnim::SlideUp:
            st.dy = kUiSlidePx * away;
            break;
        case UiAnim::SlideDown:
            st.dy = -kUiSlidePx * away;
            break;
        case UiAnim::Rise:
            st.dy = kUiRisePx * away;
            break;
    }
    st.visible = hide ? u < 1.0 : true;
    if (!st.visible) {
        st.opacity = 0.0f;
        st.variant.clear();
    }
    return st;
}

}  // namespace

std::string_view ui_target_window(std::string_view target) {
    return target.substr(0, target.find('/'));
}

std::string_view ui_target_part(std::string_view target) {
    const std::size_t slash = target.find('/');
    return slash == std::string_view::npos ? std::string_view{} : target.substr(slash + 1);
}

std::pair<float, float> ui_pointer_arc(std::pair<float, float> a, std::pair<float, float> b, float u) {
    const float dx = b.first - a.first;
    const float dy = b.second - a.second;
    // A hand does not move on a ruler: bulge sideways by a twelfth of the distance, zero at both ends.
    const float bulge = std::sin(3.14159265f * u) * 0.08f;
    return {a.first + dx * u - dy * bulge, a.second + dy * u + dx * bulge};
}

UiScript::UiScript(std::vector<UiCue> cues) : cues_(std::move(cues)) {
    std::ranges::stable_sort(cues_, {}, &UiCue::at);
}

core::Result<UiCue, std::string> UiScript::parse_cue(std::string_view line) {
    using Res = core::Result<UiCue, std::string>;
    const std::vector<std::string_view> words = split_words(line);
    if (words.size() < 2) {
        return Res::err("a cue is `<seconds> <verb> ...`");
    }
    UiCue cue;
    if (!parse_double(words[0], cue.at) || cue.at < 0.0 || cue.at > 3600.0) {
        return Res::err(std::format("bad time '{}' (seconds of the scene, 0..3600)", words[0]));
    }
    const std::string_view verb = words[1];
    std::vector<std::string_view> positional;
    bool has_dur = false;
    std::string_view start_text;
    for (std::size_t i = 2; i < words.size(); ++i) {
        const std::size_t eq = words[i].find('=');
        if (eq == std::string_view::npos) {
            positional.push_back(words[i]);
            continue;
        }
        const std::string_view key = words[i].substr(0, eq);
        const std::string_view value = words[i].substr(eq + 1);
        double number = 0.0;
        std::int64_t whole = 0;
        if (key == "dur" || key == "hold") {
            if (!parse_double(value, number) || number < 0.0 || number > 600.0) {
                return Res::err(std::format("bad {} '{}'", key, value));
            }
            cue.duration = number;
            has_dur = true;
        } else if (key == "anim") {
            if (!parse_anim(value, cue.anim)) {
                return Res::err(std::format(
                    "unknown anim '{}' (fade, slide_left, slide_right, slide_up, slide_down, rise)", value));
            }
        } else if (key == "variant") {
            cue.variant = std::string(value);
        } else if (key == "from" || key == "to" || key == "days") {
            if (!parse_int(value, whole)) {
                return Res::err(std::format("bad {} '{}' (a whole number)", key, value));
            }
            if (key == "from") {
                cue.from = whole;
            } else if (key == "to") {
                cue.to = whole;
            } else {
                cue.days = static_cast<std::int32_t>(std::clamp<std::int64_t>(whole, 0, 100000));
            }
        } else if (key == "start") {
            start_text = value;
        } else {
            return Res::err(std::format("unknown key '{}'", key));
        }
    }

    const auto need_target = [&]() -> bool { return positional.size() == 1; };
    if (verb == "show" || verb == "hide") {
        cue.kind = verb == "show" ? UiCueKind::Show : UiCueKind::Hide;
        if (!need_target() || positional[0].front() == '/') {
            return Res::err(std::format("`{}` needs one target: `window` or `window/selector`", verb));
        }
        cue.target = std::string(positional[0]);
        if (!has_dur) {
            cue.duration = 0.5;
        }
    } else if (verb == "pointer") {
        cue.kind = UiCueKind::Pointer;
        if (!need_target()) {
            return Res::err("`pointer` needs one target: `x,y`, `window:selector` or `off`");
        }
        cue.target = std::string(positional[0]);
        float x = 0.0f;
        float y = 0.0f;
        if (cue.target != "off" && cue.target.find(':') == std::string::npos &&
            !parse_pixel_pair(cue.target, x, y)) {
            return Res::err(std::format("bad pointer target '{}'", cue.target));
        }
        if (!has_dur) {
            cue.duration = 0.7;
        }
    } else if (verb == "click") {
        cue.kind = UiCueKind::Click;
        if (!positional.empty()) {
            return Res::err("`click` takes no target (it clicks where the pointer is)");
        }
        if (!has_dur) {
            cue.duration = 0.14;
        }
    } else if (verb == "count") {
        cue.kind = UiCueKind::Count;
        if (!need_target()) {
            return Res::err(
                "`count` needs one resource key (treasury, prestige, influence, piety, militia, suspicion)");
        }
        cue.target = std::string(positional[0]);
        if (!has_dur) {
            cue.duration = 1.2;
        }
    } else if (verb == "date") {
        cue.kind = UiCueKind::Date;
        if (!positional.empty() || start_text.empty() || !parse_date(start_text, cue.start)) {
            return Res::err("`date` needs `start=Y.M.D` (a valid Julian date of 1700..1800) and `days=N`");
        }
        if (!has_dur) {
            cue.duration = 5.0;
        }
    } else if (verb == "select") {
        cue.kind = UiCueKind::Select;
        std::int64_t id = 0;
        if (!need_target()) {
            return Res::err("`select` needs a province number 0..65535 or a province key (ru_moskva)");
        }
        if (parse_int(positional[0], id)) {
            if (id < 0 || id > 65535) {
                return Res::err("`select` needs a province number 0..65535 or a province key (ru_moskva)");
            }
            cue.province = static_cast<std::int32_t>(id);
        } else {
            cue.target = std::string(positional[0]);
        }
    } else {
        return Res::err(
            std::format("unknown verb '{}' (show, hide, pointer, click, count, date, select)", verb));
    }
    return Res::ok(std::move(cue));
}

core::Result<UiScript, std::string> UiScript::parse(const std::vector<std::string>& lines) {
    std::vector<UiCue> cues;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        auto cue = parse_cue(lines[i]);
        if (!cue.has_value()) {
            return core::Result<UiScript, std::string>::err(std::format("cue {}: {}", i + 1, cue.error()));
        }
        cues.push_back(std::move(cue).value());
    }
    return core::Result<UiScript, std::string>::ok(UiScript(std::move(cues)));
}

std::vector<std::string> UiScript::windows() const {
    std::set<std::string> names;
    for (const UiCue& cue : cues_) {
        if (cue.kind == UiCueKind::Show || cue.kind == UiCueKind::Hide) {
            names.emplace(ui_target_window(cue.target));
        } else if (cue.kind == UiCueKind::Pointer) {
            const std::size_t colon = cue.target.find(':');
            if (colon != std::string::npos) {
                names.emplace(cue.target.substr(0, colon));
            }
        }
    }
    return {names.begin(), names.end()};
}

UiSceneState UiScript::sample(double seconds) const {
    const double t = std::max(seconds, 0.0);
    UiSceneState state;

    // Windows and their parts: the last show/hide cue of each target decides; a show on a target that is
    // already fully visible only changes its variant (a dialog that turns into its answer does not blink).
    std::map<std::string, std::vector<const UiCue*>> by_target;
    for (const UiCue& cue : cues_) {
        if (cue.kind == UiCueKind::Show || cue.kind == UiCueKind::Hide) {
            by_target[cue.target].push_back(&cue);
        }
    }
    for (const auto& [target, list] : by_target) {
        UiTargetState current;
        const UiCue* previous = nullptr;
        for (const UiCue* cue : list) {
            if (cue->at > t) {
                break;
            }
            const UiTargetState before =
                previous != nullptr ? cue_state(*previous, cue->at) : UiTargetState{};
            if (cue->kind == UiCueKind::Show && before.visible && before.opacity >= 0.999f) {
                current = UiTargetState{true, 1.0f, 0.0f, 0.0f, cue->variant};
            } else {
                current = cue_state(*cue, t);
            }
            previous = cue;
        }
        state.targets.emplace(target, std::move(current));
    }

    // The cursor.
    {
        const UiCue* last = nullptr;
        const UiCue* last_place = nullptr;  // the last cue that is a place (not "off")
        const UiCue* before_last_place = nullptr;
        bool was_off_before_last = true;
        for (const UiCue& cue : cues_) {
            if (cue.kind != UiCueKind::Pointer || cue.at > t) {
                continue;
            }
            if (last != nullptr) {
                was_off_before_last = last->target == "off";
            }
            if (cue.target != "off") {
                before_last_place = last_place;
                last_place = &cue;
            }
            last = &cue;
        }
        if (last != nullptr) {
            UiPointerState& p = state.pointer;
            if (last->target == "off") {
                p.shown = last_place != nullptr;
                p.opacity = static_cast<float>(1.0 - progress(t, last->at, kPointerFadeOut));
                if (last_place != nullptr) {
                    p.from = p.to = last_place->target;
                }
            } else {
                p.shown = true;
                p.opacity =
                    was_off_before_last ? static_cast<float>(progress(t, last->at, kPointerFadeIn)) : 1.0f;
                p.to = last->target;
                // The first place of the cursor, or one that follows "off", is reached without a move.
                p.from = (was_off_before_last || before_last_place == nullptr) ? last->target
                                                                               : before_last_place->target;
                p.u = static_cast<float>(ease_in_out(progress(t, last->at, last->duration)));
            }
        }
        for (const UiCue& cue : cues_) {
            if (cue.kind == UiCueKind::Click && cue.at <= t && t < cue.at + cue.duration) {
                state.pointer.down = true;
            }
        }
    }

    // Counters, by resource key: before the first cue of a key it shows its `from`.
    {
        std::map<std::string, const UiCue*> chosen;
        for (const UiCue& cue : cues_) {
            if (cue.kind != UiCueKind::Count) {
                continue;
            }
            auto it = chosen.find(cue.target);
            if (it == chosen.end()) {
                chosen.emplace(cue.target, &cue);
            } else if (cue.at <= t) {
                it->second = &cue;
            }
        }
        for (const auto& [key, cue] : chosen) {
            const double u = ease_out(progress(t, cue->at, cue->duration));
            const double value =
                static_cast<double>(cue->from) + static_cast<double>(cue->to - cue->from) * u;
            state.counts.emplace_back(key, static_cast<std::int64_t>(std::llround(value)));
        }
    }

    // The running date: the last date cue that has started (the first one before any has).
    {
        const UiCue* chosen = nullptr;
        for (const UiCue& cue : cues_) {
            if (cue.kind != UiCueKind::Date) {
                continue;
            }
            if (chosen == nullptr || cue.at <= t) {
                chosen = &cue;
            }
        }
        if (chosen != nullptr) {
            const double u = progress(t, chosen->at, chosen->duration);
            state.date =
                std::make_pair(chosen->start, static_cast<std::int32_t>(std::floor(chosen->days * u)));
        }
    }

    for (const UiCue& cue : cues_) {
        if (cue.kind == UiCueKind::Select && cue.at <= t) {
            state.selection = cue.province;
            state.selection_key = cue.target;
        }
    }
    return state;
}

}  // namespace pat::content
