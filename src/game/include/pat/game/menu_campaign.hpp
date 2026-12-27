#pragma once

#include "pat/game/start_game.hpp"

#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <optional>
#include <thread>

namespace pat::ui {
struct MenuStart;
}

namespace pat::game {

/// The menu thread owns requests and polls results. The worker only prepares the candidate game.
class MenuCampaign {
public:
    /// Progress and cancellation are exposed through this adapter. Supplied callbacks are replaced.
    MenuCampaign(StartOptions options, std::uint64_t seed);
    ~MenuCampaign();
    MenuCampaign(const MenuCampaign&) = delete;
    MenuCampaign& operator=(const MenuCampaign&) = delete;

    /// A new request replaces an active one, and an already queued request waits for the next poll.
    void request(const ui::MenuStart& start);
    void cancel();
    [[nodiscard]] std::optional<content::StartProgress> progress() const;
    /// Each completed result is published once. Workers stopped by cancel or replacement publish nothing.
    [[nodiscard]] std::optional<StartResult> poll();

private:
    StartOptions options_;
    std::uint64_t seed_;
    std::unique_ptr<ui::MenuStart> next_;
    std::atomic<content::StartProgress> progress_{content::StartProgress{}};
    std::future<StartResult> result_;
    std::jthread worker_;
};

}  // namespace pat::game
