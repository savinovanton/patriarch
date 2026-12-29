#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/ai_view.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// Developer-only, read-only snapshots and requests handed back to the host for validation.
class AiWindow {
public:
    [[nodiscard]] static core::Result<std::unique_ptr<AiWindow>> create(engine::UiContext& ui,
                                                                        const std::filesystem::path& document,
                                                                        const loc::Localizer& loc,
                                                                        bool developer_mode);
    ~AiWindow();
    AiWindow(const AiWindow&) = delete;
    AiWindow& operator=(const AiWindow&) = delete;

    /// A new authoritative publication clears the local request receipt, including on world changes.
    void update(const AiAgentListView& view);
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    void set_close_handler(std::function<void()> handler);
    void set_select_handler(std::function<void(std::uint32_t)> handler);
    void set_submit_handler(std::function<bool(const AiRequest&)> handler);

private:
    struct Impl;
    explicit AiWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
