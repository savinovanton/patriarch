#include "feud_toasts.hpp"

#include "pat/sim/world.hpp"

#include <utility>

namespace pat::spike {

FeudToasts::FeudToasts(std::unique_ptr<ui::FeudWindow> window) : window_(std::move(window)) {}

void FeudToasts::publish(const sim::World& before, const sim::World& after) {
    const auto actor = after.game().setup.player;
    const auto expired = [&](const auto& notice) {
        return !game::current_feud_notice(after, actor, notice);
    };
    if (!queue_.empty() && expired(queue_.front())) {
        window_->close();
        remaining_ = 0.0f;
    }
    std::erase_if(queue_, expired);
    for (auto& notice : game::feud_notices(before, after, actor))
        queue_.push_back(std::move(notice));
}

void FeudToasts::update(float seconds, bool unobstructed) {
    if (queue_.empty())
        return;
    if (!unobstructed) {
        if (window_->mode() == ui::FeudWindow::Mode::Toast)
            window_->close();
        return;
    }
    if (window_->mode() == ui::FeudWindow::Mode::Toast) {
        remaining_ -= seconds;
        if (remaining_ > 0.0f)
            return;
        window_->close();
        queue_.pop_front();
        if (queue_.empty())
            return;
    }
    const auto& notice = queue_.front();
    if (window_->show_toast(notice.level, notice.first, notice.second) && remaining_ <= 0.0f)
        remaining_ = 4.0f;
}

void FeudToasts::reset() {
    window_->close();
    remaining_ = 0.0f;
    queue_.clear();
}

}  // namespace pat::spike
