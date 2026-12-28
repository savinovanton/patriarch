#include "pat/ui/coup_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {
using loc::Arg;

struct OutcomeRow {
    std::string label, chance, consequences;
};

struct TermRow {
    std::string label, value, note;
    int indent = 0;
};

constexpr std::string_view outcome_key(CoupOutcome outcome) {
    switch (outcome) {
        case CoupOutcome::Success:
            return "success";
        case CoupOutcome::Partial:
            return "partial";
        case CoupOutcome::Failed:
            return "failed";
        case CoupOutcome::Exposed:
            return "exposed";
    }
    return {};
}
}  // namespace

struct CoupWindow::Impl {
    detail::ReviewSheet sheet;
    CoupView view;
    Submit submit;
    std::function<void()> closed, plots, throne, journal;
    std::function<bool()> advance;
    std::vector<OutcomeRow> outcomes;
    std::vector<TermRow> terms;
    bool enabled = false, has_odds = false, has_record = false, can_advance = false;
    bool can_journal = false, can_throne = false, can_return = false, stepping = false;
    std::string selected_detail;
    std::string alert;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<OutcomeRow>()) {
            row.RegisterMember("label", &OutcomeRow::label);
            row.RegisterMember("chance", &OutcomeRow::chance);
            row.RegisterMember("consequences", &OutcomeRow::consequences);
        }
        if (auto row = ctor.RegisterStruct<TermRow>()) {
            row.RegisterMember("label", &TermRow::label);
            row.RegisterMember("value", &TermRow::value);
            row.RegisterMember("note", &TermRow::note);
            row.RegisterMember("indent", &TermRow::indent);
        }
        ctor.RegisterArray<std::vector<OutcomeRow>>();
        ctor.RegisterArray<std::vector<TermRow>>();
        ctor.Bind("outcomes", &outcomes);
        ctor.Bind("terms", &terms);
        ctor.Bind("available", &view.available);
        ctor.Bind("enabled", &enabled);
        ctor.Bind("has_odds", &has_odds);
        ctor.Bind("has_record", &has_record);
        ctor.Bind("can_advance", &can_advance);
        ctor.Bind("can_journal", &can_journal);
        ctor.Bind("can_throne", &can_throne);
        ctor.Bind("can_return", &can_return);
        ctor.Bind("alert", &alert);
    }

    std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.coup_window." + std::string(key), args);
    }
    std::string percent(std::uint16_t pm) const {
        return sheet.loc->format("ui.fmt.percent", {Arg("value", format_hundredths(*sheet.loc, pm * 10))});
    }
    const Explanation* explanation() const {
        if (!view.available || selected_detail.empty())
            return nullptr;
        if (view.result) {
            if (selected_detail == "power" && view.result->recorded_roll)
                return &view.result->recorded_roll->power;
            return nullptr;
        }
        if (!view.odds || view.pending)
            return nullptr;
        if (selected_detail == "power")
            return &view.odds->power;
        if (selected_detail == "chance")
            return &view.odds->chance;
        if (selected_detail == "guard")
            return &view.odds->guard_control;
        return nullptr;
    }
    void powers(std::int32_t attack, std::int32_t resist) {
        sheet.fields["attack_value"] = format_hundredths(*sheet.loc, attack);
        sheet.fields["defence_value"] = format_hundredths(*sheet.loc, resist);
    }

    void refresh() {
        auto& f = sheet.fields;
        outcomes.clear();
        terms.clear();
        for (auto key : {"estimate",
                         "warning",
                         "attack_value",
                         "defence_value",
                         "guard_value",
                         "reason",
                         "record",
                         "message",
                         "actor",
                         "place",
                         "window",
                         "date",
                         "calculation",
                         "total"})
            f[key].clear();
        can_return = static_cast<bool>(plots);
        can_throne = static_cast<bool>(throne);
        can_journal = static_cast<bool>(journal);
        enabled = has_odds = has_record = can_advance = false;
        f["heading"] = text("title");
        f["subtitle"] = text("subtitle");
        f["image"] = "chapter_conspiracy.jpg";
        std::string page = "unavailable";
        if (view.available && view.result) {
            const auto& result = *view.result;
            page = "result";
            f["heading"] = result.title;
            f["date"] = result.date;
            f["subtitle"] = text("result");
            f["message"] = text(outcome_key(result.outcome), {Arg("name", result.candidate.name)});
            f["image"] = result.outcome == CoupOutcome::Success || result.outcome == CoupOutcome::Partial
                             ? "chapter_court.jpg"
                             : "chapter_defeat.jpg";
            if (const auto& saved = result.recorded_roll) {
                has_record = true;
                powers(saved->coup_power_x100, saved->resist_power_x100);
                f["record"] = text("roll",
                                   {Arg("roll", std::to_string(saved->roll)),
                                    Arg("success", percent(saved->success_pm)),
                                    Arg("partial", percent(saved->partial_pm))});
                if (result.outcome == CoupOutcome::Failed && saved->severity == 2)
                    f["message"] = text("severe");
            }
        } else if (view.available && view.pending) {
            page = "pending";
            f["message"] = view.pending_note;
            f["actor"] = text("candidate", {Arg("name", view.candidate.name)});
            can_advance = static_cast<bool>(advance) && view.execute.has_value();
        } else if (view.available) {
            page = "preview";
            f["actor"] = text("candidate", {Arg("name", view.candidate.name)});
            if (!view.capital.empty())
                f["place"] = text("capital", {Arg("name", view.capital)});
            f["window"] = view.window.note;
            if (const auto& odds = view.odds) {
                has_odds = true;
                f["subtitle"] = view.odds_note;
                f["warning"] = view.warning;
                powers(odds->coup_power_x100, odds->resist_power_x100);
                f["guard_value"] = format_hundredths(*sheet.loc, odds->guard_control_x100);
                for (const auto& row : odds->outcomes) {
                    const auto chance = percent(row.chance_pm);
                    outcomes.push_back({row.title, chance, row.consequences});
                    if (row.outcome == CoupOutcome::Success)
                        f["estimate"] = chance;
                }
                if (const auto& action = view.execute) {
                    enabled = submit && action->enabled &&
                              action->request.action == CrisisAction::ExecuteCoup &&
                              action->request.plot == view.plot && view.plot != 0;
                    if (!enabled)
                        f["reason"] = action->reason.empty() ? text("unavailable") : action->reason;
                } else
                    f["reason"] = text("organizer");
            } else
                f["reason"] = text("organizer");
        }
        if (const auto* why = explanation()) {
            page = "detail";
            f["calculation"] = why->label;
            f["total"] = why->value;
            detail::visit_explanation_terms(*why, [&](const Explanation& term, int depth) {
                terms.push_back({term.label, term.value, term.note, depth * 20});
            });
        } else
            selected_detail.clear();
        sheet.present(page);
    }
    void redraw() {
        if (!sheet.page.empty())
            refresh();
    }

    void act(std::string_view verb) {
        if (sheet.page.empty() || sheet.busy)
            return;
        if (verb == "escape" || verb == "close") {
            if (verb == "escape" && !selected_detail.empty()) {
                selected_detail.clear();
                refresh();
            } else if (closed)
                closed();
            else
                sheet.present({});
        } else if (verb == "back") {
            selected_detail.clear();
            refresh();
        } else if (verb == "plots" && plots)
            plots();
        else if (verb == "throne" && throne && sheet.page == "result")
            throne();
        else if (verb == "journal" && journal && sheet.page == "result")
            journal();
        else if (verb == "power" || verb == "chance" || verb == "guard") {
            selected_detail = verb;
            refresh();
        } else if (verb == "execute" && sheet.page == "preview" && enabled) {
            alert.clear();
            sheet.busy = true;
            if (!submit(view.execute->request)) {
                sheet.busy = false;
                alert = text("stale");
            }
            redraw();
        } else if (verb == "advance" && sheet.page == "pending" && can_advance) {
            alert.clear();
            stepping = sheet.busy = true;
            if (!advance()) {
                stepping = sheet.busy = false;
                alert = text("blocked");
            }
            redraw();
        }
    }
};

CoupWindow::CoupWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
CoupWindow::~CoupWindow() = default;

core::Result<std::unique_ptr<CoupWindow>> CoupWindow::create(engine::UiContext& ui,
                                                             const std::filesystem::path& path,
                                                             const std::filesystem::path& icons,
                                                             const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<CoupWindow>>;
    auto impl = std::make_unique<Impl>();
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "coup_window",
                          {"art",           "decor",         "section",        "heading",
                           "subtitle",      "close_label",   "close_symbol",   "attack_label",
                           "defence_label", "guard_label",   "estimate_label", "execute_label",
                           "return_label",  "advance_label", "journal_label",  "throne_label",
                           "back_label",    "power_label",   "unavailable",    "image",
                           "actor",         "place",         "window",         "date",
                           "attack_value",  "defence_value", "guard_value",    "estimate",
                           "warning",       "reason",        "message",        "record",
                           "calculation",   "total",         "result_note",    "hidden_note",
                           "pending_hint",  "waiting"},
                          *impl)) {
        return Result::err({105, "cannot load coup window"});
    }
    auto& f = impl->sheet.fields;
    f["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    f["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    for (auto key : {"section",
                     "close_label",
                     "close_symbol",
                     "attack_label",
                     "defence_label",
                     "guard_label",
                     "estimate_label",
                     "execute_label",
                     "return_label",
                     "advance_label",
                     "journal_label",
                     "throne_label",
                     "back_label",
                     "power_label",
                     "unavailable",
                     "result_note",
                     "hidden_note",
                     "pending_hint",
                     "waiting"})
        f[key] = impl->text(key);
    return Result::ok(std::unique_ptr<CoupWindow>(new CoupWindow(std::move(impl))));
}

void CoupWindow::update(const CoupView& view) {
    if (impl_->stepping)
        impl_->stepping = impl_->sheet.busy = false;
    if (impl_->view.plot != view.plot || impl_->view.result.has_value() != view.result.has_value()) {
        impl_->selected_detail.clear();
        impl_->alert.clear();
    }
    impl_->view = view;
    impl_->redraw();
}
void CoupWindow::action_finished(bool accepted) {
    if (!impl_->sheet.busy || impl_->stepping)
        return;
    impl_->sheet.busy = false;
    if (!accepted)
        impl_->alert = impl_->text("stale");
    impl_->redraw();
}
void CoupWindow::show(bool show_window) {
    if (show_window)
        impl_->refresh();
    else {
        impl_->alert.clear();
        impl_->selected_detail.clear();
        impl_->stepping = impl_->sheet.busy = false;
        impl_->sheet.present({});
    }
}
bool CoupWindow::visible() const {
    return !impl_->sheet.page.empty();
}
Rml::ElementDocument* CoupWindow::document() const {
    return impl_->sheet.document();
}
void CoupWindow::set_action_handler(Submit handler) {
    impl_->submit = std::move(handler);
    impl_->redraw();
}
void CoupWindow::set_close_handler(std::function<void()> handler) {
    impl_->closed = std::move(handler);
}
void CoupWindow::set_plots_handler(std::function<void()> handler) {
    impl_->plots = std::move(handler);
    impl_->redraw();
}
void CoupWindow::set_throne_handler(std::function<void()> handler) {
    impl_->throne = std::move(handler);
    impl_->redraw();
}
void CoupWindow::set_journal_handler(std::function<void()> handler) {
    impl_->journal = std::move(handler);
    impl_->redraw();
}
void CoupWindow::set_advance_handler(std::function<bool()> handler) {
    impl_->advance = std::move(handler);
    impl_->redraw();
}

}  // namespace pat::ui
