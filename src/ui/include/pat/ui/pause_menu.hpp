#pragma once

#include "pat/ui/menu.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace pat::ui {

enum class PauseScreen { Closed, Pause, Save, Load, Overwrite, Exit };

struct PauseSnapshot {
    MenuSnapshot catalog;
    MenuSave current;  ///< The paused world. Its name is the suggested name for a new manual save.
    std::string goal;
    std::string context;  ///< Optional localized caption under the dynasty name.
    /// Per catalogue row. False excludes another scenario from Save only. Empty includes every row.
    std::vector<bool> same_save_scenario;
};

struct PauseActions {
    std::function<void()> resume;
    std::function<void()> settings;
    std::function<void(const std::string& id)> load_save;
    /// An empty overwrite_id always means a new file. A nonempty id must be rechecked by the writer.
    std::function<void(const std::string& name, const std::string& overwrite_id)> save;
    std::function<void()> main_menu;
    std::function<void()> quit;
};

/// Shared by the input field and the writer. 1..64 UTF-8 code points, no controls or outer spaces.
[[nodiscard]] bool valid_save_name(std::string_view name) noexcept;

/// Modal pause, save, load and confirmation boards. The host owns the clock, files and session.
class PauseMenu {
public:
    [[nodiscard]] static core::Result<std::unique_ptr<PauseMenu>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);
    ~PauseMenu();
    PauseMenu(const PauseMenu&) = delete;
    PauseMenu& operator=(const PauseMenu&) = delete;

    void set_snapshot(const PauseSnapshot& snapshot);
    void set_actions(PauseActions actions);
    void open();
    void open_load(std::string error = {});
    void close();
    void request_exit(bool quit);
    /// Report a completed write on the UI thread. A failed exit save never leaves the session.
    void finish_save(bool success, std::string message = {});
    /// Move focus after UiContext::update() has built the target controls.
    void update();
    [[nodiscard]] bool visible() const;
    [[nodiscard]] bool saving() const;
    [[nodiscard]] bool saved() const;
    [[nodiscard]] PauseScreen screen() const;
    [[nodiscard]] Rml::ElementDocument* document() const;

    // The same handlers as the document buttons and the input.
    void press(std::string_view action);
    void pick(int index);  ///< Index in the catalogue, or -1 to create a new save.
    void set_name(std::string name);

private:
    struct Impl;
    explicit PauseMenu(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
