#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/crisis_views.hpp"

#include <filesystem>
#include <functional>
#include <memory>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// A critical journal bulletin. Dismissing it never acknowledges a row or restarts time.
class CrisisNoticeWindow {
public:
    using Submit = std::function<bool(const CrisisRequest&)>;

    [[nodiscard]] static core::Result<std::unique_ptr<CrisisNoticeWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);

    ~CrisisNoticeWindow();
    CrisisNoticeWindow(const CrisisNoticeWindow&) = delete;
    CrisisNoticeWindow& operator=(const CrisisNoticeWindow&) = delete;

    void update(CrisisBulletin bulletin, const RealmStateView& realm);
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    void set_close_handler(std::function<void()> handler);
    void set_resume_handler(Submit handler);
    void resume_rejected();

private:
    struct Impl;
    explicit CrisisNoticeWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
