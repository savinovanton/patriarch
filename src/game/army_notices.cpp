#include "pat/game/army_notices.hpp"

#include "pat/game/army_reports.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/text.hpp"
#include "pat/sim/world.hpp"
#include "pat/ui/text.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

namespace pat::game {
namespace {
using namespace sim;
using namespace sim::army;
using Action = ui::ArmyRosterAction;
using loc::Arg;

std::string text(const ArmyContext& ctx, std::string_view key, std::initializer_list<Arg> args = {}) {
    return ctx.loc.format(std::string("ui.army.notice.") + std::string(key), args);
}

std::string regiment(const ArmyContext& ctx, ArmyId id) {
    return ctx.loc.format("ui.army.order.regiment", {Arg("id", id)});
}

void battles(const World& previous, const ArmyContext& ctx, std::vector<ArmyNotice>& out) {
    for (const auto& saved : ctx.world.army().battle_log) {
        if (saved.seq < previous.army().meta.next_report_seq || !visible_battle(ctx, saved))
            continue;
        const auto report = build_battle_report_view(ctx, saved.seq);
        if (!report)
            continue;
        ArmyNotice notice;
        notice.kind = ArmyNoticeKind::Battle;
        notice.province = saved.province;
        notice.follow = {Action::Report, saved.seq};
        auto& view = notice.bulletin;
        view.target = saved.seq;
        view.title = text(ctx,
                          saved.kind == BattleKind::Assault ? "assault_title" : "battle_title",
                          {Arg("place", report->province)});
        view.date = report->date;
        view.summary = text(ctx,
                            "battle_summary",
                            {Arg("kind", report->kind),
                             Arg("left", report->sides[0].owner),
                             Arg("right", report->sides[1].owner),
                             Arg("left_losses", report->sides[0].losses),
                             Arg("right_losses", report->sides[1].losses)});
        view.consequence =
            text(ctx, "battle_result", {Arg("winner", report->sides[report->winner_side].owner)});
        view.follow_label = text(ctx, "open_report");
        out.push_back(std::move(notice));
    }
}

void uprisings(const World& previous, const ArmyContext& ctx, std::vector<ArmyNotice>& out) {
    for (const auto& unit : ctx.world.army().armies) {
        if (unit.id < previous.army().meta.next_army_id || unit.owner_kind != OwnerKind::Rebels ||
            unit.tag != ArmyTag::Insurgents || !ctx.world.exists(unit.home) ||
            ctx.world.provinces().owner[unit.home.index()] != ctx.viewer ||
            !visible_military_province(ctx, unit.home) || !visible_army(ctx, unit.id))
            continue;
        ArmyNotice notice;
        notice.kind = ArmyNoticeKind::Uprising;
        notice.province = unit.home;
        notice.follow = {Action::Map, 0};
        auto& view = notice.bulletin;
        view.target = unit.id;
        view.title = text(ctx, "uprising_title", {Arg("place", army_province(ctx, unit.home))});
        view.date = format_date(ctx.loc, unit.raised_on);
        view.summary = text(ctx,
                            "uprising_summary",
                            {Arg("place", army_province(ctx, unit.home)),
                             Arg("strength", ui::format_number(ctx.loc, unit.size()))});
        view.consequence = text(ctx, "uprising_result");
        view.follow_label = text(ctx, "open_map");
        out.push_back(std::move(notice));
    }
}

void arrears(const World& previous, const ArmyContext& ctx, std::vector<ArmyNotice>& out) {
    for (const auto& unit : ctx.world.army().armies) {
        if (!unit.pay_arrears_months || !own_army(ctx, unit.id))
            continue;
        const auto* old = previous.find_army(unit.id);
        const auto before = old && army_belongs_to_viewer(ctx, *old) ? old->pay_arrears_months : 0;
        if (unit.pay_arrears_months <= before)
            continue;
        ArmyNotice notice;
        notice.kind = ArmyNoticeKind::Arrears;
        notice.province = unit.pos_kind == PosKind::OnFront ? ProvinceId{} : unit.province;
        notice.follow = {Action::Inspect, unit.id};
        auto& view = notice.bulletin;
        view.target = unit.id;
        view.title = text(ctx, "arrears_title");
        view.date = format_date(ctx.loc, ctx.world.today());
        view.summary = text(ctx,
                            "arrears_summary",
                            {Arg("regiment", regiment(ctx, unit.id)),
                             Arg("place",
                                 unit.pos_kind == PosKind::OnFront ? ctx.loc.format(kNorthFrontKey)
                                                                   : army_province(ctx, unit.province)),
                             Arg("before", before),
                             Arg("months", unit.pay_arrears_months)});
        view.consequence = unit.flags & kArmyUnreliable ? ctx.loc.format("army.denial.unreliable")
                                                        : text(ctx, "arrears_result");
        view.follow_label = text(ctx, "open_regiment");
        out.push_back(std::move(notice));
    }
}
}  // namespace

std::vector<ArmyNotice> army_notices(const World& previous, const ArmyContext& ctx) {
    const ArmyContext before{ctx.loc, previous, ctx.viewer, ctx.rules, ctx.names, ctx.province_name};
    if (!army_available(ctx) || !army_available(before) || ctx.world.today() < previous.today() ||
        ctx.world.army().meta.next_report_seq < previous.army().meta.next_report_seq ||
        ctx.world.army().meta.next_army_id < previous.army().meta.next_army_id)
        return {};
    std::vector<ArmyNotice> out;
    battles(previous, ctx, out);
    uprisings(previous, ctx, out);
    arrears(previous, ctx, out);
    return out;
}

ui::ArmyRosterRequest army_notice_follow(const ArmyContext& ctx, const ArmyNotice& notice) {
    if (!army_available(ctx))
        return {Action::List, 0};
    switch (notice.follow.action) {
        case Action::Report: {
            const auto& reports = ctx.world.army().battle_log;
            const auto found = std::ranges::find(reports, notice.follow.target, &BattleReport::seq);
            if (found != reports.end() && visible_battle(ctx, *found))
                return notice.follow;
            break;
        }
        case Action::Inspect:
            if (own_army(ctx, notice.follow.target))
                return notice.follow;
            break;
        case Action::Map:
            if (visible_military_province(ctx, notice.province))
                return notice.follow;
            break;
        default:
            break;
    }
    return {Action::List, 0};
}
}  // namespace pat::game
