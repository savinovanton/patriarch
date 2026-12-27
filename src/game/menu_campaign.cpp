#include "pat/game/menu_campaign.hpp"

#include "pat/ui/menu.hpp"

#include <algorithm>
#include <chrono>
#include <stop_token>
#include <utility>

namespace pat::game {

MenuCampaign::MenuCampaign(StartOptions options, std::uint64_t seed)
    : options_(std::move(options)), seed_(seed) {
    options_.callbacks = {};
}

MenuCampaign::~MenuCampaign() {
    cancel();
    // worker_ is destroyed first and joins while the worker's state still exists.
}

void MenuCampaign::request(const ui::MenuStart& start) {
    if (next_) {
        return;
    }
    worker_.request_stop();
    next_ = std::make_unique<ui::MenuStart>(start);
}

void MenuCampaign::cancel() {
    next_.reset();
    worker_.request_stop();
}

std::optional<content::StartProgress> MenuCampaign::progress() const {
    if (next_) {
        return content::StartProgress{};
    }
    if (!result_.valid() || worker_.get_stop_token().stop_requested()) {
        return std::nullopt;
    }
    return progress_.load();
}

std::optional<StartResult> MenuCampaign::poll() {
    if (result_.valid()) {
        if (result_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return std::nullopt;
        }
        const bool cancelled = worker_.get_stop_token().stop_requested();
        worker_.join();
        if (!cancelled) {
            return result_.get();
        }
        result_ = {};
    }

    if (next_) {
        progress_.store(content::StartProgress{});
        std::packaged_task<StartResult(std::stop_token)> task(
            [this, start = std::move(next_)](std::stop_token stop) {
                auto options = options_;
                options.callbacks.cancelled = [stop] { return stop.stop_requested(); };
                options.callbacks.on_progress = [this](content::StartProgress progress) {
                    // The menu cannot enter the game until poll returns the result.
                    progress.percent = std::min(progress.percent, 99);
                    progress_.store(progress);
                };
                return start_new_game(*start, seed_, options);
            });
        result_ = task.get_future();
        worker_ = std::jthread(std::move(task));
    }
    return std::nullopt;
}

}  // namespace pat::game
