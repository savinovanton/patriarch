#include "army_windows.hpp"

#include "pat/game/world_view.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <utility>

namespace pat::spike {
namespace {
using Action = ui::ArmyRosterAction;
using Dispatch = ui::ArmyDispatchAction;
using Mode = ui::ArmyMusterMode;
using Page = ArmyWindows::Page;
using Section = ui::ArmyRosterPage;
}  // namespace

ArmyWindows::ArmyWindows(Hooks hooks)
    : hooks_(std::move(hooks)),
      review_(
          hooks_.latest,
          hooks_.checkpoint,
          hooks_.submit,
          [](const sim::World&) -> std::optional<sim::Command> { return std::nullopt; },
          [this] { paint_review(); },
          [this](bool ok) { finished(ok); }) {}

core::Result<std::unique_ptr<ArmyWindows>> ArmyWindows::create(engine::UiContext& ui,
                                                               const std::filesystem::path& directory,
                                                               const loc::Localizer& strings,
                                                               Hooks hooks) {
    using Result = core::Result<std::unique_ptr<ArmyWindows>>;
    if (!hooks.latest || !hooks.context || !hooks.checkpoint || !hooks.submit || !hooks.leave)
        return Result::err({1, "incomplete military window hooks"});
    auto result = std::unique_ptr<ArmyWindows>(new ArmyWindows(std::move(hooks)));
    auto* self = result.get();
    auto roster = ui::ArmyRosterWindow::create(ui, directory / "army_roster.rml", strings);
    if (!roster)
        return Result::err(roster.error());
    self->roster_ = std::move(roster).value();
    auto orders = ui::ArmyWindow::create(ui, directory / "army_window.rml", strings, self->hooks_.art);
    if (!orders)
        return Result::err(orders.error());
    self->orders_ = std::move(orders).value();
    auto muster = ui::ArmyMusterWindow::create(ui, directory / "army_muster.rml", strings);
    if (!muster)
        return Result::err(muster.error());
    self->muster_ = std::move(muster).value();
    auto dispatch = ui::ArmyDispatchWindow::create(ui, directory / "army_dispatch.rml", strings);
    if (!dispatch)
        return Result::err(dispatch.error());
    self->dispatch_ = std::move(dispatch).value();
    auto map = ui::ArmyMapWindow::create(ui, directory / "army_map.rml", strings);
    if (!map)
        return Result::err(map.error());
    self->map_ = std::move(map).value();
    self->roster_->set_handler([self](ui::ArmyRosterRequest request) { self->navigate(request); });
    self->orders_->set_handlers([self](const ui::ArmyOrderRequest& request) { self->submit_order(request); },
                                [self](std::string report) {
                                    std::uint32_t id = 0;
                                    const auto* end = report.data() + report.size();
                                    const auto parsed = std::from_chars(report.data(), end, id);
                                    if (parsed.ec == std::errc{} && parsed.ptr == end)
                                        self->navigate({Action::Report, id});
                                });
    self->orders_->set_return_handler([self] {
        if (!self->review_.busy())
            self->navigate({Action::Inspect, self->regiment_});
    });
    self->orders_->set_destination_handler([self] { self->show_map(self->regiment_); });
    self->muster_->set_handlers(
        [self] {
            if (!self->review_.busy()) {
                if (self->muster_request_.mode == Mode::Commander)
                    self->navigate({Action::Inspect, self->regiment_});
                else
                    self->list();
            }
        },
        [self](ui::ArmyMusterRequest request) { self->paint_muster(request); },
        [self](const ui::ArmyMusterView& view) { self->submit_muster(view); });
    self->dispatch_->set_handler([self](ui::ArmyDispatchRequest request) { self->dispatch(request); });
    self->map_->set_handlers({[self] { self->leave_map(); },
                              [self] { self->list(); },
                              [self](std::uint32_t id) { self->pick(id); },
                              [self](std::uint32_t id) { self->navigate({Action::Siege, id}); },
                              [self](std::uint32_t id) { self->navigate({Action::Inspect, id}); }});
    return Result::ok(std::move(result));
}

bool ArmyWindows::open(const Snapshot& snapshot, bool urgent) {
    if (visible() || !snapshot || (urgent && !attention_needed()) ||
        !game::army_available(hooks_.context(*snapshot)))
        return false;
    shown_ = snapshot;
    urgent_ = urgent;
    if (urgent)
        show_bulletin();
    else
        list();
    return visible();
}

void ArmyWindows::hide() {
    review_.reset();
    quoted_.reset();
    submitted_.reset();
    explanation_.reset();
    roster_->close();
    orders_->close();
    muster_->close();
    dispatch_->close();
    map_->close();
    page_ = Page::Closed;
}

void ArmyWindows::reset() {
    hide();
    notices_.clear();
    current_.reset();
    shown_.reset();
    urgent_ = false;
    regiment_ = target_ = 0;
    destination_ = {};
}

void ArmyWindows::leave() {
    if (!visible() || review_.busy())
        return;
    if (attention_needed()) {
        urgent_ = true;
        show_bulletin();
        return;
    }
    const bool paused = urgent_;
    reset();
    hooks_.leave(paused);
}

void ArmyWindows::observe(const sim::World& previous, const sim::World& current) {
    if (!previous.army_enabled() || !current.army_enabled())
        return;
    auto changes = game::army_notices(previous, hooks_.context(current));
    notices_.insert(
        notices_.end(), std::make_move_iterator(changes.begin()), std::make_move_iterator(changes.end()));
}

void ArmyWindows::show_bulletin() {
    hide();
    current_ = std::move(notices_.front());
    notices_.pop_front();
    page_ = Page::Bulletin;
    dispatch_->show(current_->bulletin);
}

void ArmyWindows::list(std::string_view notice) {
    if (!shown_ || review_.busy())
        return;
    hide();
    auto ctx = hooks_.context(*shown_);
    auto roster = game::build_army_roster(ctx, Section::List, regiment_);
    if (!roster) {
        reset();
        hooks_.leave(true);
        return;
    }
    if (!notice.empty())
        roster->status = ctx.loc.format(notice);
    regiment_ = roster->selection;
    page_ = Page::Roster;
    roster_->show(*roster);
}

void ArmyWindows::navigate(ui::ArmyRosterRequest request) {
    if (!shown_ || review_.busy())
        return;
    if (request.action == Action::Close) {
        leave();
        return;
    }
    if (request.action == Action::None)
        return;
    if (request.action == Action::Map) {
        show_map(request.target);
        return;
    }
    hide();
    destination_ = {};
    switch (request.action) {
        case Action::List:
            if (request.target)
                regiment_ = request.target;
            list();
            return;
        case Action::Inspect:
            regiment_ = request.target;
            page_ = Page::Inspector;
            break;
        case Action::Reports:
            page_ = Page::Reports;
            break;
        case Action::Report:
            target_ = request.target;
            page_ = Page::Report;
            break;
        case Action::Orders:
            regiment_ = request.target;
            start_review(Page::Orders);
            return;
        case Action::Muster:
        case Action::Levy:
        case Action::Commander:
            muster_request_ = {};
            if (request.action == Action::Commander) {
                regiment_ = request.target;
                muster_request_.army = regiment_;
                muster_request_.mode = Mode::Commander;
            } else if (request.action == Action::Levy) {
                muster_request_.mode = Mode::Levy;
            }
            start_review(Page::Muster);
            return;
        case Action::Siege:
            target_ = request.target;
            start_review(Page::Siege);
            return;
        case Action::Front:
            regiment_ = request.target;
            start_review(Page::Front);
            return;
        default:
            return;
    }
    refresh();
}

void ArmyWindows::refresh() {
    const auto ctx = hooks_.context(*shown_);
    if (page_ == Page::Report) {
        if (const auto report = game::build_battle_report_view(ctx, target_)) {
            dispatch_->show(*report);
            return;
        }
    } else if (page_ == Page::Map) {
        const auto markers = game::build_map_markers_view(ctx, hooks_.provinces, hooks_.map_to_world);
        if (markers.available && (!regiment_ || game::own_army(ctx, regiment_))) {
            map_->show(markers);
            return;
        }
    } else if (page_ == Page::Bulletin || page_ == Page::Receipt) {
        return;
    } else {
        const auto section = page_ == Page::Reports     ? Section::Reports
                             : page_ == Page::Inspector ? Section::Inspector
                                                        : Section::List;
        if (const auto view = game::build_army_roster(ctx, section, regiment_)) {
            if (section == Section::List)
                regiment_ = view->selection;
            roster_->show(*view);
            return;
        }
    }
    list("house.council.changed");
}

void ArmyWindows::publish(const Snapshot& snapshot) {
    if (!visible() || review_.busy())
        return;
    if (!snapshot || !game::army_available(hooks_.context(*snapshot))) {
        reset();
        hooks_.leave(true);
        return;
    }
    const bool changed = shown_ != snapshot;
    shown_ = snapshot;
    if (reviewing())
        review_.update();
    else if (changed)
        refresh();
}

void ArmyWindows::frame_presented() {
    if (reviewing())
        review_.frame_presented();
}

void ArmyWindows::show_map(std::uint32_t army, sim::ProvinceId focus) {
    if (!shown_ || review_.busy())
        return;
    hide();
    regiment_ = army;
    destination_ = {};
    page_ = Page::Map;
    if (const auto* unit = game::own_army(hooks_.context(*shown_), army))
        focus = unit->province;
    refresh();
    if (map_active() && hooks_.focus && shown_->exists(focus))
        hooks_.focus(focus);
}

void ArmyWindows::leave_map() {
    if (map_active()) {
        if (regiment_)
            navigate({Action::Inspect, regiment_});
        else
            list();
    }
}

void ArmyWindows::project(const ui::ArmyMapWindow::Projection& projection) {
    if (map_active())
        map_->update(projection);
}

void ArmyWindows::pick(std::uint32_t map_id) {
    if (!map_active() || !map_id || map_id > hooks_.provinces)
        return;
    const auto ids = hooks_.map_to_world;
    if (!ids.empty() && map_id >= ids.size())
        return;
    const auto place = ids.empty() ? sim::ProvinceId(map_id - 1) : ids[map_id];
    if (!shown_->exists(place))
        return;
    if (regiment_) {
        hide();
        destination_ = place;
        start_review(Page::Orders);
        return;
    }
    const auto ctx = hooks_.context(*shown_);
    for (const auto& unit : shown_->army().armies) {
        if (unit.province == place && game::army_belongs_to_viewer(ctx, unit)) {
            navigate({Action::Inspect, unit.id});
            return;
        }
    }
    if (game::visible_military_province(ctx, place)) {
        if (const auto* siege = shown_->find_siege_at(place)) {
            navigate({Action::Siege, siege->id});
            return;
        }
        if (hooks_.focus)
            hooks_.focus(place);
    }
}

const ui::Explanation* ArmyWindows::tooltip(std::string_view key) const {
    if (map_active())
        explanation_ = map_->tooltip(key);
    else if (page_ == Page::Report || page_ == Page::Siege || page_ == Page::Front || page_ == Page::Bulletin)
        explanation_ = dispatch_->tooltip(key);
    else
        return visible() ? roster_->tooltip(key) : nullptr;
    return explanation_ ? &*explanation_ : nullptr;
}

}  // namespace pat::spike
