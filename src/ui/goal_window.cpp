#include "pat/ui/goal_window.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {

using loc::Arg;

constexpr std::uint8_t kPrimary = 0;
constexpr std::uint8_t kSecondary = 1;

struct TermRow {
    std::string label, value, note;
    bool nested = false;
};

struct CardRow {
    std::string id, slot, title, status, progress, width;
    bool primary = false;
    bool failed = false;
    bool done = false;
    std::vector<TermRow> terms;
};

struct ChoiceRow {
    std::string title, description;
    bool selected = false;
    bool enabled = false;
};

void add_breakdown(std::vector<TermRow>& rows, const Explanation& node, bool nested = false) {
    for (const auto& term : node.terms) {
        rows.push_back({term.label, term.value, term.note, nested});
        add_breakdown(rows, term, true);
    }
}

}  // namespace

struct GoalWindow::Impl {
    detail::ReviewSheet sheet;
    GoalView view;
    std::vector<CardRow> cards;
    std::vector<ChoiceRow> options;
    Change change;
    std::function<void()> closed;
    std::uint8_t slot = kPrimary;
    std::string selection;
    bool editing_secondary = false;
    bool can_change = false;
    bool can_confirm = false;
    std::string action_error;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<TermRow>()) {
            row.RegisterMember("label", &TermRow::label);
            row.RegisterMember("value", &TermRow::value);
            row.RegisterMember("note", &TermRow::note);
            row.RegisterMember("nested", &TermRow::nested);
        }
        ctor.RegisterArray<std::vector<TermRow>>();
        if (auto row = ctor.RegisterStruct<CardRow>()) {
            row.RegisterMember("id", &CardRow::id);
            row.RegisterMember("slot", &CardRow::slot);
            row.RegisterMember("title", &CardRow::title);
            row.RegisterMember("status", &CardRow::status);
            row.RegisterMember("progress", &CardRow::progress);
            row.RegisterMember("width", &CardRow::width);
            row.RegisterMember("primary", &CardRow::primary);
            row.RegisterMember("failed", &CardRow::failed);
            row.RegisterMember("done", &CardRow::done);
            row.RegisterMember("terms", &CardRow::terms);
        }
        ctor.RegisterArray<std::vector<CardRow>>();
        if (auto row = ctor.RegisterStruct<ChoiceRow>()) {
            row.RegisterMember("title", &ChoiceRow::title);
            row.RegisterMember("description", &ChoiceRow::description);
            row.RegisterMember("selected", &ChoiceRow::selected);
            row.RegisterMember("enabled", &ChoiceRow::enabled);
        }
        ctor.RegisterArray<std::vector<ChoiceRow>>();
        ctor.Bind("cards", &cards);
        ctor.Bind("options", &options);
        ctor.Bind("editing_secondary", &editing_secondary);
        ctor.Bind("can_change", &can_change);
        ctor.Bind("can_confirm", &can_confirm);
        ctor.BindEventCallback("choose",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (sheet.page == "change" && !args.empty()) {
                                       select(static_cast<std::size_t>(args.front().Get<int>()));
                                   }
                               });
        ctor.BindEventCallback(
            "navigate",
            [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { navigate(event); });
    }

    std::string text(std::string_view key) const {
        return sheet.loc->format("ui.goal_window." + std::string(key));
    }

    const std::optional<GoalCardView>& card(std::uint8_t at) const {
        return at == kSecondary ? view.secondary : view.primary;
    }

    const std::vector<GoalChoiceView>& choices(std::uint8_t at) const {
        return at == kSecondary ? view.secondary_choices : view.primary_choices;
    }

    bool any_enabled(std::uint8_t at) const {
        return std::ranges::any_of(choices(at), &GoalChoiceView::enabled);
    }

    [[nodiscard]] std::string unavailable_reason() const {
        for (const auto at : {kPrimary, kSecondary}) {
            for (const auto& choice : choices(at)) {
                if (!choice.denial.empty() && (!view.primary || choice.id != view.primary->id) &&
                    (!view.secondary || choice.id != view.secondary->id) &&
                    (at == kPrimary || choice.id != "sandbox")) {
                    return choice.denial;
                }
            }
        }
        return text("unavailable");
    }

    CardRow make_card(std::uint8_t at) const {
        CardRow row;
        row.primary = at == kPrimary;
        row.id = row.primary ? "goal-primary" : "goal-secondary";
        row.slot = text(row.primary ? "primary" : "secondary");
        const auto& goal = card(at);
        row.title = goal ? goal->title : text("unset");
        if (!goal) {
            return row;
        }
        row.status = goal->status_label;
        row.failed = goal->status == GoalStatus::Failed || goal->status == GoalStatus::Withdrawn;
        row.done = goal->status == GoalStatus::Done;
        row.progress = goal->progress_label;
        row.width = std::to_string(std::min(goal->progress_ppm, 1'000'000U) / 10'000U) + "%";
        const auto add = [&](std::string_view key, const std::string& value) {
            if (!value.empty()) {
                row.terms.push_back({text(key), value, {}, false});
            }
        };
        add("deadline", goal->deadline);
        add("hold_since", goal->hold_since);
        add("resolved", goal->resolved);
        if (goal->streak > 0) {
            add("streak", sheet.loc->format("ui.fmt.number", {Arg("n", goal->streak)}));
        }
        add_breakdown(row.terms, goal->breakdown);
        if (row.terms.empty()) {
            add("chosen", goal->chosen);
        }
        return row;
    }

    std::string choice_description(const GoalChoiceView& choice) const {
        if (!choice.denial.empty()) {
            return choice.denial;
        }
        const auto key =
            "ui.menu.goal." + (choice.id == "score" ? std::string("dynasty") : choice.id) + ".line";
        return sheet.loc->resolves(key) ? sheet.loc->format(key) : std::string{};
    }

    void present(std::string page) {
        auto& fields = sheet.fields;
        can_change = bool(change) && (any_enabled(kPrimary) || any_enabled(kSecondary));
        fields["heading"] =
            page == "change" ? text("change_title") : (view.title.empty() ? text("title") : view.title);
        fields["change_terms"] = view.change_terms;
        fields["availability"] = text(can_change ? "available" : "locked");
        fields["lock_reason"] = can_change ? std::string{} : unavailable_reason();
        cards = {make_card(kPrimary), make_card(kSecondary)};

        options.clear();
        const auto& selected_slot = choices(slot);
        const auto selected = std::ranges::find(selected_slot, selection, &GoalChoiceView::id);
        can_confirm = selected != selected_slot.end() && selected->enabled && bool(change);
        editing_secondary = slot == kSecondary;
        if (page == "change") {
            options.reserve(selected_slot.size());
            for (const auto& option : selected_slot) {
                options.push_back(
                    {option.title, choice_description(option), option.id == selection, option.enabled});
            }
            const auto planned = [&](std::uint8_t at) {
                if (at == slot && selected != selected_slot.end()) {
                    return selected->title;
                }
                return card(at) ? card(at)->title : text("unset");
            };
            fields["planned_primary"] = planned(kPrimary);
            fields["planned_secondary"] = planned(kSecondary);
            fields["change_reason"] = !action_error.empty()             ? action_error
                                      : selected == selected_slot.end() ? text("select")
                                      : selected->enabled               ? std::string{}
                                                                        : choice_description(*selected);
            fields["confirm_label"] = !card(slot) && selected != selected_slot.end() && selected->enabled
                                          ? text("confirm_add")
                                          : text("confirm");
        }
        sheet.present(page);
    }

    void select(std::size_t i) {
        const auto& list = choices(slot);
        if (i < list.size()) {
            selection = list[i].id;
            action_error.clear();
            present("change");
        }
    }

    void start_slot(std::uint8_t at) {
        slot = at;
        action_error.clear();
        const auto& list = choices(slot);
        auto pick = std::ranges::find_if(list, &GoalChoiceView::enabled);
        if (pick == list.end()) {
            pick = list.begin();
        }
        selection = pick == list.end() ? std::string{} : pick->id;
        present("change");
    }

    void navigate(Rml::Event& event) {
        if (sheet.page.empty() || sheet.busy) {
            return;
        }
        using K = Rml::Input::KeyIdentifier;
        const auto key = static_cast<K>(event.GetParameter<int>("key_identifier", 0));
        if (key == K::KI_ESCAPE) {
            event.StopPropagation();
            act("back");
        } else if (sheet.page == "change" && (key == K::KI_LEFT || key == K::KI_RIGHT)) {
            event.StopPropagation();
            start_slot(key == K::KI_LEFT ? kPrimary : kSecondary);
        } else if (sheet.page == "change" && (key == K::KI_UP || key == K::KI_DOWN)) {
            event.StopPropagation();
            const auto& list = choices(slot);
            if (list.empty()) {
                return;
            }
            const auto previous = std::ranges::find(list, selection, &GoalChoiceView::id);
            const auto length = static_cast<std::ptrdiff_t>(list.size());
            const auto index = previous == list.end()
                                   ? 0
                                   : (previous - list.begin() + (key == K::KI_UP ? length - 1 : 1)) % length;
            select(static_cast<std::size_t>(index));
            if (auto* element = sheet.document()->GetElementById("goal-choice-" + std::to_string(index))) {
                element->Focus();
            }
        }
    }

    void act(std::string_view action) {
        if (sheet.page.empty() || sheet.busy) {
            return;
        }
        if (action == "close" || action == "back") {
            if (action == "back" && sheet.page == "change") {
                present("overview");
            } else {
                sheet.present("");
                if (auto handler = closed) {
                    handler();
                }
            }
        } else if (sheet.page == "overview" && action == "change" && can_change) {
            start_slot(any_enabled(kPrimary) ? kPrimary : kSecondary);
        } else if (sheet.page == "change" && action == "primary") {
            start_slot(kPrimary);
        } else if (sheet.page == "change" && action == "secondary") {
            start_slot(kSecondary);
        } else if (sheet.page == "change" && action == "confirm" && can_confirm && change) {
            const auto id = selection;
            auto handler = change;
            sheet.busy = true;
            const bool accepted = handler(slot, id);
            sheet.busy = false;
            if (sheet.page == "change") {
                action_error = accepted ? std::string{} : text("queue_failed");
                present(accepted ? "overview" : "change");
            }
        }
    }
};

GoalWindow::GoalWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
GoalWindow::~GoalWindow() = default;

core::Result<std::unique_ptr<GoalWindow>> GoalWindow::create(engine::UiContext& ui,
                                                             const std::filesystem::path& path,
                                                             const std::filesystem::path& icons,
                                                             const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<GoalWindow>>;
    auto impl = std::make_unique<Impl>();
    auto& fields = impl->sheet.fields;
    fields["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "goal_window",
                          {"art",
                           "decor",
                           "caption",
                           "heading",
                           "availability",
                           "lock_reason",
                           "change_label",
                           "back_label",
                           "cancel_label",
                           "close_label",
                           "close_symbol",
                           "primary_label",
                           "secondary_label",
                           "after_label",
                           "planned_primary",
                           "planned_secondary",
                           "change_terms",
                           "change_reason",
                           "confirm_label"},
                          *impl)) {
        return Result::err({104, "cannot load campaign goals"});
    }
    fields["caption"] = impl->text("caption");
    fields["change_label"] = impl->text("change");
    fields["back_label"] = impl->text("close");
    fields["cancel_label"] = impl->text("cancel");
    fields["close_label"] = impl->text("close");
    fields["close_symbol"] = impl->text("close_symbol");
    fields["primary_label"] = impl->text("primary");
    fields["secondary_label"] = impl->text("secondary");
    fields["after_label"] = impl->text("after");
    return Result::ok(std::unique_ptr<GoalWindow>(new GoalWindow(std::move(impl))));
}

void GoalWindow::update(const GoalView& view) {
    impl_->view = view;
    if (visible()) {
        impl_->present(impl_->sheet.page);
    }
}

void GoalWindow::change_rejected() {
    if (visible()) {
        const auto& choices = impl_->choices(impl_->slot);
        const auto selected = std::ranges::find(choices, impl_->selection, &GoalChoiceView::id);
        impl_->action_error = selected != choices.end() && !selected->denial.empty()
                                  ? selected->denial
                                  : impl_->text("rejected");
        impl_->present("change");
    }
}

void GoalWindow::show(bool show_window) {
    if (!show_window) {
        impl_->sheet.present("");
    } else if (!visible()) {
        impl_->action_error.clear();
        impl_->present("overview");
    }
}

bool GoalWindow::visible() const {
    return !impl_->sheet.page.empty();
}

Rml::ElementDocument* GoalWindow::document() const {
    return impl_->sheet.document();
}

void GoalWindow::set_change_handler(Change handler) {
    impl_->change = std::move(handler);
    if (visible()) {
        impl_->present(impl_->sheet.page);
    }
}

void GoalWindow::set_close_handler(std::function<void()> handler) {
    impl_->closed = std::move(handler);
}

}  // namespace pat::ui
