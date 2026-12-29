#pragma once

#include "pat/sim/system.hpp"

#include <utility>
#include <vector>

namespace pat::test::army {

using namespace pat::sim;

class EarlierReceipts final : public System {
public:
    explicit EarlierReceipts(std::vector<Command> commands) : commands_(std::move(commands)) {}
    std::string_view name() const override { return "test.earlier.receipts"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World&, TickContext& tick) override {
        for (auto& command : commands_)
            tick.emit(std::move(command));
        commands_.clear();
    }

private:
    std::vector<Command> commands_;
};

}  // namespace pat::test::army
