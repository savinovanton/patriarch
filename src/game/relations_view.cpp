#include "pat/game/relations_view.hpp"

#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/relations_rules.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>

namespace pat::game {
namespace {

using core::Fixed32;
using loc::Arg;
using sim::CharacterId;
using sim::FeudLevel;
using sim::FeudMediationMode;
using sim::FeudPayment;

constexpr std::size_t kMaxRelationRows = 30;
constexpr std::size_t kMaxRelationSources = 3;

struct RelationScores {
    CharacterId target;
    Fixed32 opinion;
    Fixed32 reverse_opinion;
    FeudLevel level = FeudLevel::None;
    FeudLevel reverse_level = FeudLevel::None;
    const sim::FeudRow* pair = nullptr;

    [[nodiscard]] FeudLevel effective_level() const {
        return pair == nullptr ? FeudLevel::None : pair->effective_level();
    }

    [[nodiscard]] Fixed32 effective_opinion() const { return std::min(opinion, reverse_opinion); }
};

RelationScores read_scores(const sim::World& world, CharacterId holder, CharacterId target) {
    RelationScores scores;
    scores.target = target;
    scores.opinion = world.get_opinion(holder, target);
    scores.reverse_opinion = world.get_opinion(target, holder);
    scores.pair = world.feud_pair(holder, target);
    if (scores.pair != nullptr) {
        const auto& pair = *scores.pair;
        const bool forward = holder == pair.lo;
        scores.level = forward ? pair.level_lo_hi : pair.level_hi_lo;
        scores.reverse_level = forward ? pair.level_hi_lo : pair.level_lo_hi;
    }
    return scores;
}

const sim::RelationsRules& view_rules(const sim::CommandContent& content) {
    static const auto defaults = sim::RelationsRules::defaults();
    return content.relations == nullptr ? defaults : *content.relations;
}

ui::RelationDate view_date(const loc::Localizer& loc, sim::Date date) {
    return date == sim::kNoDate ? ui::RelationDate{} : ui::RelationDate{date.days(), format_date(loc, date)};
}

std::string_view level_key(ui::RelationLevel level) {
    switch (level) {
        case ui::RelationLevel::Cooling:
            return "ui.feud.cooling.name";
        case ui::RelationLevel::Rivalry:
            return "ui.feud.rivalry.name";
        case ui::RelationLevel::Feud:
            return "ui.feud.feud.name";
        case ui::RelationLevel::None:
            return "relations.level.none";
    }
    return "relations.level.none";
}

std::string points(const loc::Localizer& loc, Fixed32 value, bool with_sign = false) {
    return format_breakdown_value(loc, sim::economy::Unit::Points, value.raw(), with_sign);
}

ui::Explanation relation_breakdown(const loc::Localizer& loc, const sim::economy::Breakdown& breakdown) {
    BreakdownTooltip options;
    options.signed_total = true;
    return breakdown_explanation(loc, breakdown, options);
}

void opinion_sources(const loc::Localizer& loc,
                     const sim::World& world,
                     CharacterId holder,
                     CharacterId target,
                     std::vector<ui::RelationSourceView>& sources,
                     Fixed32& other) {
    std::array<sim::OpinionSource, sim::kMaxOpinionSources> entries{};
    const auto copied = std::ranges::copy(world.opinion_sources(holder, target), entries.begin());
    std::sort(entries.begin(), copied.out, [](const auto& a, const auto& b) {
        return std::pair{-std::abs(a.value.raw()), a.reason} < std::pair{-std::abs(b.value.raw()), b.reason};
    });
    for (auto entry = entries.begin(); entry != copied.out; ++entry) {
        if (entry->reason == sim::kOtherOpinionReason || sources.size() == kMaxRelationSources) {
            other += entry->value;
            continue;
        }
        auto key = std::string(sim::relations::reason_key(entry->reason));
        if (key.empty()) {
            key = "relations.reason.code_" + std::to_string(entry->reason);
        }
        auto label = loc.resolves(key) ? loc.format(key) : opinion_reason_label(loc, entry->reason);
        sources.push_back({entry->reason, std::move(key), entry->value, std::move(label)});
    }
}

void add_denials(const loc::Localizer& loc,
                 std::span<const sim::FeudDenial> source,
                 std::vector<ui::RelationDenialView>& dest) {
    for (const auto denial : source) {
        const auto code = static_cast<std::uint8_t>(denial);
        if (std::ranges::find(dest, code, &ui::RelationDenialView::code) == dest.end()) {
            const auto key = sim::feud_denial_key(denial);
            dest.push_back({code, std::string(key), loc.format(key)});
        }
    }
}

using MediationOptions = std::array<sim::MediationPreview, 2>;

MediationOptions mediation_options(const sim::World& world,
                                   sim::DynastyId actor,
                                   CharacterId holder,
                                   CharacterId target,
                                   FeudMediationMode mode,
                                   const sim::CommandContent& content) {
    return {sim::preview_mediation(world, actor, {holder, target, mode, FeudPayment::Money}, content),
            sim::preview_mediation(world, actor, {holder, target, mode, FeudPayment::Influence}, content)};
}

ui::MediationPreview project_mediation(const loc::Localizer& loc,
                                       const sim::World& world,
                                       const sim::MediationPreview& preview,
                                       FeudPayment payment) {
    ui::MediationPreview view;
    view.allowed = preview.allowed;
    add_denials(loc, preview.denials, view.denials);
    view.head = family_id(world, preview.head);
    view.pay = static_cast<ui::RelationPayment>(payment);
    view.cost_kop = preview.cost_kop;
    view.cost_influence_x100 = preview.cost_influence_x100;
    view.money_shortfall = preview.money_shortfall;
    view.influence_shortfall_x100 = preview.influence_shortfall_x100;
    view.power = preview.power;
    view.explanation = relation_breakdown(loc, preview.explanation);
    view.delta_ab = preview.delta_ab;
    view.delta_ba = preview.delta_ba;
    view.level_ab = static_cast<ui::RelationLevel>(preview.level_ab);
    view.level_ba = static_cast<ui::RelationLevel>(preview.level_ba);
    view.cooldown_until = view_date(loc, preview.cooldown_until);
    view.truce_until = view_date(loc, preview.truce_until);
    view.unity_delta = preview.unity_delta;
    return view;
}

ui::RelationRowView relation_row(const loc::Localizer& loc,
                                 const sim::World& world,
                                 CharacterId holder,
                                 const RelationScores& scores,
                                 const core::StringInterner* names) {
    ui::RelationRowView row;
    row.target = family_id(world, scores.target);
    row.name = character_display_name(world, scores.target, names);
    row.opinion = scores.opinion;
    row.level = static_cast<ui::RelationLevel>(scores.level);
    row.reverse_opinion = scores.reverse_opinion;
    row.reverse_level = static_cast<ui::RelationLevel>(scores.reverse_level);
    row.effective_opinion = scores.effective_opinion();
    row.effective_level = static_cast<ui::RelationLevel>(scores.effective_level());
    opinion_sources(loc, world, holder, scores.target, row.sources, row.other);
    if (scores.pair != nullptr) {
        row.since = view_date(loc, scores.pair->since);
        row.truce_until = view_date(loc, scores.pair->truce_until);
        row.mediation_ready = view_date(loc, scores.pair->mediation_ready);
    }
    return row;
}

void set_mediation_options(const loc::Localizer& loc,
                           ui::RelationRowView& row,
                           std::span<const sim::MediationPreview> soften) {
    row.can_mediate = std::ranges::any_of(soften, &sim::MediationPreview::allowed);
    if (!row.can_mediate) {
        for (const auto& preview : soften) {
            add_denials(loc, preview.denials, row.denials);
        }
    }
}

ui::RelationApproachView mediation_approach(const loc::Localizer& loc,
                                            const sim::World& world,
                                            ui::RelationApproach approach,
                                            std::string_view key,
                                            const MediationOptions& options) {
    auto label = loc.format(key);
    const auto& prices = options.front();
    if (!prices.explanation.empty()) {
        label = loc.format("relations.tooltip.approach_price",
                           {Arg("approach", label),
                            Arg("money", format_money(loc, prices.cost_kop)),
                            Arg("influence", format_decimal(loc, prices.cost_influence_x100, 2))});
    }
    return {approach,
            std::move(label),
            std::array{project_mediation(loc, world, options[0], FeudPayment::Money),
                       project_mediation(loc, world, options[1], FeudPayment::Influence)}};
}

ui::Explanation relation_explanation(const loc::Localizer& loc,
                                     std::string_view holder,
                                     const ui::RelationTooltipView& view) {
    ui::Explanation result;
    const auto& row = view.row;
    result.label = loc.format("relations.tooltip.title", {Arg("holder", holder), Arg("target", row.name)});
    result.value = points(loc, row.opinion, true);
    result.note = loc.format(level_key(row.level));
    if (view.current_threshold) {
        result.note =
            loc.format("relations.tooltip.current_threshold",
                       {Arg("level", result.note), Arg("threshold", points(loc, *view.current_threshold))});
    }
    if (view.next_level) {
        result.lines.push_back(loc.format("relations.tooltip.next_threshold",
                                          {Arg("level", loc.format(level_key(*view.next_level))),
                                           Arg("threshold", points(loc, *view.threshold)),
                                           Arg("gap", points(loc, *view.points_to_threshold))}));
    }
    for (const auto& source : row.sources) {
        result.terms.push_back({source.label, points(loc, source.value, true), {}, {}});
    }
    if (row.other != Fixed32{}) {
        result.terms.push_back(
            {opinion_reason_label(loc, sim::kOtherOpinionReason), points(loc, row.other, true), {}, {}});
    }
    if (!view.approaches.empty()) {
        result.lines.push_back(loc.format("relations.tooltip.reconciliation"));
        for (const auto& approach : view.approaches) {
            result.lines.push_back(approach.label);
        }
    }
    return result;
}

ui::PairConflictView pair_conflict(const loc::Localizer& loc,
                                   const sim::World& world,
                                   const sim::FeudRow& pair,
                                   const core::StringInterner* names) {
    ui::PairConflictView view;
    view.a = family_id(world, pair.lo);
    view.b = family_id(world, pair.hi);
    view.name_a = character_display_name(world, pair.lo, names);
    view.name_b = character_display_name(world, pair.hi, names);
    view.opinion_ab = world.get_opinion(pair.lo, pair.hi);
    view.opinion_ba = world.get_opinion(pair.hi, pair.lo);
    view.level_ab = static_cast<ui::RelationLevel>(pair.level_lo_hi);
    view.level_ba = static_cast<ui::RelationLevel>(pair.level_hi_lo);
    view.effective_opinion = std::min(view.opinion_ab, view.opinion_ba);
    view.effective_level = static_cast<ui::RelationLevel>(pair.effective_level());
    view.peak = static_cast<ui::RelationLevel>(pair.peak);
    view.since = view_date(loc, pair.since);
    view.truce_until = view_date(loc, pair.truce_until);
    view.mediation_ready = view_date(loc, pair.mediation_ready);
    opinion_sources(loc, world, pair.lo, pair.hi, view.sources_ab, view.other_ab);
    opinion_sources(loc, world, pair.hi, pair.lo, view.sources_ba, view.other_ba);
    return view;
}

}  // namespace

std::vector<ui::RelationRowView> relation_rows_view(const loc::Localizer& loc,
                                                    const sim::World& world,
                                                    sim::DynastyId actor,
                                                    CharacterId holder,
                                                    const sim::CommandContent& content,
                                                    const core::StringInterner* names,
                                                    std::optional<ui::RelationPayment> payment) {
    if (!world.dynasty_mode() || !world.is_alive(holder)) {
        return {};
    }
    const auto members = world.members_of(world.characters().dynasty[holder.index()]);
    std::vector<RelationScores> sorted;
    sorted.reserve(members.size());
    for (const auto target : members) {
        if (target != holder) {
            sorted.push_back(read_scores(world, holder, target));
        }
    }
    const auto end = sorted.begin() + static_cast<std::ptrdiff_t>(std::min(sorted.size(), kMaxRelationRows));
    std::ranges::partial_sort(sorted.begin(), end, sorted.end(), {}, [](const auto& scores) {
        return std::tuple{-static_cast<int>(scores.level), scores.opinion, scores.target};
    });
    std::vector<ui::RelationRowView> rows;
    rows.reserve(static_cast<std::size_t>(end - sorted.begin()));
    for (auto it = sorted.begin(); it != end; ++it) {
        auto row = relation_row(loc, world, holder, *it, names);
        if (payment) {
            const auto pay =
                *payment == ui::RelationPayment::Money ? FeudPayment::Money : FeudPayment::Influence;
            const auto option = sim::preview_mediation(
                world, actor, {holder, it->target, FeudMediationMode::Soften, pay}, content);
            set_mediation_options(loc, row, std::span{&option, 1u});
        } else {
            const auto options =
                mediation_options(world, actor, holder, it->target, FeudMediationMode::Soften, content);
            set_mediation_options(loc, row, options);
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::optional<ui::RelationRowView> relation_pair_view(const loc::Localizer& loc,
                                                      const sim::World& world,
                                                      CharacterId holder,
                                                      CharacterId target,
                                                      const core::StringInterner* names) {
    if (!world.feud_pair_ok(holder, target)) {
        return std::nullopt;
    }
    return relation_row(loc, world, holder, read_scores(world, holder, target), names);
}

std::optional<ui::RelationTooltipView> relation_tooltip_view(const loc::Localizer& loc,
                                                             const sim::World& world,
                                                             sim::DynastyId actor,
                                                             CharacterId holder,
                                                             CharacterId target,
                                                             const sim::CommandContent& content,
                                                             const core::StringInterner* names) {
    if (!world.feud_pair_ok(holder, target)) {
        return std::nullopt;
    }
    const auto scores = read_scores(world, holder, target);
    const auto soften = mediation_options(world, actor, holder, target, FeudMediationMode::Soften, content);
    ui::RelationTooltipView view;
    view.holder = family_id(world, holder);
    view.row = relation_row(loc, world, holder, scores, names);
    set_mediation_options(loc, view.row, soften);
    const auto& enter = view_rules(content).enter;
    const auto level = static_cast<std::size_t>(scores.level);
    if (level != 0) {
        view.current_threshold = enter[level - 1];
    }
    if (level < enter.size()) {
        view.next_level = static_cast<ui::RelationLevel>(level + 1);
        view.threshold = enter[level];
        view.points_to_threshold = std::max(Fixed32{}, scores.opinion - *view.threshold);
    }
    if (scores.effective_level() != FeudLevel::None) {
        const auto reconcile =
            mediation_options(world, actor, holder, target, FeudMediationMode::Reconcile, content);
        view.approaches = {
            {ui::RelationApproach::Time, loc.format("relations.approach.time"), std::nullopt},
            mediation_approach(loc, world, ui::RelationApproach::Soften, "relations.approach.soften", soften),
            mediation_approach(
                loc, world, ui::RelationApproach::Reconcile, "relations.approach.reconcile", reconcile),
            {ui::RelationApproach::Gift, loc.format("relations.approach.gift"), std::nullopt},
            {ui::RelationApproach::Marriage, loc.format("relations.approach.marriage"), std::nullopt},
            {ui::RelationApproach::Events, loc.format("relations.approach.events"), std::nullopt}};
    }
    view.explanation = relation_explanation(loc, character_display_name(world, holder, names), view);
    return view;
}

ui::HouseConflictsView house_conflicts_view(const loc::Localizer& loc,
                                            const sim::World& world,
                                            sim::DynastyId dynasty,
                                            const sim::CommandContent& content,
                                            const core::StringInterner* names) {
    ui::HouseConflictsView view;
    if (!world.dynasty_mode() || !world.exists(dynasty)) {
        return view;
    }
    view.dynasty = ui::RelationsHouseId(dynasty.value());
    view.unity = world.dynasties().unity[dynasty.index()];
    sim::RelationUnityPairs unity_pairs;
    for (const auto& pair : world.feud_rows()) {
        if (world.characters().dynasty[pair.lo.index()] != dynasty ||
            (pair.effective_level() == FeudLevel::None && !pair.has_truce(world.today()))) {
            continue;
        }
        ++view.counts[static_cast<std::size_t>(pair.effective_level())];
        sim::count_relation_unity_pair(unity_pairs, pair, world.today());
        view.pairs.push_back(pair_conflict(loc, world, pair, names));
    }
    std::ranges::sort(view.pairs, {}, [](const auto& pair) {
        return std::tuple{-static_cast<int>(pair.effective_level), pair.effective_opinion, pair.a, pair.b};
    });
    sim::economy::Breakdown unity;
    (void)sim::relation_unity_pressure(view_rules(content), unity_pairs, view.unity, &unity);
    view.unity_breakdown = relation_breakdown(loc, unity);
    return view;
}

ui::MediationPreview mediation_preview(const loc::Localizer& loc,
                                       const sim::World& world,
                                       sim::DynastyId actor,
                                       const sim::cmd::MediateFeud& command,
                                       const sim::CommandContent& content) {
    return project_mediation(loc, world, sim::preview_mediation(world, actor, command, content), command.pay);
}

ui::GiftPreview gift_preview(const loc::Localizer& loc,
                             const sim::World& world,
                             sim::DynastyId actor,
                             const sim::cmd::GiftToMember& command,
                             const sim::CommandContent& content) {
    const auto preview = sim::preview_gift(world, actor, command, content);
    ui::GiftPreview view;
    view.allowed = preview.allowed;
    add_denials(loc, preview.denials, view.denials);
    view.recipient = family_id(world, command.recipient);
    view.head = family_id(world, preview.head);
    view.enemy = family_id(world, preview.enemy);
    view.pay = static_cast<ui::RelationPayment>(command.pay);
    view.amount = command.amount;
    view.cost_kop = preview.cost_kop;
    view.cost_influence_x100 = preview.cost_influence_x100;
    view.money_shortfall = preview.money_shortfall;
    view.influence_shortfall_x100 = preview.influence_shortfall_x100;
    view.delta_head = preview.delta_head;
    view.delta_enemy = preview.delta_enemy;
    return view;
}

}  // namespace pat::game
