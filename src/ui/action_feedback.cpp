#include "pat/ui/action_feedback.hpp"

#include <utility>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {

struct ActionFeedback::Impl {
    detail::ReviewSheet sheet;
    ActionReview review;
    Handler submit;
    Closed closed;
    std::uint64_t serial = 0;
    std::optional<ActionRequest> pending;
    std::optional<Explanation> reason;
    bool disabled = false;
    bool has_reason = false;
    bool has_extra_cost = false;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        ctor.Bind("disabled", &disabled);
        ctor.Bind("has_reason", &has_reason);
        ctor.Bind("has_extra_cost", &has_extra_cost);
        ctor.Bind("check_first", &review.check_first);
        ctor.Bind("check_second", &review.check_second);
    }

    Mode mode() const {
        if (sheet.page.empty())
            return Mode::Hidden;
        if (sheet.page == "receipt")
            return Mode::Receipt;
        return pending ? Mode::Submitting : Mode::Review;
    }

    void present_review() {
        const auto& loc = *sheet.loc;
        auto& f = sheet.fields;
        f["caption"] = review.caption;
        f["step_label"] = review.step;
        f["heading"] = review.heading;
        f["subtitle"] = review.subtitle;
        f["subject_label"] = review.subject_label;
        f["initials"] = review.initials;
        f["subject"] = review.subject;
        f["subject_detail"] = review.subject_detail;
        f["subject_house"] = review.subject_house;
        f["criterion_one"] = review.criterion_one;
        f["criterion_two"] = review.criterion_two;
        f["note"] = review.note;
        f["cost_total"] = review.cost.value;
        const auto& parts = review.cost.terms;
        has_extra_cost = parts.size() > 2;
        for (std::size_t i = 0; i < 3; ++i) {
            const auto number = std::to_string(i + 1);
            f["part" + number] = i < parts.size() ? parts[i].label : "";
            f["amount" + number] = i < parts.size() ? parts[i].value : "";
        }
        f["before_amount"] = review.treasury;
        f["after_amount"] = review.remaining;
        f["back_label"] = review.back_label.empty() ? loc.format("ui.action.back") : review.back_label;
        sheet.busy = pending.has_value();
        if (sheet.busy) {
            f["confirm_label"] = loc.format("ui.action.submitting");
        } else if (review.cost.value.empty()) {
            f["confirm_label"] = review.confirm_label;
        } else {
            f["confirm_label"] =
                loc.format("ui.action.with_cost",
                           {loc::Arg("action", review.confirm_label), loc::Arg("amount", review.cost.value)});
        }
        reason = review.unavailable;
        if (!reason && (!submit || review.action_id.empty() || review.confirm_label.empty() ||
                        !review.check_first || !review.check_second)) {
            reason.emplace();
        }
        has_reason = reason.has_value();
        disabled = has_reason || sheet.busy;
        if (reason) {
            if (reason->label.empty())
                reason->label = loc.format("ui.action.unavailable");
            reason->tone = TipTone::Warning;
            f["reason_title"] = reason->label;
            f["reason_detail"] = reason->lines.empty() ? reason->note : reason->lines.front();
        } else {
            f["reason_title"].clear();
            f["reason_detail"].clear();
        }
        sheet.present("review");
    }

    void dismiss() {
        const auto state = mode();
        if (state == Mode::Hidden || state == Mode::Submitting)
            return;
        sheet.present("");
        if (closed)
            closed(state == Mode::Receipt);
    }

    void act(const std::string& id) {
        // A disabled button still receives pointer input for its explanation.
        if (id == "escape" || (id == "back" && mode() == Mode::Review) ||
            (id == "continue" && mode() == Mode::Receipt)) {
            dismiss();
        } else if (id == "confirm" && mode() == Mode::Review && !disabled && submit) {
            pending = ActionRequest{++serial, review.revision, review.action_id};
            present_review();
            submit(*pending);
        }
    }
};

ActionFeedback::ActionFeedback(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ActionFeedback::~ActionFeedback() = default;

core::Result<std::unique_ptr<ActionFeedback>> ActionFeedback::create(engine::UiContext& ui,
                                                                     const std::filesystem::path& path,
                                                                     const std::filesystem::path& icons,
                                                                     const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<ActionFeedback>>;
    auto m = std::make_unique<Impl>();
    if (!m->sheet.load(ui,
                       path,
                       loc,
                       "action_feedback",
                       {"art",           "decor",          "icons",
                        "caption",       "step_label",     "heading",
                        "subtitle",      "subject_label",  "initials",
                        "subject",       "subject_detail", "subject_house",
                        "criterion_one", "criterion_two",  "note",
                        "cost_label",    "cost_total",     "part1",
                        "amount1",       "part2",          "amount2",
                        "part3",         "amount3",        "before_label",
                        "before_amount", "after_label",    "after_amount",
                        "back_label",    "confirm_label",  "reason_title",
                        "reason_detail", "receipt_title",  "receipt_summary",
                        "receipt_money", "receipt_detail", "continue_label"},
                       *m)) {
        return Result::err(core::Error{104, "cannot load action confirmation and receipt"});
    }
    auto& f = m->sheet.fields;
    f["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    f["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    f["icons"] = detail::relative_dir(icons, path);
    f["cost_label"] = loc.format("ui.action.cost_now");
    f["before_label"] = loc.format("ui.action.treasury");
    f["after_label"] = loc.format("ui.action.remaining");
    f["continue_label"] = loc.format("ui.action.continue");
    return Result::ok(std::unique_ptr<ActionFeedback>(new ActionFeedback(std::move(m))));
}

void ActionFeedback::set_handler(Handler handler) {
    impl_->submit = std::move(handler);
    if (mode() == Mode::Review)
        impl_->present_review();
}

void ActionFeedback::set_closed_handler(Closed handler) {
    impl_->closed = std::move(handler);
}

bool ActionFeedback::show(ActionReview review) {
    if (mode() == Mode::Submitting || mode() == Mode::Receipt)
        return false;
    impl_->review = std::move(review);
    impl_->present_review();
    return true;
}

bool ActionFeedback::accept(const ActionRequest& request, const ActionReceipt& receipt) {
    auto& m = *impl_;
    if (m.pending != request || receipt.title.empty())
        return false;
    m.pending.reset();
    m.sheet.busy = false;
    auto& f = m.sheet.fields;
    f["receipt_title"] = receipt.title;
    f["receipt_summary"] = receipt.summary;
    f["receipt_money"] = receipt.money;
    f["receipt_detail"] = receipt.detail;
    m.sheet.present("receipt");
    return true;
}

bool ActionFeedback::reject(const ActionRequest& request, Explanation reason) {
    if (impl_->pending != request)
        return false;
    impl_->pending.reset();
    impl_->review.unavailable = std::move(reason);
    impl_->present_review();
    return true;
}

void ActionFeedback::close() {
    impl_->dismiss();
}

ActionFeedback::Mode ActionFeedback::mode() const {
    return impl_->mode();
}

const Explanation* ActionFeedback::tooltip(std::string_view key) const {
    if (mode() != Mode::Review)
        return nullptr;
    if ((key == "action.reason" || key == "action.confirm") && impl_->reason)
        return &*impl_->reason;
    if ((key == "action.cost" || key == "action.confirm") && !impl_->review.cost.value.empty())
        return &impl_->review.cost;
    return nullptr;
}

Rml::ElementDocument* ActionFeedback::document() const {
    return impl_->sheet.document();
}

}  // namespace pat::ui
