#pragma once

#include "pat/game/crisis_view.hpp"
#include "pat/ui/coup_window.hpp"
#include "pat/ui/court_window.hpp"
#include "pat/ui/crisis_notice_window.hpp"
#include "pat/ui/plots_window.hpp"
#include "pat/ui/realm_window.hpp"
#include "pat/ui/servants_window.hpp"
#include "pat/ui/throne_window.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

#include "decision_submit.hpp"

namespace pat::spike {

/// The campaign host owns the clock and the decision queue. One window at a time
/// reviews a single published world. Neither a reload nor a quote keeps a runner alive.
class CrisisWindows {
public:
    using Snapshot = std::shared_ptr<const sim::World>;
    enum class Page { Closed, Throne, Realm, Plots, Coup, Bulletin, Court, Servants };
    enum class Exit { RestoreSpeed, StayPaused, Continue };
    struct Hooks {
        std::function<game::CrisisContext(const sim::World&)> context;
        std::function<Snapshot()> latest;
        SubmitDecision submit;
        std::function<void(Exit)> leave;
        std::function<void()> journal{};
        std::function<bool()> advance{};
    };

    [[nodiscard]] static core::Result<std::unique_ptr<CrisisWindows>>
    create(engine::UiContext& ui,
           const std::filesystem::path& directory,
           const std::filesystem::path& icons,
           const loc::Localizer& loc,
           Hooks hooks);

    /// `force` brings a dismissed bulletin back when the player next asks for time to run.
    [[nodiscard]] bool attention_needed(const Snapshot& snapshot, bool force = false);
    [[nodiscard]] bool open(Page page, const Snapshot& snapshot);
    void publish(const Snapshot& snapshot);
    void reset();
    [[nodiscard]] bool visible() const { return page_ != Page::Closed; }
    [[nodiscard]] Page page() const { return page_; }
    [[nodiscard]] const ui::Explanation* tooltip(std::string_view key) const;
    [[nodiscard]] std::string_view active_nav() const {
        if (!visible())
            return {};
        return page_ == Page::Plots || page_ == Page::Coup ? "intrigue" : "court";
    }

private:
    explicit CrisisWindows(Hooks hooks);
    void hide();
    void leave(Exit outcome);
    void change_page(Page destination);
    bool send(const ui::CrisisRequest& request);
    bool send(const ui::CourtRequest& request);
    bool queue_order(const std::optional<sim::Command>& order);
    [[nodiscard]] bool current(Page page) const;
    void completed(const sim::RunnerDecision& result);
    void refresh();

    Hooks hooks_;
    std::unique_ptr<ui::ThroneWindow> throne_;
    std::unique_ptr<ui::RealmWindow> realm_;
    std::unique_ptr<ui::CrisisNoticeWindow> bulletin_;
    std::unique_ptr<ui::PlotsWindow> plots_;
    std::unique_ptr<ui::CoupWindow> coup_;
    std::unique_ptr<ui::CourtWindow> court_;
    std::unique_ptr<ui::ServantsWindow> servants_;
    std::uint32_t plot_ = 0;
    Page page_ = Page::Closed;
    Snapshot shown_;
    std::weak_ptr<const sim::World> checked_;
    std::optional<std::uint32_t> dismissed_;
    std::uint32_t through_ = 0;
    std::uint64_t generation_ = 0;
    bool pending_ = false;
};

}  // namespace pat::spike
