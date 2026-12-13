#include "pat/sim/diplomacy/opinion.hpp"

#include "pat/sim/diplomacy/rules.hpp"
#include "pat/sim/dynasty_relation.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace pat::sim::diplomacy {

namespace {

constexpr std::int64_t kPoints = core::Fixed32::one_raw;

std::array<bool, kLastTreatyKind> active_treaty_kinds(const World& world, DynastyId a, DynastyId b) {
    std::array<bool, kLastTreatyKind> kinds{};
    if (world.find_relation(a, b) == nullptr) {
        return kinds;  // A treaty requires a row in each direction.
    }

    const Date today = world.today();
    for (const TreatyRow& treaty : world.diplomacy().treaties) {
        const bool same_pair = (treaty.a == a && treaty.b == b) || (treaty.a == b && treaty.b == a);
        if (same_pair && treaty.start <= today && (treaty.end == kNoDate || today < treaty.end)) {
            kinds[static_cast<std::size_t>(treaty.kind) - 1] = true;
        }
    }
    return kinds;
}

void add_points(economy::Breakdown& out, economy::NodeIndex parent, std::uint16_t code, std::int32_t points) {
    out.add_term(parent, code, points * kPoints);
}

}  // namespace

std::int32_t relation_opinion(
    const World& world, const DiplomacyRules& rules, DynastyId a, DynastyId b, economy::Breakdown* out) {
    const std::int32_t kin = dynasty_relation(world, a, b) * rules.opinion_kin_weight_pm / 1000;
    const auto official_head = [&world](DynastyId house) {
        const auto head = world.exists(house) ? world.dynasties().head[house.index()] : CharacterId{};
        return world.is_alive(head) ? head : CharacterId{};
    };
    const CharacterId head_a = official_head(a);
    const CharacterId head_b = official_head(b);
    const std::int32_t head =
        world.get_opinion(head_a, head_b).to_int() * rules.opinion_head_weight_pm / 1000;

    const auto mods = world.relation_mods(a, b);
    std::array<std::int32_t, kMaxModsPerRelation> mod_values{};
    std::int32_t mod_sum = 0;
    for (const RelationMod& mod : mods) {
        const std::int32_t value = mod_value(mod);
        mod_values[mod.slot] = value;
        mod_sum += value;
    }

    const auto active_treaties = active_treaty_kinds(world, a, b);
    std::int32_t treaty_sum = 0;
    for (std::size_t i = 0; i < active_treaties.size(); ++i) {
        if (active_treaties[i]) {
            treaty_sum += rules.treaties[i].opinion_bonus;
        }
    }

    const std::int32_t sum = kin + head + mod_sum + treaty_sum;
    const std::int32_t total = std::clamp(sum, -100, 100);
    if (out != nullptr) {
        using namespace opinion_term;
        out->begin(kOpinion, economy::Unit::Points, total * kPoints);
        add_points(*out, economy::kRootNode, kKin, kin);
        add_points(*out, economy::kRootNode, kHead, head);
        add_points(*out, economy::kRootNode, kFaith, 0);  // E31 supplies the faith term.
        const auto mod_node = out->add_term(economy::kRootNode, kModifiers, mod_sum * kPoints);
        for (const RelationMod& mod : mods) {
            add_points(
                *out, mod_node, static_cast<std::uint16_t>(kFirstModifier + mod.slot), mod_values[mod.slot]);
        }
        const auto treaty_node = out->add_term(economy::kRootNode, kTreaties, treaty_sum * kPoints);
        for (std::size_t i = 0; i < active_treaties.size(); ++i) {
            if (active_treaties[i]) {
                add_points(*out,
                           treaty_node,
                           static_cast<std::uint16_t>(kFirstTreaty + i),
                           rules.treaties[i].opinion_bonus);
            }
        }
        if (sum != total) {
            add_points(*out, economy::kRootNode, kOpinionClamp, total - sum);
        }
    }
    return total;
}

bool in_feud(const World& world, const DiplomacyRules& rules, DynastyId a, DynastyId b) {
    if (const RelationRow* row = world.find_relation(a, b)) {
        return (row->flags & kRelationFeud) != 0;
    }
    return a != b && world.exists(a) && world.exists(b) &&
           relation_opinion(world, rules, a, b) <= rules.opinion_feud_enter;
}

std::int32_t fear(const World& world, DynastyId respondent, DynastyId proposer, economy::Breakdown* out) {
    std::int32_t honor = 0;
    std::int32_t favor = 0;
    if (world.exists(respondent) && world.exists(proposer)) {
        const auto& honors = world.dynasties().honor;
        honor = honors[proposer.index()] / 20 - honors[respondent.index()] / 20;
        favor = world.court_favor_x100(proposer) / 500 - world.court_favor_x100(respondent) / 500;
    }
    const std::int32_t sum = honor + favor;
    const std::int32_t total = std::clamp(sum, -20, 20);
    if (out != nullptr) {
        using namespace opinion_term;
        out->begin(kFear, economy::Unit::Points, total * kPoints);
        add_points(*out, economy::kRootNode, kHonor, honor);
        add_points(*out, economy::kRootNode, kFavor, favor);
        if (sum != total) {
            add_points(*out, economy::kRootNode, kFearClamp, total - sum);
        }
    }
    return total;
}

bool has_active_treaty(const World& world, DynastyId a, DynastyId b) {
    return std::ranges::any_of(active_treaty_kinds(world, a, b), [](bool active) { return active; });
}

}  // namespace pat::sim::diplomacy
