#include "pat/game/house_council.hpp"

#include "pat/game/campaign_labels.hpp"
#include "pat/game/event_log_view.hpp"
#include "pat/game/house_standing.hpp"
#include "pat/game/house_succession.hpp"
#include "pat/game/regency_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/marriage_candidates.hpp"
#include "pat/sim/marriage_text.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>

namespace pat::game {
namespace {

using loc::Arg;
using sim::economy::Unit;

ui::RecordKind record_kind(const sim::ChronicleEntry& entry) {
    switch (entry.kind) {
        case sim::ChronicleKind::Birth:
            return ui::RecordKind::Birth;
        case sim::ChronicleKind::Death:
            return ui::RecordKind::Death;
        case sim::ChronicleKind::HeadChanged:
            return ui::RecordKind::Head;
        case sim::ChronicleKind::Extinction:
            return ui::RecordKind::Extinction;
        case sim::ChronicleKind::Note:
            // E8 marriage notes 201–209 also reserve 207 for tonsure.
            if (entry.param >= 201 && entry.param <= sim::kChronicleBetrothalPartyDied &&
                entry.param != 207) {
                return ui::RecordKind::Marriage;
            }
            break;
    }
    return ui::RecordKind::Note;
}

std::string branch_name(const loc::Localizer& loc,
                        const sim::World& world,
                        sim::BranchId branch,
                        const core::StringInterner* names) {
    if (!world.exists(branch)) {
        return {};
    }
    if (names != nullptr) {
        const auto name = sim::candidate_name(*names, world.branches().name[branch.index()]);
        if (!name.empty()) {
            return std::string(name);
        }
    }
    return loc.format("house.council.branch", {Arg("id", branch.value())});
}

void append_standing_terms(const loc::Localizer& loc,
                           ui::Explanation& tip,
                           const std::vector<ui::HouseStandingChange>& history,
                           Unit unit) {
    for (const auto& change : history) {
        tip.terms.emplace_back(
            change.reason,
            format_breakdown_value(
                loc, unit, unit == Unit::Score ? change.delta.round_int() : change.delta.raw(), true),
            change.date,
            std::vector<ui::Explanation>{});
    }
}

void append_line(std::string& lines, const std::string& text) {
    if (!lines.empty()) {
        lines += '\n';
    }
    lines += text;
}

void describe_succession(const loc::Localizer& loc,
                         const sim::World& world,
                         sim::DynastyId dynasty,
                         const sim::SuccessionRules& rules,
                         const core::StringInterner* names,
                         const content::ScenarioDefinition* campaign,
                         const ui::SuccessionView& result,
                         ui::HouseCouncilSnapshot& out) {
    auto& tip = out.succession_tip;
    tip.label = out.law;
    tip.note = out.law_note;
    if (out.extinct) {
        out.orders_blocked = loc.format("house.council.end_orders");
        return;
    }
    if (result.dispute.open) {
        const auto& dispute = result.dispute;
        out.orders_blocked = loc.format(sim::succession_denial_key(sim::SuccessionDenial::DisputeOpen));
        out.succession_title = loc.format("house.council.deadline", {Arg("date", dispute.resolve_by)});
        out.succession_detail =
            loc.format("house.council.unity_month",
                       {Arg("delta", format_decimal(loc, dispute.unity_per_month, 0, true))});
        tip.label = out.status;
        tip.note = dispute.reason;
        for (const auto& member : dispute.claimants) {
            const auto name =
                member.alive ? member.name : loc.format("house.council.deceased", {Arg("name", member.name)});
            const auto score = format_decimal(loc, member.score, 0);
            append_line(out.succession_detail,
                        loc.format("house.council.claimant", {Arg("name", name), Arg("score", score)}));
            auto row = member.explanation;
            row.label = name;
            tip.terms.push_back(std::move(row));
        }
        return;
    }
    if (world.family_regency(dynasty)) {
        const auto regency = regency_view(loc, world, rules, dynasty, nullptr, names, campaign);
        out.orders_blocked = loc.format(sim::succession_denial_key(sim::SuccessionDenial::RegencyActive));
        out.succession_title =
            loc.format("house.council.ward", {Arg("name", regency.ward.name), Arg("age", regency.ward.age)});
        out.succession_detail =
            loc.format("house.council.regent",
                       {Arg("name", regency.regent.id.valid() ? regency.regent.name : regency.kind_label),
                        Arg("date", regency.ends)});
        if (regency.loyalty) {
            append_line(
                out.succession_detail,
                loc.format(
                    "house.council.loyalty",
                    {Arg("value", format_breakdown_value(loc, Unit::Points, regency.loyalty->raw(), true))}));
        }
        tip = regency.risk;
        append_line(out.succession_detail, loc.format("house.council.risk", {Arg("value", tip.value)}));
        return;
    }
    if (!out.head.valid()) {
        out.orders_blocked = loc.format(sim::succession_denial_key(sim::SuccessionDenial::NoActingHead));
    } else if (world.game().setup.player != dynasty) {
        out.orders_blocked = loc.format("house.council.other_house");
    }
    if (out.heir.valid() && result.law == ui::SuccessionLaw::Appointment &&
        out.heir == result.designated_heir) {
        out.succession_title = loc.format("house.council.appointed", {Arg("name", out.first_heir)});
    }
    if (result.dispute.projected) {
        tip.note = result.dispute.reason;
        append_line(out.succession_detail, result.dispute.reason);
    }
    for (const auto& candidate : result.order) {
        ui::Explanation entry{candidate.name, std::to_string(candidate.rank), candidate.reason, {}};
        if (result.law == ui::SuccessionLaw::FamilyCouncil) {
            entry.terms = candidate.council.terms;
        }
        tip.terms.push_back(std::move(entry));
        if (candidate.character != out.heir) {
            append_line(out.succession_detail,
                        loc.format("house.council.line",
                                   {Arg("name", candidate.name), Arg("reason", candidate.reason)}));
        }
    }
    append_line(out.succession_detail, out.law_note);
}

void project_standing(const loc::Localizer& loc,
                      ui::HouseCouncilSnapshot& out,
                      const ui::HouseStanding& standing,
                      const sim::MarriageRules& marriage) {
    out.honor_value = format_decimal(loc, standing.honor, 0);
    out.honor_rank = standing.honor_rank;
    out.honor_tip.label = loc.format("house.council.honor");
    out.honor_tip.value = out.honor_value;
    out.honor_tip.note = loc.format("house.council.honor.rank", {Arg("rank", standing.honor_rank)});
    const auto rank = static_cast<std::size_t>(sim::honor_rank(marriage, standing.honor));
    const auto threshold = [&](std::size_t index, std::string_view key) {
        const auto honor = marriage.ranks.min_honor[index];
        const auto label = loc.format(honor_rank_key(marriage, honor));
        out.honor_tip.terms.emplace_back(loc.format(key, {Arg("rank", label)}),
                                         format_decimal(loc, honor, 0),
                                         std::string{},
                                         std::vector<ui::Explanation>{});
    };
    if (rank > 0) {
        threshold(rank - 1, "house.council.honor.previous");
    }
    if (rank + 1 < marriage.ranks.min_honor.size()) {
        threshold(rank + 1, "house.council.honor.next");
    }
    append_standing_terms(loc, out.honor_tip, standing.honor_changes, Unit::Score);

    out.unity_percent = standing.unity.round_int();
    out.unity_value =
        loc.format("ui.fmt.percent",
                   {Arg("value", format_breakdown_value(loc, Unit::Points, standing.unity.raw(), false))});
    out.unity_tip.label = loc.format("house.council.unity");
    out.unity_tip.value = out.unity_value;
    append_standing_terms(loc, out.unity_tip, standing.unity_changes, Unit::Points);
}

}  // namespace

ui::HouseCouncilSnapshot house_council_snapshot(const loc::Localizer& loc,
                                                const sim::World& world,
                                                sim::DynastyId dynasty,
                                                const sim::SuccessionRules& succession,
                                                const sim::MarriageRules* marriage,
                                                const core::StringInterner* names,
                                                const content::ScenarioDefinition* campaign) {
    ui::HouseCouncilSnapshot out;
    if (!world.dynasty_mode() || !world.exists(dynasty)) {
        out.status = loc.format("house.council.no_data");
        out.orders_blocked = out.status;
        return out;
    }

    const auto& houses = world.dynasties();
    if (campaign != nullptr) {
        out.house = campaign_house_name(*campaign, world, dynasty, loc);
    }
    if (out.house.empty()) {
        const auto name =
            names == nullptr ? std::string_view{} : sim::candidate_name(*names, houses.name[dynasty.index()]);
        out.house = name.empty() ? house_display_name(loc, world, dynasty) : std::string(name);
    }
    SuccessionSelection selection{};
    selection.marriage = marriage;
    selection.names = names;
    selection.campaign = campaign;
    const auto result = succession_view(loc, world, succession, dynasty, selection);
    out.extinct = result.extinct;
    out.law = result.law_label;
    out.law_note = result.law_note;
    const auto head = houses.head[dynasty.index()];
    if (world.is_alive(head)) {
        out.head = family_id(world, head);
    }
    if (out.extinct) {
        out.status = loc.format("house.council.extinct");
    } else if (result.dispute.open) {
        out.status = loc.format("house.council.dispute");
    } else if (world.family_regency(dynasty) != nullptr) {
        out.status = loc.format("house.council.regency");
    } else if (!out.head.valid()) {
        out.status = loc.format("house.council.vacant");
    }
    if (!out.extinct && !result.dispute.open && result.winner.valid()) {
        const auto winner = std::ranges::find(result.order, result.winner, &ui::HeirView::character);
        if (winner != result.order.end()) {
            out.heir = winner->character;
            out.first_heir = winner->name;
            const auto next = std::ranges::find_if(
                result.order, [&](const ui::HeirView& candidate) { return candidate.character != out.heir; });
            if (next != result.order.end()) {
                out.next_heir = next->name;
            }
        }
    }
    describe_succession(loc, world, dynasty, succession, names, campaign, result, out);
    static const auto defaults = sim::MarriageRules::defaults();
    project_standing(loc, out, result.standing, marriage != nullptr ? *marriage : defaults);

    const auto& people = world.characters();
    const auto members = world.members_of(dynasty);
    out.members.reserve(members.size());
    const auto add_member = [&](sim::CharacterId id) {
        const auto i = id.index();
        const auto branch = people.branch[i];
        out.members.push_back({family_id(world, id),
                               character_display_name(loc, world, id, names, campaign),
                               branch_name(loc, world, branch, names),
                               sim::age_years(people.birth_date[i], world.today()),
                               people.loyalty_head[i].round_int(),
                               people.ambition[i].round_int(),
                               world.exists(branch) ? std::optional{branch.value()} : std::nullopt});
    };
    if (out.head.valid()) {
        add_member(head);
    }
    for (const auto member : members) {
        if (member != head && world.is_alive(member)) {
            add_member(member);
        }
    }

    // The member index uses swap-removal and is not ordered by character ID.
    std::ranges::sort(out.members | std::views::drop(out.head.valid() ? 1 : 0), {}, &ui::CouncilMember::id);

    auto records = build_chronicle(loc, world, dynasty, {}, names, campaign);
    out.records.reserve(records.size());
    for (auto& row : records | std::views::reverse) {
        out.records.push_back({std::move(row.date),
                               std::move(row.text),
                               record_kind(row.entry),
                               world.today() - row.entry.date});
    }
    return out;
}

}  // namespace pat::game
