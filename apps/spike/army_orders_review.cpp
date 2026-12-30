#include "pat/game/world_view.hpp"
#include "pat/sim/army/commands.hpp"

#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <utility>

#include "army_windows.hpp"

namespace pat::spike {
namespace {

using Action = ui::ArmyRosterAction;
using Dispatch = ui::ArmyDispatchAction;

// Penpot's two infantry buttons are 500 and 1,000. Smaller regiments must not
// hide a legal detachment just because neither nominal size fits.
std::vector<std::uint32_t> portions(const game::ArmyContext& context, const sim::army::Army& unit) {
    const auto floor = sim::army::minimum_army_size(game::military_rules(context), unit.tag);
    const auto cap = std::min<std::uint64_t>(unit.comp[0], unit.size() - std::min(unit.size(), floor));
    std::vector<std::uint32_t> result;
    for (const std::uint32_t button : {500U, 1000U}) {
        // Keep one specific denial from check_split when no amount fits the two halves.
        const auto size = cap < floor ? floor : std::clamp<std::uint64_t>(button, floor, cap);
        if (result.empty() || size != result.back())
            result.push_back(static_cast<std::uint32_t>(size));
    }
    return result;
}

ui::ArmyOrderReceipt receipt(const game::ArmyContext& ctx, sim::army::ArmyId regiment) {
    const auto& strings = ctx.loc;
    ui::ArmyOrderReceipt result;
    result.subtitle = game::format_date(strings, ctx.world.today());
    result.primary_title = strings.format("ui.army.order.regiment", {loc::Arg("id", regiment)});
    const auto unit = game::build_army_view(ctx, regiment);
    if (unit) {
        result.primary = strings.format("ui.army.order.troops", {loc::Arg("n", unit->row.strength)});
        result.secondary = unit->row.location;
        result.explanation = unit->row.orders;
    } else {
        result.primary = strings.format("ui.regiment.disbanded");
    }
    return result;
}
}  // namespace

bool ArmyWindows::reviewing() const {
    return page_ == Page::Orders || page_ == Page::Muster || page_ == Page::Siege || page_ == Page::Front;
}

void ArmyWindows::start_review(Page next) {
    page_ = next;
    review_.start(shown_);
}

void ArmyWindows::prompt() {
    if (!shown_)
        return;
    auto ctx = hooks_.context(*shown_);
    auto notice = game::build_army_roster(ctx, ui::ArmyRosterPage::List, regiment_);
    if (!notice) {
        leave();
        return;
    }
    notice->actions = {};
    for (auto& row : notice->entries)
        row.link = {};
    notice->status = ctx.loc.format("house.council.pause_waiting");
    roster_->show(*notice);
}

game::ArmySelection ArmyWindows::selection() const {
    return {destination_.valid() ? std::span<const sim::ProvinceId>{&destination_, 1}
                                 : std::span<const sim::ProvinceId>{},
            portions_,
            revision_};
}

void ArmyWindows::paint_review() {
    if (!reviewing() || review_.busy())
        return;
    const auto quote = review_.selection_world();
    if (!quote) {
        if (!quoted_) {
            prompt();
            return;
        }
        // An expired runner quote or rejected command revokes every rendered choice.
        // Never repeat the submission automatically.
        if (submitted_)
            orders_->reject(*submitted_, hooks_.context(*shown_).loc.format("ui.regiment.failed"));
        if (auto latest = hooks_.latest())
            shown_ = std::move(latest);
        list("house.council.changed");
        return;
    }
    if (quote == quoted_)
        return;
    roster_->close();
    quoted_ = quote;
    ++revision_;
    const auto ctx = hooks_.context(*quoted_);
    if (page_ == Page::Muster) {
        paint_muster(muster_request_);
        return;
    }
    if (page_ == Page::Orders) {
        if (const auto* unit = game::own_army(ctx, regiment_)) {
            portions_ = portions(ctx, *unit);
            if (const auto detail = game::build_army_view(ctx, regiment_, selection())) {
                if (destination_.valid())
                    orders_->show_destination(detail->panel);
                else
                    orders_->show(detail->panel);
                return;
            }
        }
    } else if (page_ == Page::Siege) {
        if (const auto siege = game::build_siege_view(ctx, target_)) {
            dispatch_->show(*siege);
            return;
        }
    } else if (page_ == Page::Front) {
        if (const auto front = game::build_front_view(ctx)) {
            ui::ArmyFrontSelection selected;
            if (const auto* unit = game::own_army(ctx, regiment_)) {
                if (const auto view = game::build_army_view(ctx, regiment_)) {
                    selected = {regiment_,
                                view->row.title,
                                unit->pos_kind == sim::army::PosKind::OnFront,
                                view->front_denial,
                                revision_};
                }
            }
            dispatch_->show(*front, selected);
            return;
        }
    }
    list("house.council.changed");
}

void ArmyWindows::paint_muster(ui::ArmyMusterRequest request) {
    if (page_ != Page::Muster || !quoted_ || review_.busy())
        return;
    const auto ctx = hooks_.context(*quoted_);
    if (const auto terms = game::build_army_muster_view(ctx, request, ++revision_)) {
        muster_request_ = request;
        muster_->show(*terms);
    } else {
        list("house.council.changed");
    }
}

void ArmyWindows::submit_muster(const ui::ArmyMusterView& view) {
    if (page_ != Page::Muster || !quoted_ || review_.busy())
        return;
    if (view.revision != revision_ || view.request != muster_request_) {
        list("house.council.changed");
        return;
    }
    confirm(game::army_muster_command(hooks_.context(*quoted_), view));
}

void ArmyWindows::submit_order(const ui::ArmyOrderRequest& request) {
    if (page_ != Page::Orders || !quoted_ || review_.busy())
        return;
    submitted_ = request;
    confirm(game::army_order(hooks_.context(*quoted_), regiment_, selection(), request));
}

void ArmyWindows::dispatch(ui::ArmyDispatchRequest request) {
    if (!shown_ || review_.busy())
        return;
    if (request.action == Dispatch::Close) {
        leave();
        return;
    }
    if (request.action == Dispatch::Back) {
        list();
        return;
    }
    if (request.action == Dispatch::FollowBulletin && page_ == Page::Bulletin && current_) {
        const auto action = game::army_notice_follow(hooks_.context(*shown_), *current_);
        const auto province = current_->province;
        current_.reset();
        if (action.action == Action::Map)
            show_map(0, province);
        else
            navigate(action);
        return;
    }
    if (!quoted_) {
        list("house.council.changed");
        return;
    }
    const auto ctx = hooks_.context(*quoted_);
    if (page_ == Page::Siege && request.action == Dispatch::Assault && request.target == target_) {
        confirm(game::army_assault_order(ctx, target_));
        return;
    }
    if (page_ == Page::Front &&
        (request.action == Dispatch::SendToFront || request.action == Dispatch::RecallFromFront) &&
        request.target == sim::army::kNorthFront && request.revision == revision_ &&
        request.regiment == regiment_) {
        confirm(game::army_front_order(ctx, regiment_, request.action == Dispatch::RecallFromFront));
        return;
    }
    list("house.council.changed");
}

void ArmyWindows::confirm(std::optional<sim::Command> command) {
    if (!command) {
        list("house.council.changed");
        return;
    }
    if (!review_.confirm_selection(std::move(*command))) {
        // A click can arrive before the first quoted frame is acknowledged. Keep
        // that review open and release the sheet's pending request for a new click.
        if (page_ == Page::Orders && submitted_ && quoted_ && review_.selection_world() == quoted_ &&
            !review_.busy()) {
            orders_->reject(*submitted_, hooks_.context(*quoted_).loc.format("ui.regiment.failed"));
            submitted_.reset();
            return;
        }
        list("house.council.changed");
    }
}

void ArmyWindows::finished(bool accepted) {
    if (!reviewing())
        return;
    auto snapshot = hooks_.latest();
    if (!snapshot) {
        reset();
        hooks_.leave(true);
        return;
    }
    shown_ = std::move(snapshot);
    if (!accepted) {
        list("ui.regiment.failed");
        return;
    }
    quoted_.reset();
    if (page_ == Page::Orders && submitted_) {
        const auto answer = receipt(hooks_.context(*shown_), regiment_);
        if (orders_->accept(*submitted_, answer) && orders_->document()->IsVisible()) {
            page_ = Page::Receipt;
            return;
        }
    }
    list("ui.regiment.accepted");
}

}  // namespace pat::spike
