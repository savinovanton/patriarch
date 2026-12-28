#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/journal_view.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// Client preferences are saved in settings.pd. Only JournalRules go through the command stream.
struct JournalPreferences {
    JournalChannels channels;
    bool pause = true;
    int hints = 1;
    JournalRules rules;
    bool operator==(const JournalPreferences&) const = default;
};

class JournalWindow {
public:
    using Apply = std::function<bool(const JournalPreferences&, const JournalPreferences&)>;
    using OpenEvent = std::function<bool(std::uint32_t)>;
    [[nodiscard]] static core::Result<std::unique_ptr<JournalWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& path,
           const std::filesystem::path& icons,
           const loc::Localizer& strings);

    ~JournalWindow();
    JournalWindow(const JournalWindow&) = delete;
    JournalWindow& operator=(const JournalWindow&) = delete;

    void set_close_handler(std::function<void()> handler);
    void set_event_handler(OpenEvent handler);
    void set_read_handler(OpenEvent handler);
    void set_notice_handler(OpenEvent handler);
    void show_notice(const JournalItem& item);
    [[nodiscard]] bool notice_visible() const;
    void finish_read(bool accepted, JournalSnapshot snapshot);
    void set_apply_handler(Apply handler);
    void show(JournalSnapshot snapshot,
              const JournalPreferences& local,
              std::optional<std::uint32_t> notification = std::nullopt);
    void update(JournalSnapshot snapshot);
    void finish_apply(bool accepted);
    void hide();
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit JournalWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
