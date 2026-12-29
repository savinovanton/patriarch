#include "crisis_windows.hpp"

#include "pat/game/court_gift.hpp"
#include "pat/game/court_view.hpp"
#include "pat/game/crisis_plots.hpp"
#include "pat/game/crisis_throne.hpp"
#include "pat/game/servants_view.hpp"
#include "pat/sim/events/dispatch.hpp"

#include <utility>

namespace pat::spike {
namespace {
game::CourtContext court_context(const game::CrisisContext& context) {
    return {context.loc, context.world, context.viewer, context.rules, context.names};
}
}  // namespace

CrisisWindows::CrisisWindows(Hooks hooks) : hooks_(std::move(hooks)) {}

core::Result<std::unique_ptr<CrisisWindows>> CrisisWindows::create(engine::UiContext& ui,
                                                                   const std::filesystem::path& directory,
                                                                   const std::filesystem::path& icons,
                                                                   const loc::Localizer& loc,
                                                                   Hooks hooks) {
    using Result = core::Result<std::unique_ptr<CrisisWindows>>;
    auto throne = ui::ThroneWindow::create(ui, directory / "throne.rml", icons, loc);
    if (!throne)
        return Result::err(throne.error());
    auto realm = ui::RealmWindow::create(ui, directory / "realm.rml", icons, loc);
    if (!realm)
        return Result::err(realm.error());
    auto bulletin = ui::CrisisNoticeWindow::create(ui, directory / "crisis_notice.rml", icons, loc);
    if (!bulletin)
        return Result::err(bulletin.error());
    auto plots = ui::PlotsWindow::create(ui, directory / "plots.rml", icons, loc);
    if (!plots)
        return Result::err(plots.error());
    auto coup = ui::CoupWindow::create(ui, directory / "coup.rml", icons, loc);
    if (!coup)
        return Result::err(coup.error());
    auto court = ui::CourtWindow::create(ui, directory / "court.rml", icons, loc);
    if (!court)
        return Result::err(court.error());
    auto servants = ui::ServantsWindow::create(ui, directory / "servants.rml", icons, loc);
    if (!servants)
        return Result::err(servants.error());
    auto result = std::unique_ptr<CrisisWindows>(new CrisisWindows(std::move(hooks)));
    auto* self = result.get();
    self->throne_ = std::move(throne).value();
    self->realm_ = std::move(realm).value();
    self->bulletin_ = std::move(bulletin).value();
    self->plots_ = std::move(plots).value();
    self->coup_ = std::move(coup).value();
    self->court_ = std::move(court).value();
    self->servants_ = std::move(servants).value();
    const auto close = [self] { self->leave(Exit::RestoreSpeed); };
    const auto send = [self](const ui::CrisisRequest& request) { return self->send(request); };
    const auto to_plots = [self] { self->change_page(Page::Plots); };
    const auto to_throne = [self] { self->change_page(Page::Throne); };
    const auto to_realm = [self] { self->change_page(Page::Realm); };
    const auto review_coup = [self](std::uint32_t id) {
        if (id && self->shown_ && !self->pending_) {
            self->plot_ = id;
            self->change_page(Page::Coup);
        }
    };
    self->throne_->set_close_handler(close);
    self->throne_->set_plots_handler(to_plots);
    self->throne_->set_realm_handler(to_realm);
    self->throne_->set_action_handler(send);
    self->realm_->set_close_handler(close);
    self->realm_->set_throne_handler(to_throne);
    self->realm_->set_plots_handler(to_plots);
    self->realm_->set_coup_handler(review_coup);
    self->plots_->set_close_handler(close);
    self->plots_->set_throne_handler(to_throne);
    self->plots_->set_realm_handler(to_realm);
    self->plots_->set_coup_handler(review_coup);
    self->plots_->set_action_handler(send);
    self->plots_->set_quote_handler(
        [self](std::uint32_t id, ui::FamilyId character, std::uint8_t kind, std::int16_t points) {
            if (self->page_ != Page::Plots || !self->shown_ || self->pending_ ||
                self->shown_ != self->hooks_.latest())
                return ui::CrisisControl{};
            return game::quote_plot_contribution(
                self->hooks_.context(*self->shown_), id, character, kind, points);
        });
    self->coup_->set_close_handler(close);
    self->coup_->set_plots_handler(to_plots);
    self->coup_->set_throne_handler(to_throne);
    self->coup_->set_action_handler(send);
    if (self->hooks_.journal)
        self->coup_->set_journal_handler([self] {
            self->leave(Exit::StayPaused);
            self->hooks_.journal();
        });
    if (self->hooks_.advance)
        self->coup_->set_advance_handler([self] {
            return self->page_ == Page::Coup && self->shown_ && !self->pending_ &&
                   self->shown_ == self->hooks_.latest() && self->hooks_.advance();
        });
    self->bulletin_->set_close_handler([self] {
        self->dismissed_ = self->through_;
        self->leave(Exit::StayPaused);
    });
    self->bulletin_->set_resume_handler(send);
    self->court_->set_close_handler(close);
    self->court_->set_servants_handler([self] { self->change_page(Page::Servants); });
    self->servants_->set_close_handler(close);
    self->servants_->set_court_handler([self] { self->change_page(Page::Court); });
    const auto staff = [self]() { return court_context(self->hooks_.context(*self->shown_)); };
    self->servants_->set_hire_handlers(
        [self, staff](std::uint8_t role, std::uint8_t index) {
            return self->current(Page::Servants) ? game::build_hire_view(staff(), role, index)
                                                 : ui::HireView{};
        },
        [self, staff](const ui::HireView& terms) {
            return self->current(Page::Servants) && self->servants_->visible() &&
                   self->queue_order(game::servant_hire_order(staff(), terms));
        });
    self->servants_->set_fire_handlers(
        [self, staff](std::uint32_t id) {
            return self->current(Page::Servants) ? game::build_fire_view(staff(), id) : ui::FireView{};
        },
        [self, staff](const ui::FireView& terms) {
            return self->current(Page::Servants) && self->servants_->visible() &&
                   self->queue_order(game::servant_fire_order(staff(), terms));
        });
    self->court_->set_throne_handler(to_throne);
    self->court_->set_realm_handler(to_realm);
    self->court_->set_plots_handler(to_plots);
    self->court_->set_quote_handler(
        [self](const ui::CourtSelection& selection) -> std::optional<ui::OfficeView> {
            if (!self->current(Page::Court))
                return std::nullopt;
            return game::build_office_view(court_context(self->hooks_.context(*self->shown_)), selection);
        });
    self->court_->set_gift_quote_handler([self](std::size_t selected) {
        if (!self->current(Page::Court))
            return ui::GiftSnapshot{};
        return game::court_gift_snapshot(court_context(self->hooks_.context(*self->shown_)), selected);
    });
    self->court_->set_action_handler([self](const ui::CourtRequest& request) { return self->send(request); });
    return Result::ok(std::move(result));
}

bool CrisisWindows::attention_needed(const Snapshot& snapshot, bool force) {
    if (!snapshot || visible() || (!force && checked_.lock() == snapshot))
        return false;
    checked_ = snapshot;
    if (!sim::events::autopause_pending(*snapshot))
        return false;
    const auto view = game::build_crisis_bulletin(hooks_.context(*snapshot));
    return !view.rows.empty() && (force || dismissed_ != view.through);
}

bool CrisisWindows::open(Page page, const Snapshot& snapshot) {
    if (visible() || page == Page::Closed || page == Page::Coup || !snapshot ||
        !game::crisis_player_active(hooks_.context(*snapshot)))
        return false;
    shown_ = snapshot;
    change_page(page);
    return visible();
}

void CrisisWindows::change_page(Page destination) {
    if (pending_ || !shown_)
        return;
    if (page_ == Page::Throne)
        throne_->show(false);
    if (page_ == Page::Realm)
        realm_->show(false);
    if (page_ == Page::Plots)
        plots_->show(false);
    if (page_ == Page::Coup)
        coup_->show(false);
    if (page_ == Page::Court)
        court_->show(false);
    if (page_ == Page::Servants)
        servants_->show(false);
    page_ = destination;
    refresh();
    if (destination == Page::Throne)
        throne_->show(true);
    else if (destination == Page::Realm)
        realm_->show(true);
    else if (destination == Page::Plots)
        plots_->show(true);
    else if (destination == Page::Coup)
        coup_->show(true);
    else if (destination == Page::Court)
        court_->show(true);
    else if (destination == Page::Servants)
        servants_->show(true);
    else if (destination == Page::Bulletin) {
        bulletin_->show(true);
        if (!bulletin_->visible())
            hide();
    }
}

void CrisisWindows::refresh() {
    const auto context = hooks_.context(*shown_);
    switch (page_) {
        case Page::Throne:
            throne_->update(game::build_throne_view(context));
            break;
        case Page::Realm:
            realm_->update(game::build_realm_state_view(context));
            break;
        case Page::Plots:
            plots_->update(game::build_plot_list_view(context));
            break;
        case Page::Coup:
            coup_->update(game::build_coup_view(context, plot_));
            break;
        case Page::Court:
            court_->update(game::build_court_view(court_context(context)));
            break;
        case Page::Servants:
            servants_->update(game::build_servants_view(court_context(context)));
            break;
        case Page::Bulletin: {
            auto notice = game::build_crisis_bulletin(context);
            through_ = notice.through;
            bulletin_->update(std::move(notice), game::build_realm_state_view(context));
            break;
        }
        case Page::Closed:
            break;
    }
}

void CrisisWindows::publish(const Snapshot& snapshot) {
    if (pending_ || !visible() || !snapshot || snapshot == shown_)
        return;
    shown_ = snapshot;
    refresh();
    if (page_ == Page::Bulletin && !bulletin_->visible())
        leave(Exit::StayPaused);
}

bool CrisisWindows::send(const ui::CrisisRequest& request) {
    if (!current(page_) || page_ == Page::Court || page_ == Page::Servants || page_ == Page::Closed ||
        page_ == Page::Realm)
        return false;
    if (page_ == Page::Bulletin &&
        (request.action != ui::CrisisAction::Acknowledge || request.sequence != through_))
        return false;
    if (request.action == ui::CrisisAction::ExecuteCoup) {
        if (page_ != Page::Coup || request.plot != plot_ || !plot_)
            return false;
    } else if (page_ == Page::Coup) {
        return false;
    }
    const auto order = game::crisis_order(hooks_.context(*shown_), request);
    return queue_order(order);
}

bool CrisisWindows::current(Page page) const {
    return page_ == page && page != Page::Closed && !pending_ && shown_ && hooks_.latest() == shown_;
}

bool CrisisWindows::send(const ui::CourtRequest& request) {
    if (!current(Page::Court) || !court_->visible())
        return false;
    const auto context = court_context(hooks_.context(*shown_));
    std::optional<sim::Command> order;
    switch (request.action) {
        case ui::CourtAction::Petition:
            order = game::court_petition_order(context, request.selection);
            break;
        case ui::CourtAction::Withdraw:
            order = game::court_withdrawal_order(context, request.petition);
            break;
        case ui::CourtAction::Gift:
            order = game::court_gift_order(context, request.rubles);
            break;
    }
    return queue_order(order);
}

bool CrisisWindows::queue_order(const std::optional<sim::Command>& order) {
    if (!current(page_))
        return false;
    if (!order)
        return false;
    pending_ = hooks_.submit(*order, [this, generation = generation_](const sim::RunnerDecision& result) {
        if (generation == generation_ && pending_)
            completed(result);
    });
    return pending_;
}

void CrisisWindows::completed(const sim::RunnerDecision& result) {
    pending_ = false;
    const bool accepted = result.world && result.outcome == sim::Rejection::None;
    if (page_ == Page::Bulletin && accepted) {
        // Only the reviewed prefix was read. A new alert on the same boundary keeps time stopped.
        dismissed_.reset();
        leave(sim::events::autopause_pending(*result.world) ? Exit::StayPaused : Exit::Continue);
        return;
    }
    publish(result.world);
    if (page_ == Page::Throne)
        throne_->action_finished(accepted);
    else if (page_ == Page::Plots)
        plots_->action_finished(accepted);
    else if (page_ == Page::Coup)
        coup_->action_finished(accepted);
    else if (page_ == Page::Court)
        court_->action_finished(accepted);
    else if (page_ == Page::Servants)
        servants_->action_finished(accepted);
    else if (page_ == Page::Bulletin)
        bulletin_->resume_rejected();
}

const ui::Explanation* CrisisWindows::tooltip(std::string_view key) const {
    if (page_ == Page::Court && court_)
        return court_->tooltip(key);
    if (page_ == Page::Plots && plots_)
        return plots_->tooltip(key);
    return nullptr;
}

void CrisisWindows::hide() {
    throne_->show(false);
    realm_->show(false);
    bulletin_->show(false);
    plots_->show(false);
    coup_->show(false);
    court_->show(false);
    servants_->show(false);
    plot_ = 0;
    shown_.reset();
    page_ = Page::Closed;
}

void CrisisWindows::leave(Exit outcome) {
    hide();
    hooks_.leave(outcome);
}

void CrisisWindows::reset() {
    ++generation_;
    hide();
    checked_.reset();
    dismissed_.reset();
    through_ = 0;
    pending_ = false;
}

}  // namespace pat::spike
