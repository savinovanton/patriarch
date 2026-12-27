#include "crisis_windows.hpp"

#include "pat/game/crisis_throne.hpp"
#include "pat/sim/events/dispatch.hpp"

#include <utility>

namespace pat::spike {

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
    auto result = std::unique_ptr<CrisisWindows>(new CrisisWindows(std::move(hooks)));
    auto* self = result.get();
    self->throne_ = std::move(throne).value();
    self->realm_ = std::move(realm).value();
    self->bulletin_ = std::move(bulletin).value();
    const auto close = [self] { self->leave(Exit::RestoreSpeed); };
    const auto send = [self](const ui::CrisisRequest& request) { return self->send(request); };
    self->throne_->set_close_handler(close);
    self->throne_->set_realm_handler([self] { self->change_page(Page::Realm); });
    self->throne_->set_action_handler(send);
    self->realm_->set_close_handler(close);
    self->realm_->set_throne_handler([self] { self->change_page(Page::Throne); });
    self->bulletin_->set_close_handler([self] {
        self->dismissed_ = self->through_;
        self->leave(Exit::StayPaused);
    });
    self->bulletin_->set_resume_handler(send);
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
    if (visible() || page == Page::Closed || !snapshot ||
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
    page_ = destination;
    refresh();
    if (destination == Page::Throne)
        throne_->show(true);
    else if (destination == Page::Realm)
        realm_->show(true);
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
    if (pending_ || !shown_ || hooks_.latest() != shown_)
        return false;
    if (page_ == Page::Bulletin &&
        (request.action != ui::CrisisAction::Acknowledge || request.sequence != through_))
        return false;
    const auto order = game::crisis_order(hooks_.context(*shown_), request);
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
    else if (page_ == Page::Bulletin)
        bulletin_->resume_rejected();
}

void CrisisWindows::hide() {
    throne_->show(false);
    realm_->show(false);
    bulletin_->show(false);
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
