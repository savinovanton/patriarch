#pragma once

#include "pat/game/army_muster_view.hpp"
#include "pat/game/army_notices.hpp"
#include "pat/game/army_roster.hpp"
#include "pat/ui/army_map_window.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "decision_review.hpp"

namespace pat::spike {

/// Owns the military sheets and the one non-modal order target picker. A quoted
/// order is bound to the paused runner that produced it, never a later campaign.
class ArmyWindows {
public:
    using Snapshot = DecisionReview::Snapshot;
    enum class Page {
        Closed,
        Roster,
        Inspector,
        Reports,
        Map,
        Orders,
        Receipt,
        Muster,
        Siege,
        Front,
        Report,
        Bulletin
    };
    struct Hooks {
        std::function<game::ArmyContext(const sim::World&)> context;
        DecisionReview::Latest latest;
        DecisionReview::Checkpoint checkpoint;
        SubmitReviewedDecision submit;
        std::function<void(bool stay_paused)> leave;
        std::size_t provinces = 0;
        std::span<const sim::ProvinceId> map_to_world{};
        std::function<void(sim::ProvinceId)> focus{};
        std::filesystem::path art{"assets/ui/patriarch/art"};
    };

    [[nodiscard]] static core::Result<std::unique_ptr<ArmyWindows>>
    create(engine::UiContext&, const std::filesystem::path&, const loc::Localizer&, Hooks);
    [[nodiscard]] bool open(const Snapshot&, bool urgent = false);
    void observe(const sim::World& previous, const sim::World& current);
    [[nodiscard]] bool attention_needed() const { return !notices_.empty(); }
    void publish(const Snapshot&);
    void frame_presented();
    void project(const ui::ArmyMapWindow::Projection&);
    void pick(std::uint32_t map_id);
    void leave_map();
    void reset();
    [[nodiscard]] bool visible() const { return page_ != Page::Closed; }
    [[nodiscard]] bool map_active() const { return page_ == Page::Map; }
    [[nodiscard]] bool reviewing() const;
    [[nodiscard]] Page page() const { return page_; }
    [[nodiscard]] const ui::Explanation* tooltip(std::string_view) const;

private:
    explicit ArmyWindows(Hooks);
    void hide();
    void leave();
    void list(std::string_view notice = {});
    void navigate(ui::ArmyRosterRequest);
    void refresh();
    void prompt();
    void show_map(std::uint32_t army, sim::ProvinceId focus = {});
    void show_bulletin();
    void dispatch(ui::ArmyDispatchRequest);
    void start_review(Page);
    void paint_review();
    void paint_muster(ui::ArmyMusterRequest);
    [[nodiscard]] game::ArmySelection selection() const;
    void submit_order(const ui::ArmyOrderRequest&);
    void submit_muster(const ui::ArmyMusterView&);
    void confirm(std::optional<sim::Command>);
    void finished(bool accepted);

    Hooks hooks_;
    std::unique_ptr<ui::ArmyRosterWindow> roster_;
    std::unique_ptr<ui::ArmyWindow> orders_;
    std::unique_ptr<ui::ArmyMusterWindow> muster_;
    std::unique_ptr<ui::ArmyDispatchWindow> dispatch_;
    std::unique_ptr<ui::ArmyMapWindow> map_;
    Page page_ = Page::Closed;
    Snapshot shown_;
    std::uint32_t regiment_ = 0, target_ = 0;
    sim::ProvinceId destination_{};
    std::vector<std::uint32_t> portions_;
    ui::ArmyMusterRequest muster_request_{};
    std::uint64_t revision_ = 0;
    bool urgent_ = false;
    std::deque<game::ArmyNotice> notices_;
    std::optional<game::ArmyNotice> current_;
    std::optional<ui::ArmyOrderRequest> submitted_;
    mutable std::optional<ui::Explanation> explanation_;
    DecisionReview review_;
    Snapshot quoted_;
};
}  // namespace pat::spike
