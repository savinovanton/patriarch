#include "dynasty_statistics.hpp"

#include "pat/sim/demography.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <ostream>
#include <string>
#include <vector>

namespace pat::tools {
namespace {

using namespace sim;

std::string date_text(Date date) {
    const auto value = date.ymd();
    return std::format("{:04}-{:02}-{:02}", value.year, value.month, value.day);
}

std::string ratio(std::uint64_t numerator, std::uint64_t denominator, double scale = 1.0) {
    return denominator == 0
               ? "n/a"
               : std::format("{:.3f}",
                             static_cast<double>(numerator) / static_cast<double>(denominator) * scale);
}

std::uint64_t extinct_count(const World& world) {
    std::uint64_t count = 0;
    for (std::size_t index = 0; index < world.dynasties().size(); ++index) {
        count += world.dynasty_extinct(DynastyId(static_cast<std::uint32_t>(index))) ? 1U : 0U;
    }
    return count;
}

void print_population(const World& world, std::ostream& output) {
    output << std::format("dynasty_population date={} living={} archived={} houses={} extinct={}\n",
                          date_text(world.today()),
                          world.living().size(),
                          world.archived_count(),
                          world.dynasties().size(),
                          extinct_count(world));
}

struct Cohort {
    std::uint64_t births = 0;
    std::uint64_t deaths = 0;
    std::uint64_t lifespan_days = 0;
    std::uint64_t restricted_lifespan_days = 0;
    std::uint64_t living = 0;
    std::uint64_t married_deceased_women = 0;
    std::uint64_t children_of_deceased_women = 0;
    std::uint64_t married_living_women = 0;
    std::uint64_t children_of_living_women = 0;
    std::uint64_t unmarried_deceased_women = 0;
    std::uint64_t unmarried_living_women = 0;
    std::uint64_t married_mature_living_women = 0;
    std::uint64_t children_of_mature_living_women = 0;

    void add(const World& world, CharacterId id, Date end, int horizon_days, int completion_age) {
        const auto& people = world.characters();
        const auto index = id.index();
        ++births;
        const bool alive = world.is_alive(id);
        const Date last_observed = alive ? end : people.death_date[index];
        const auto age_days = last_observed - people.birth_date[index];
        restricted_lifespan_days += static_cast<std::uint64_t>(std::min(age_days, horizon_days));
        if (alive) {
            ++living;
        } else {
            ++deaths;
            lifespan_days += static_cast<std::uint64_t>(age_days);
        }
        if (people.sex[index] != Sex::Female) {
            return;
        }
        if (people.marriages[index] == 0) {
            if (alive) {
                ++unmarried_living_women;
            } else {
                ++unmarried_deceased_women;
            }
        } else if (alive) {
            ++married_living_women;
            const auto children = kin::child_count(world, id);
            children_of_living_women += children;
            if (age_years(people.birth_date[index], end) >= completion_age) {
                ++married_mature_living_women;
                children_of_mature_living_women += children;
            }
        } else {
            ++married_deceased_women;
            children_of_deceased_women += kin::child_count(world, id);
        }
    }
};

}  // namespace

void report_dynasty_statistics(Simulation& simulation,
                               int days,
                               std::ostream& output,
                               const DemographyRules& demography) {
    const World& initial = simulation.world();
    const Date start = initial.today();
    const std::size_t initial_slots = initial.characters().ids.capacity();
    std::vector<std::size_t> initial_house_sizes;
    initial_house_sizes.reserve(initial.dynasties().size());
    for (std::size_t index = 0; index < initial.dynasties().size(); ++index) {
        initial_house_sizes.push_back(
            initial.members_of(DynastyId(static_cast<std::uint32_t>(index))).size());
    }
    print_population(initial, output);
    for (int day = 0; day < days; ++day) {
        (void)simulation.tick();
        const World& world = simulation.world();
        if (world.today().day_of_year() == 0 || day == days - 1) {
            print_population(world, output);
        }
    }

    const World& world = simulation.world();
    const Date end = world.today();
    // In the century run, early births are followed for at least 80 years. Count survivors separately
    // when reporting the mean age at death.
    const Date early_through = std::min(end, anniversary_in_year(start, start.year() + 20));
    const int horizon_days = end - early_through;
    const auto& age_factors = demography.age_factor;
    const auto& last_factor = age_factors.buckets[static_cast<std::size_t>(age_factors.count - 1)];
    // Include pregnancies that began in the last fertile year and completed after it.
    const int completion_age = last_factor.value == 0
                                   ? last_factor.from_age + (demography.pregnancy_months + 11) / 12
                                   : std::numeric_limits<int>::max();
    std::uint64_t live_births = 0;
    std::uint64_t boys = 0;
    Cohort early;
    const auto& people = world.characters();
    for (std::size_t index = initial_slots; index < people.ids.capacity(); ++index) {
        const CharacterId id(static_cast<std::uint32_t>(index));
        if (!world.exists(id) || people.birth_date[index] <= start || people.birth_date[index] > end) {
            continue;
        }
        ++live_births;
        boys += people.sex[index] == Sex::Male ? 1U : 0U;
        if (people.birth_date[index] <= early_through) {
            early.add(world, id, end, horizon_days, completion_age);
        }
    }
    std::uint64_t initial_houses = 0;
    std::uint64_t extinct_initial_houses = 0;
    std::uint64_t initial_twelve = 0;
    std::uint64_t extinct_initial_twelve = 0;
    for (std::size_t index = 0; index < initial_house_sizes.size(); ++index) {
        const bool extinct = world.dynasty_extinct(DynastyId(static_cast<std::uint32_t>(index)));
        if (initial_house_sizes[index] != 0) {
            ++initial_houses;
            extinct_initial_houses += extinct ? 1U : 0U;
        }
        if (initial_house_sizes[index] == 12) {
            ++initial_twelve;
            extinct_initial_twelve += extinct ? 1U : 0U;
        }
    }
    output << std::format("dynasty_statistics start={} end={} days={} calendar=Julian\n"
                          "dynasty_births interval=({},{}] live_births={} boys={} boys_percent={} "
                          "excluded=initial_people,stillbirths,miscarriages\n",
                          date_text(start),
                          date_text(end),
                          end - start,
                          date_text(start),
                          date_text(end),
                          live_births,
                          boys,
                          ratio(boys, live_births, 100.0));
    const auto completed_women = early.married_deceased_women + early.married_mature_living_women;
    const auto completed_children = early.children_of_deceased_women + early.children_of_mature_living_women;
    output << std::format(
        "dynasty_early_cohort birth_interval=({},{}] births={} minimum_followup_days={} "
        "deceased={} living_censored={} observed_death_mean_years={} lifespan_days={} "
        "followup_horizon_days={} restricted_lifespan_days={} year_unit_days=365.25\n"
        "dynasty_fertility cohort=early_births completion=death_or_age_{} ever_married_deceased_women={} "
        "liveborn_children={} children_per_woman={} ever_married_living_incomplete={} "
        "children_of_incomplete_women={} never_married_deceased_excluded={} "
        "never_married_living_incomplete={} completed_ever_married_women={} "
        "completed_liveborn_children={}\n",
        date_text(start),
        date_text(early_through),
        early.births,
        horizon_days,
        early.deaths,
        early.living,
        ratio(early.lifespan_days, early.deaths, 1.0 / 365.25),
        early.lifespan_days,
        horizon_days,
        early.restricted_lifespan_days,
        completion_age,
        early.married_deceased_women,
        early.children_of_deceased_women,
        ratio(completed_children, completed_women),
        early.married_living_women - early.married_mature_living_women,
        early.children_of_living_women - early.children_of_mature_living_women,
        early.unmarried_deceased_women,
        early.unmarried_living_women,
        completed_women,
        completed_children);
    output << std::format(
        "dynasty_extinction initially_nonempty_houses={} extinct={} percent={} "
        "initially_twelve_houses={} extinct_twelve={} percent_twelve={} threshold_X=uncalibrated\n"
        "dynasty_statistics_note provisional_GDD_13.1_ranges=not_pass_fail "
        "lifespan=observed_deaths_not_life_expectancy fertility=completed_cohort "
        "living_observations=right_censored plateau=inspect_yearly_population_series\n",
        initial_houses,
        extinct_initial_houses,
        ratio(extinct_initial_houses, initial_houses, 100.0),
        initial_twelve,
        extinct_initial_twelve,
        ratio(extinct_initial_twelve, initial_twelve, 100.0));
}

}  // namespace pat::tools
