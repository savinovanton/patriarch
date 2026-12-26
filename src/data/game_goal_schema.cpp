#include "pat/data/game_goal_schema.hpp"

#include "pat/data/schema.hpp"

#include <cstdint>
#include <limits>
#include <utility>

namespace pat::data {

void add_goal_conditions(ObjectSchema& game_rules) {
    constexpr auto kMaxCounter = std::numeric_limits<std::uint8_t>::max();
    constexpr auto kMaxMonths = std::numeric_limits<std::uint16_t>::max();

    ObjectSchema survive;
    survive.required("deadline", Type::date());
    survive.required("max_phase", Type::integer(0));
    survive.required("min_stability", Type::integer(0, 100));
    survive.required("lawful_line", Type::boolean());

    ObjectSchema office;
    office.required("slots", Type::list(Type::integer(1)));
    office.required("hold_months", Type::integer(1, kMaxMonths));

    ObjectSchema score;
    score.required("rank", Type::integer(1, kMaxCounter));
    score.required("snapshots", Type::integer(1, kMaxCounter));
    score.required("not_before", Type::integer(1, 9999));

    ObjectSchema throne;
    throne.required("hold_months", Type::integer(1, kMaxMonths));

    ObjectSchema goals;
    goals.required("survive", Type::block(std::move(survive)));
    goals.required("office", Type::block(std::move(office)));
    goals.required("score", Type::block(std::move(score)));
    goals.required("throne", Type::block(std::move(throne)));
    goals.required("change_lock_months", Type::integer(0, kMaxMonths));
    goals.required("failed_free_change", Type::boolean());
    goals.required("end_date", Type::date());
    game_rules.optional("goals", Type::block(std::move(goals)));
}

}  // namespace pat::data
