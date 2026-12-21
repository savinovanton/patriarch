#pragma once

#include "pat/game/feud_notices.hpp"
#include "pat/ui/feud_window.hpp"

#include <deque>
#include <memory>

namespace pat::spike {

class FeudToasts {
public:
    explicit FeudToasts(std::unique_ptr<ui::FeudWindow> window);
    void publish(const sim::World& before, const sim::World& after);
    void update(float seconds, bool unobstructed);
    void reset();

private:
    std::unique_ptr<ui::FeudWindow> window_;
    std::deque<game::FeudNotice> queue_;
    float remaining_ = 0.0f;
};

}  // namespace pat::spike
