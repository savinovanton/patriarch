#pragma once

#include "pat/content/capture_ui_script.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/character_snapshot.hpp"
#include "pat/ui/diplomacy_window.hpp"
#include "pat/ui/feud_window.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Rml {
class ElementDocument;
}

// The director of a teaser scene (docs/dev/capture-howto.md section 7): applies the state a UiScript gives at a
// moment to the real documents of the game. Animation is done by setting `opacity` and `transform` on the
// document (or on a part of it) every frame, as a pure function of the scene time, so nothing depends on the
// wall clock. The virtual cursor sends the same mouse events a player would (hover, press), so the highlights
// and the tab switches are those of the real windows; it is drawn by a small document of its own.

namespace pat::spike {

/// The character of the teaser scenes: the fixture of the character window with the names and the family of
/// the demo house (fictional people, texts `teaser.char.*` of apps/spike/teaser-data in both languages).
/// Latin spelling of a Russian place name for the English teaser (BGN/PCGN-like: "Переславль-Залесский" ->
/// "Pereslavl-Zalessky"). Capture-only: the game proper reads names from the string tables.
[[nodiscard]] std::string teaser_latin(std::string_view russian);

/// Latin form of a clan name from the nominative or genitive plural ("Долгоруковы", "Голицыных" -> "Dolgorukov", "Golitsyn").
[[nodiscard]] std::string teaser_latin_house(std::string_view russian);

[[nodiscard]] ui::CharacterSnapshot make_teaser_character(const loc::Localizer& loc);

class TeaserDirector {
public:
    /// What the director needs from a window of the game. `document` may return null (the window is missing).
    struct WindowHooks {
        std::function<Rml::ElementDocument*()> document;
        /// The window is shown or hidden as a whole (`variant` is what `show ... variant=NAME` asked for).
        std::function<void(bool open, const std::string& variant)> set_open;
    };
    /// What the scene changes outside the windows' own state.
    struct SceneHooks {
        std::function<void(std::string_view resource, std::int64_t value)> count;
        std::function<void(const content::UiDate& start, std::int32_t days)> date;
        std::function<void(std::int32_t province, const std::string& key)> select;
    };

    /// `cursor_document` is teaser_cursor.rml; the director loads it on top of everything else.
    TeaserDirector(engine::UiContext& ui, const std::filesystem::path& cursor_document);

    void add_window(std::string name, WindowHooks hooks);
    /// Only requested capture windows are loaded. Their actions never submit simulation commands.
    void add_politics(const content::UiScript& script,
                      const std::filesystem::path& dir,
                      const loc::Localizer& loc);
    void set_hooks(SceneHooks hooks) { scene_hooks_ = std::move(hooks); }

    /// Starts a scene: returns the names of windows the script uses and the game does not have (empty =
    /// fine). Every window the script mentions starts closed.
    [[nodiscard]] std::vector<std::string> begin(const content::UiScript& script);

    /// Puts the documents in the state of `seconds` of the scene. Call before UiContext::update().
    void apply(double seconds);

    /// Closes every window the script opened and hides the cursor (the end of a scene).
    void finish();

private:
    struct Open {
        bool open = false;
        std::string variant;
    };

    [[nodiscard]] std::optional<std::pair<float, float>> resolve(std::string_view target) const;
    void apply_target(const std::string& key, const content::UiTargetState& state);
    void apply_pointer(const content::UiPointerState& pointer);

    engine::UiContext& ui_;
    Rml::ElementDocument* cursor_ = nullptr;
    std::unique_ptr<ui::DiplomacyWindow> diplomacy_;
    std::unique_ptr<ui::FeudWindow> feud_;
    std::map<std::string, WindowHooks> windows_;
    std::map<std::string, Open> opened_;
    SceneHooks scene_hooks_;
    content::UiScript script_;

    std::optional<std::pair<float, float>> cursor_pos_;  // last place of the cursor (also when a target is missing)
    bool button_down_ = false;
    std::map<std::string, std::int64_t> last_counts_;
    std::optional<std::pair<content::UiDate, std::int32_t>> last_date_;
    std::optional<std::pair<std::int32_t, std::string>> last_selection_;
};

}  // namespace pat::spike
