#include "pat/ui/family_tree_layout.hpp"

#include <algorithm>
#include <cstddef>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace pat::ui {
namespace {

constexpr int kMargin = 20;
constexpr int kSpouseGap = 20;
constexpr int kBranchGap = 32;
constexpr int kRowStep = 140;
constexpr int kGutter = (kRowStep - kFamilyCardHeight) / 2;
constexpr std::size_t kMissing = static_cast<std::size_t>(-1);

struct Unit {
    std::vector<std::size_t> people;
    std::vector<std::size_t> parents;
    std::vector<std::size_t> children;
    std::vector<std::size_t> branches;
    int rank = 0;
    int width = 0;
    int span = 0;
    int left = 0;
};

}  // namespace

FamilyLayout layout_family_tree(const FamilyTreeSnapshot& tree, const FamilyTreeFilter& filter) {
    FamilyLayout result;
    std::vector<const FamilyPerson*> people;
    for (const auto& person : tree.people) {
        if (person.id.valid()) {
            people.push_back(&person);
        }
    }
    // The full value tie-break also makes malformed duplicate IDs independent of input order.
    std::sort(people.begin(), people.end(), [](const auto* a, const auto* b) {
        if (a->id != b->id) {
            return a->id < b->id;
        }
        return std::tie(a->father,
                        a->mother,
                        a->spouse,
                        a->former_spouses,
                        a->name,
                        a->full_name,
                        a->birth_year,
                        a->death_year,
                        a->age,
                        a->archived,
                        a->female,
                        a->member) < std::tie(b->father,
                                              b->mother,
                                              b->spouse,
                                              b->former_spouses,
                                              b->name,
                                              b->full_name,
                                              b->birth_year,
                                              b->death_year,
                                              b->age,
                                              b->archived,
                                              b->female,
                                              b->member);
    });
    people.erase(std::unique(people.begin(),
                             people.end(),
                             [](const auto* a, const auto* b) { return a->id == b->id; }),
                 people.end());
    const auto count = people.size();
    const auto find = [&](FamilyId id) -> std::size_t {
        const auto it =
            std::lower_bound(people.begin(), people.end(), id, [](const auto* person, FamilyId key) {
                return person->id < key;
            });
        return it != people.end() && (*it)->id == id ? static_cast<std::size_t>(it - people.begin())
                                                     : kMissing;
    };
    std::vector<std::vector<std::size_t>> children(count);
    // Keep both directions for branch filters, including one-sided links in partial snapshots.
    std::vector<std::vector<std::size_t>> partners(count);
    for (std::size_t i = 0; i < count; ++i) {
        for (auto id : {people[i]->father, people[i]->mother}) {
            const auto parent = find(id);
            if (parent != kMissing && parent != i) {
                children[parent].push_back(i);
            }
        }
        const auto connect = [&](FamilyId id) {
            const auto partner = find(id);
            if (partner != kMissing && partner != i) {
                partners[i].push_back(partner);
                partners[partner].push_back(i);
            }
        };
        connect(people[i]->spouse);
        for (auto former : people[i]->former_spouses)
            connect(former);
    }
    for (auto& links : partners) {
        std::sort(links.begin(), links.end());
        links.erase(std::unique(links.begin(), links.end()), links.end());
    }
    // Each traversal visits a person once, even if parent links contain a cycle.
    const auto descendants = [&](std::vector<bool>& marked, std::vector<std::size_t> queue) {
        for (std::size_t cursor = 0; cursor < queue.size(); ++cursor) {
            for (auto child : children[queue[cursor]]) {
                if (!marked[child]) {
                    marked[child] = true;
                    queue.push_back(child);
                }
            }
        }
    };
    std::vector<bool> included(count, !filter.branch.valid());
    if (filter.branch.valid()) {
        const auto branch = find(filter.branch);
        if (branch != kMissing) {
            included[branch] = true;
            descendants(included, {branch});
            const auto bloodline = included;
            for (std::size_t i = 0; i < count; ++i) {
                if (bloodline[i]) {
                    for (auto partner : partners[i])
                        included[partner] = true;
                }
            }
        }
    }
    std::vector<bool> hidden(count, false);
    for (auto id : filter.collapsed) {
        const auto parent = find(id);
        if (parent != kMissing) {
            std::vector<bool> marked(count, false);
            marked[parent] = true;
            descendants(marked, {parent});
            for (std::size_t i = 0; i < count; ++i) {
                hidden[i] = hidden[i] || (marked[i] && i != parent);
            }
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        included[i] = included[i] && !hidden[i] &&
                      (!filter.living_only || (!people[i]->archived && people[i]->death_year == 0));
    }
    // External spouses belong to the branch of their partner and disappear with that branch.
    for (std::size_t i = 0; i < count; ++i) {
        if (!people[i]->member && !partners[i].empty() &&
            std::all_of(
                partners[i].begin(), partners[i].end(), [&](auto partner) { return hidden[partner]; })) {
            included[i] = false;
        }
    }

    // A unit is a single card or a couple. Pairing is canonical even for one-sided spouse links.
    std::vector<Unit> units;
    std::vector<std::size_t> unit_for(count, kMissing);
    const auto add_unit = [&](std::size_t first, std::size_t second) {
        Unit unit;
        unit.people.push_back(first);
        unit_for[first] = units.size();
        if (second != kMissing) {
            unit.people.push_back(second);
            unit_for[second] = units.size();
        }
        unit.width = second == kMissing ? kFamilyCardWidth : 2 * kFamilyCardWidth + kSpouseGap;
        units.push_back(std::move(unit));
    };
    // Pair first, then add singles: a spouse with a smaller ID may have no reciprocal link.
    for (std::size_t i = 0; i < count; ++i) {
        const auto spouse = find(people[i]->spouse);
        if (included[i] && unit_for[i] == kMissing && spouse != kMissing && spouse != i && included[spouse] &&
            unit_for[spouse] == kMissing) {
            add_unit(std::min(i, spouse), std::max(i, spouse));
        }
    }
    // A widowed pair still belongs on one row. Never displace a present marriage or imply
    // that two living former partners are still married. Other unions remain in the sidebar.
    for (std::size_t i = 0; i < count; ++i) {
        if (!included[i] || unit_for[i] != kMissing || people[i]->spouse.valid())
            continue;
        for (auto partner : partners[i]) {
            if (included[partner] && unit_for[partner] == kMissing && !people[partner]->spouse.valid() &&
                (people[i]->archived || people[partner]->archived)) {
                add_unit(std::min(i, partner), std::max(i, partner));
                break;
            }
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (included[i] && unit_for[i] == kMissing) {
            add_unit(i, kMissing);
        }
    }
    if (units.empty()) {
        return result;
    }
    for (std::size_t child = 0; child < count; ++child) {
        if (!included[child]) {
            continue;
        }
        const auto target = unit_for[child];
        for (auto id : {people[child]->father, people[child]->mother}) {
            const auto parent = find(id);
            if (parent != kMissing && included[parent] && unit_for[parent] != target) {
                units[target].parents.push_back(unit_for[parent]);
            }
        }
    }
    std::vector<std::size_t> pending(units.size());
    std::set<std::size_t> ready;
    for (std::size_t i = 0; i < units.size(); ++i) {
        auto& parents = units[i].parents;
        std::sort(parents.begin(), parents.end());
        parents.erase(std::unique(parents.begin(), parents.end()), parents.end());
        pending[i] = parents.size();
        for (auto parent : parents) {
            units[parent].children.push_back(i);
        }
        if (parents.empty()) {
            ready.insert(i);
        }
    }
    std::vector<bool> processed(units.size(), false);
    std::vector<std::size_t> order;
    while (order.size() < units.size()) {
        if (ready.empty()) {
            // Break a malformed cycle at the first unprocessed unit; never loop or recurse.
            const auto it = std::find(processed.begin(), processed.end(), false);
            ready.insert(static_cast<std::size_t>(it - processed.begin()));
        }
        const auto current = *ready.begin();
        ready.erase(ready.begin());
        processed[current] = true;
        order.push_back(current);
        for (auto child : units[current].children) {
            if (!processed[child]) {
                units[child].rank = std::max(units[child].rank, units[current].rank + 1);
                if (--pending[child] == 0) {
                    ready.insert(child);
                }
            }
        }
    }
    std::vector<std::size_t> sequence(units.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        sequence[order[i]] = i;
    }
    std::vector<std::size_t> roots;
    for (auto current : order) {
        auto parent = kMissing;
        for (auto candidate : units[current].parents) {
            if (sequence[candidate] < sequence[current] && units[candidate].rank < units[current].rank &&
                (parent == kMissing || units[candidate].rank > units[parent].rank)) {
                parent = candidate;
            }
        }
        if (parent == kMissing) {
            roots.push_back(current);
        } else {
            units[parent].branches.push_back(current);
        }
    }
    // Forest spans prevent card intersections at every generation, including unequal subtrees.
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        auto& unit = units[*it];
        int span = 0;
        for (auto child : unit.branches) {
            span += units[child].span + (span == 0 ? 0 : kBranchGap);
        }
        unit.span = std::max(unit.width, span);
    }
    int left = kMargin;
    for (auto root : roots) {
        units[root].left = left;
        left += units[root].span + kBranchGap;
    }
    std::vector<FamilyNode> positions(count);
    for (auto current : order) {
        const auto& unit = units[current];
        int x = unit.left + (unit.span - unit.width) / 2;
        const int y = kMargin + unit.rank * kRowStep;
        for (auto person : unit.people) {
            positions[person] = {people[person]->id, x, y, !children[person].empty()};
            result.nodes.push_back(positions[person]);
            x += kFamilyCardWidth + kSpouseGap;
        }
        int span = 0;
        for (auto child : unit.branches) {
            span += units[child].span + (span == 0 ? 0 : kBranchGap);
        }
        int child_left = unit.left + (unit.span - span) / 2;
        for (auto child : unit.branches) {
            units[child].left = child_left;
            child_left += units[child].span + kBranchGap;
        }
        result.height = std::max(result.height, y + kFamilyCardHeight + kMargin);
    }
    result.width = left - kBranchGap + kMargin;
    const auto line = [&](int x1, int y1, int x2, int y2, bool spouses = false) {
        if (x1 != x2 || y1 != y2) {
            result.lines.push_back({x1, y1, x2, y2, spouses});
        }
    };
    for (const auto& unit : units) {
        const auto& first = positions[unit.people.front()];
        if (unit.people.size() == 2) {
            const auto& second = positions[unit.people.back()];
            line(first.x + kFamilyCardWidth,
                 first.y + kFamilyCardHeight / 2,
                 second.x,
                 second.y + kFamilyCardHeight / 2,
                 true);
        }
    }
    for (std::size_t child = 0; child < count; ++child) {
        if (!included[child]) {
            continue;
        }
        std::vector<std::size_t> parents;
        for (auto id : {people[child]->father, people[child]->mother}) {
            const auto parent = find(id);
            if (parent != kMissing && included[parent] &&
                sequence[unit_for[parent]] < sequence[unit_for[child]] &&
                units[unit_for[parent]].rank < units[unit_for[child]].rank) {
                parents.push_back(unit_for[parent]);
            }
        }
        std::sort(parents.begin(), parents.end());
        parents.erase(std::unique(parents.begin(), parents.end()), parents.end());
        for (auto parent : parents) {
            const auto& unit = units[parent];
            const auto& source = positions[unit.people.front()];
            const auto& target = positions[child];
            const int sx = source.x + unit.width / 2;
            const int sy = source.y + (unit.people.size() == 2 ? kFamilyCardHeight / 2 : kFamilyCardHeight);
            const int tx = target.x + kFamilyCardWidth / 2;
            const int upper = source.y + kFamilyCardHeight + kGutter;
            const int lower = target.y - kGutter;
            line(sx, sy, sx, upper);
            if (units[unit_for[child]].rank > unit.rank + 1) {
                // Skip-generation links use the outer margin, never the interior of a card.
                line(sx, upper, kMargin / 2, upper);
                line(kMargin / 2, upper, kMargin / 2, lower);
                line(kMargin / 2, lower, tx, lower);
            } else {
                line(sx, upper, tx, lower);
            }
            line(tx, lower, tx, target.y);
        }
    }
    std::sort(
        result.nodes.begin(), result.nodes.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return result;
}

}  // namespace pat::ui
