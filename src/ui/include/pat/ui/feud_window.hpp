#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

enum class RelationLevel { Cooling, Rivalry, Feud };
enum class FeudChoice { Talk, LeaveOpen, Postpone, Restrain };

/// Texts containing names or rule-dependent numbers are already localized by the bridge.
/// The first reason disables the upper button, the second disables the lower button.
struct FeudEventView {
    std::string id;
    RelationLevel level = RelationLevel::Rivalry;
    std::string house;
    std::string narrative;
    std::string reasons;
    std::array<std::string, 2> unavailable{};
};

struct RelationLevelsView {
    std::array<std::int32_t, 3> thresholds{};
    std::string truce_until;  ///< A separate indicator, absent when empty.
};

/// UI-D19. The host owns notifications and command results. Modal events cannot be
/// dismissed by a toast or Esc. A submitted choice does not imply a successful result.
class FeudWindow {
public:
    enum class Mode { Hidden, Event, Toast, Answer, Restrictions, Levels };
    using Handler = std::function<void(std::string event_id, FeudChoice choice)>;

    /// Destroy before the UI context and localizer.
    [[nodiscard]] static core::Result<std::unique_ptr<FeudWindow>>
    create(engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& loc);
    ~FeudWindow();
    FeudWindow(const FeudWindow&) = delete;
    FeudWindow& operator=(const FeudWindow&) = delete;

    void set_choice_handler(Handler handler);
    /// Show or refresh an event. Cooling only has a toast, never an event.
    bool show_event(const FeudEventView& event);
    /// Names must have the case required by the localized message (genitive for cooling in Russian).
    bool show_toast(RelationLevel level, const std::string& first, const std::string& second);
    /// The host confirms the exact submitted command. Rejected commands can be retried.
    bool resolve(const std::string& event_id, FeudChoice choice, bool accepted);
    void show_restrictions(const std::string& house);
    void show_levels(const std::string& house, const RelationLevelsView& levels);
    void close();
    [[nodiscard]] Mode mode() const;
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit FeudWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
