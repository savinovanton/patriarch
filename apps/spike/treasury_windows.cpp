#include "treasury_windows.hpp"

#include <optional>
#include <utility>

namespace pat::spike {
namespace {
using Page = ui::TreasuryPage;
using Action = ui::TreasuryAction;

bool is_price(Page page) {
    return page == Page::TaxPrice || page == Page::BuildPrice || page == Page::CancelPrice;
}

void add_notice(ui::TreasuryView& view, std::string text) {
    if (!view.notice.empty())
        text += "\n" + view.notice;
    view.notice = std::move(text);
}
}  // namespace

TreasuryWindows::TreasuryWindows(const loc::Localizer& strings,
                                 Hooks hooks,
                                 std::unique_ptr<ui::TreasuryWindow> window)
    : strings_(strings), hooks_(std::move(hooks)), window_(std::move(window)),
      review_(
          hooks_.latest,
          hooks_.checkpoint,
          hooks_.submit,
          [this](const sim::World& world) -> std::optional<sim::Command> {
              auto quote = hooks_.preview(world, view_.selection);
              view_ = std::move(quote.view);
              if (!review_.selection_world())
                  return std::nullopt;
              return std::move(quote.command);
          },
          [this] { paint_quote(); },
          [this](bool ok) { finished(ok); }) {
    window_->set_handler([this](ui::TreasuryLink link) { navigate(link); });
}

core::Result<std::unique_ptr<TreasuryWindows>> TreasuryWindows::create(engine::UiContext& ui,
                                                                       const std::filesystem::path& directory,
                                                                       const loc::Localizer& strings,
                                                                       Hooks hooks) {
    using Result = core::Result<std::unique_ptr<TreasuryWindows>>;
    if (!hooks.latest || !hooks.preview || !hooks.checkpoint || !hooks.submit || !hooks.leave)
        return Result::err({1, "incomplete treasury window hooks"});
    auto window =
        ui::TreasuryWindow::create(ui, directory / "treasury.rml", PATRIARCH_SPIKE_ICONS_DIR, strings);
    if (!window)
        return Result::err(window.error());
    return Result::ok(std::unique_ptr<TreasuryWindows>(
        new TreasuryWindows(strings, std::move(hooks), std::move(window).value())));
}

bool TreasuryWindows::open(const Snapshot& snapshot, ui::TreasurySelection selection) {
    if (!snapshot || shown_)
        return false;
    present(snapshot, selection);
    return visible();
}

bool TreasuryWindows::visible() const {
    return static_cast<bool>(shown_);
}

bool TreasuryWindows::reviewing() const {
    return visible() && is_price(view_.selection.page);
}

void TreasuryWindows::present(const Snapshot& world,
                              ui::TreasurySelection selection,
                              std::string_view receipt) {
    if (!world) {
        leave();
        return;
    }
    review_.reset();
    shown_ = world;
    if (is_price(selection.page)) {
        view_.selection = selection;
        review_.start(world);
        return;
    }
    view_ = hooks_.preview(*world, selection).view;
    if (!receipt.empty())
        add_notice(view_, strings_.format(receipt));
    window_->update(view_);
    window_->show(true);
}

void TreasuryWindows::paint_quote() {
    auto shown = view_;
    auto message = review_.message();
    if (review_.busy()) {
        message = "ui.treasury.order.sending";
    } else if (message == "house.council.not_sent") {
        message = "ui.treasury.order.not_sent";
    } else if (message.empty() && !review_.selection_world()) {
        message = "ui.treasury.order.projection_unavailable";
    }
    if (!message.empty())
        add_notice(shown, strings_.format(message));
    // Present one full frame with the quoted price before accepting a click.
    if (!review_.ready()) {
        for (auto& action : shown.actions) {
            if (action.link.action == Action::Confirm)
                action.link = {};
        }
    }
    window_->update(shown, review_.busy());
    window_->show(true);
}

void TreasuryWindows::navigate(ui::TreasuryLink link) {
    if (!visible() || review_.busy())
        return;
    switch (link.action) {
        case Action::Close:
            leave();
            break;
        case Action::Navigate:
            present(hooks_.latest(), link.destination);
            break;
        case Action::Confirm:
            if (reviewing() && link.destination == view_.selection && review_.ready())
                review_.confirm();
            break;
        case Action::None:
            break;
    }
}

void TreasuryWindows::finished(bool accepted) {
    if (!accepted) {
        leave();
        return;
    }
    const auto choice = view_.selection;
    if (choice.page == Page::TaxPrice)
        present(hooks_.latest(), {Page::Policy}, "ui.treasury.order.applied_tax");
    else
        present(hooks_.latest(),
                {Page::Projects, choice.province},
                choice.page == Page::BuildPrice ? "ui.treasury.order.applied_build"
                                                : "ui.treasury.order.applied_cancel");
}

void TreasuryWindows::publish(const Snapshot& latest) {
    if (!visible() || review_.busy())
        return;
    if (reviewing())
        review_.update();
    else if (shown_ != latest)
        present(latest, view_.selection);
}

void TreasuryWindows::frame_presented() {
    if (reviewing())
        review_.frame_presented();
}

void TreasuryWindows::leave() {
    reset();
    hooks_.leave();
}

void TreasuryWindows::reset() {
    review_.reset();
    shown_.reset();
    window_->show(false);
    view_ = {};
}
}  // namespace pat::spike
