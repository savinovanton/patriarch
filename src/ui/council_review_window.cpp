#include "pat/ui/council_review_window.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {

struct ChoiceRow {
    std::string title;
    std::string note;
    bool selected = false;
};

}  // namespace

struct CouncilReviewWindow::Impl {
    detail::ReviewSheet sheet;
    CouncilReview view;
    std::vector<ChoiceRow> laws;
    std::vector<ChoiceRow> members;
    std::function<void(CouncilChoice)> select_handler;
    std::function<void()> confirm_handler;
    std::function<void()> close_handler;
    bool reform = true;
    bool appoint = false;
    bool choose_reform_heir = false;
    bool can_confirm = false;
    bool has_laws = false;
    bool has_members = false;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<ChoiceRow>()) {
            row.RegisterMember("title", &ChoiceRow::title);
            row.RegisterMember("note", &ChoiceRow::note);
            row.RegisterMember("selected", &ChoiceRow::selected);
        }
        ctor.RegisterArray<std::vector<ChoiceRow>>();
        ctor.Bind("laws", &laws);
        ctor.Bind("members", &members);
        ctor.Bind("reform", &reform);
        ctor.Bind("appoint", &appoint);
        ctor.Bind("choose_reform_heir", &choose_reform_heir);
        ctor.Bind("can_confirm", &can_confirm);
        ctor.Bind("has_laws", &has_laws);
        ctor.Bind("has_members", &has_members);
        ctor.BindEventCallback("choose",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (args.size() == 2) {
                                       choose(args[0].Get<bool>(), args[1].Get<int>());
                                   }
                               });
    }

    std::string text(std::string_view suffix) const {
        return sheet.loc->format("ui.council_review." + std::string(suffix));
    }

    void prepare() {
        reform = view.choice.action == CouncilAction::Reform;
        appoint = view.choice.action == CouncilAction::Appoint;
        choose_reform_heir = reform && view.choice.law == SuccessionLaw::Appointment;
        sheet.busy = view.pending;
        has_laws = !view.laws.empty();
        has_members = !view.members.empty();
        const bool has_law =
            std::ranges::find(view.laws, view.choice.law, &CouncilLaw::id) != view.laws.end();
        const bool has_member =
            view.choice.member.valid() &&
            std::ranges::find(view.members, view.choice.member, &CouncilCandidate::id) != view.members.end();
        can_confirm = view.available && !sheet.busy && confirm_handler && (!reform || has_law) &&
                      ((reform && !choose_reform_heir) || has_member);

        laws.clear();
        for (const auto& law : view.laws) {
            laws.push_back({law.label, law.note, law.id == view.choice.law});
        }
        members.clear();
        for (const auto& member : view.members) {
            members.push_back(
                {member.name, member.note, member.id.valid() && member.id == view.choice.member});
        }

        auto& fields = sheet.fields;
        fields["heading"] = text(reform ? "reform_title" : appoint ? "appoint_title" : "disown_title");
        fields["subject"] = view.subject;
        fields["money"] = view.money;
        fields["honor"] = view.honor;
        fields["unity"] = view.unity;
        fields["reason"] = view.reason;
        fields["consequence"] = view.consequence;
    }

    void reset_scroll(bool reset_choices = true, bool reset_heirs = true) {
        if (auto* doc = sheet.document()) {
            const auto reset = [doc](const char* id) {
                if (auto* scroll = doc->GetElementById(id)) {
                    scroll->SetScrollTop(0.0f);
                }
            };
            if (reset_choices) {
                reset("council-review-choices");
            }
            reset("council-review-preview");
            if (reset_heirs) {
                reset("council-review-heirs");
            }
            reset("council-review-consequence");
        }
    }

    void select(CouncilChoice choice) {
        if (choice != view.choice && select_handler) {
            select_handler(choice);
        }
    }

    void choose(bool law_row, int index) {
        if (sheet.page.empty() || sheet.busy || index < 0) {
            return;
        }
        const auto row = static_cast<std::size_t>(index);
        auto choice = view.choice;
        if (law_row && reform && row < view.laws.size()) {
            const auto law = view.laws[row].id;
            if (choice.law != law) {
                choice.law = law;
                choice.member = {};
                select(choice);
            }
        } else if (!law_row && (!reform || choose_reform_heir) && row < view.members.size()) {
            const auto member = view.members[row].id;
            if (member.valid()) {
                choice.member = member;
                select(choice);
            }
        }
    }

    void act(std::string_view action) {
        if (sheet.page.empty() || sheet.busy) {
            return;
        }
        if (action == "close" || action == "escape") {
            sheet.present("");
            if (close_handler) {
                close_handler();
            }
        } else if (action == "confirm") {
            if (can_confirm) {
                sheet.busy = true;
                can_confirm = false;
                sheet.model.DirtyAllVariables();
                confirm_handler();
            }
        } else {
            auto choice = view.choice;
            if (action == "reform") {
                choice.action = CouncilAction::Reform;
            } else if (action == "appoint") {
                choice.action = CouncilAction::Appoint;
            } else if (action == "disown") {
                choice.action = CouncilAction::Disown;
            } else {
                return;
            }
            if (choice.action != view.choice.action) {
                choice.member = {};
                select(choice);
            }
        }
    }
};

CouncilReviewWindow::CouncilReviewWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
CouncilReviewWindow::~CouncilReviewWindow() = default;

core::Result<std::unique_ptr<CouncilReviewWindow>>
CouncilReviewWindow::create(engine::UiContext& ui,
                            const std::filesystem::path& path,
                            const std::filesystem::path& icons,
                            const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<CouncilReviewWindow>>;
    auto impl = std::make_unique<Impl>();
    auto& fields = impl->sheet.fields;
    fields["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    fields["close_icon"] = detail::relative_dir(icons, path) + "/close@muted.svg";
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "council_review",
                          {"art",           "decor",         "close_icon",   "caption",     "heading",
                           "reform_label",  "appoint_label", "disown_label", "close_label", "cancel_label",
                           "confirm_label", "pending_label", "money_label",  "honor_label", "unity_label",
                           "heir_label",    "no_laws",       "no_members",   "subject",     "money",
                           "honor",         "unity",         "reason",       "consequence"},
                          *impl)) {
        return Result::err(core::Error{106, "cannot load the council review window"});
    }
    for (const auto* key : {"caption",
                            "reform_label",
                            "appoint_label",
                            "disown_label",
                            "close_label",
                            "cancel_label",
                            "confirm_label",
                            "pending_label",
                            "money_label",
                            "honor_label",
                            "unity_label",
                            "heir_label",
                            "no_laws",
                            "no_members"}) {
        fields[key] = impl->text(key);
    }
    return Result::ok(std::unique_ptr<CouncilReviewWindow>(new CouncilReviewWindow(std::move(impl))));
}

void CouncilReviewWindow::set_snapshot(const CouncilReview& snapshot) {
    const auto previous = impl_->view.choice;
    impl_->view = snapshot;
    impl_->prepare();
    if (visible()) {
        impl_->sheet.present("review");
        const bool changed_mode = previous.action != snapshot.choice.action;
        if (changed_mode || previous.law != snapshot.choice.law) {
            impl_->reset_scroll(changed_mode);
        } else if (previous.member != snapshot.choice.member) {
            impl_->reset_scroll(false, false);
        }
    }
}

void CouncilReviewWindow::show() {
    if (visible()) {
        return;
    }
    impl_->prepare();
    impl_->sheet.present("review");
    impl_->reset_scroll();
}

void CouncilReviewWindow::hide() {
    impl_->sheet.present("");
}

bool CouncilReviewWindow::visible() const {
    return !impl_->sheet.page.empty();
}

Rml::ElementDocument* CouncilReviewWindow::document() const {
    return impl_->sheet.document();
}

void CouncilReviewWindow::set_select_handler(std::function<void(CouncilChoice)> handler) {
    impl_->select_handler = std::move(handler);
}

void CouncilReviewWindow::set_confirm_handler(std::function<void()> handler) {
    impl_->confirm_handler = std::move(handler);
    if (visible()) {
        impl_->prepare();
        impl_->sheet.model.DirtyAllVariables();
    }
}

void CouncilReviewWindow::set_close_handler(std::function<void()> handler) {
    impl_->close_handler = std::move(handler);
}

}  // namespace pat::ui
