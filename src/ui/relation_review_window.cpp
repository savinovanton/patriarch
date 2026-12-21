#include "pat/ui/relation_review_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {

using loc::Arg;

struct RelationReviewLine {
    std::string label;
    std::string value;
    std::string note;
    bool nested = false;
};

std::string points(const loc::Localizer& loc, core::Fixed32 value, bool delta = false) {
    const auto raw = static_cast<std::int64_t>(value.raw());
    const auto half = core::Fixed32::one_raw / 2;
    const auto rounded = (raw * 100 + (raw < 0 ? -half : half)) / core::Fixed32::one_raw;
    auto result = format_hundredths(loc, rounded, HundredthsStyle::TwoDigits);
    if (delta && rounded > 0)
        result.insert(0, "+");
    return result;
}

std::string_view level_key(RelationLevel level) {
    switch (level) {
        case RelationLevel::Cooling:
            return "ui.feud.cooling.name";
        case RelationLevel::Rivalry:
            return "ui.feud.rivalry.name";
        case RelationLevel::Feud:
            return "ui.feud.feud.name";
        case RelationLevel::None:
            return "relations.level.none";
    }
    return "relations.level.none";
}

void add_terms(std::vector<RelationReviewLine>& rows, const Explanation& group, bool nested = false) {
    for (const auto& term : group.terms) {
        rows.push_back({term.label, term.value, term.note, nested});
        for (const auto& line : term.lines)
            rows.push_back({line, {}, {}, true});
        add_terms(rows, term, true);
    }
}

}  // namespace

struct RelationReviewWindow::Impl {
    detail::ReviewSheet sheet;
    RelationReview view;
    std::vector<RelationReviewLine> forecast;
    std::vector<RelationReviewLine> breakdown;
    std::vector<RelationReviewLine> details;
    std::vector<RelationReviewLine> denials;
    std::function<void(RelationChoice)> select_handler;
    std::function<void()> confirm_handler;
    std::function<void()> close_handler;
    bool gift = false;
    bool soften = true;
    bool money = true;
    bool payment_choice = false;
    bool committed = false;
    bool can_confirm = false;
    bool can_increase = false;
    bool can_decrease = false;
    bool has_breakdown = false;
    bool has_details = false;
    bool has_denials = false;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<RelationReviewLine>()) {
            row.RegisterMember("label", &RelationReviewLine::label);
            row.RegisterMember("value", &RelationReviewLine::value);
            row.RegisterMember("note", &RelationReviewLine::note);
            row.RegisterMember("nested", &RelationReviewLine::nested);
        }
        ctor.RegisterArray<std::vector<RelationReviewLine>>();
        ctor.Bind("forecast", &forecast);
        ctor.Bind("breakdown", &breakdown);
        ctor.Bind("details", &details);
        ctor.Bind("denials", &denials);
        ctor.Bind("gift", &gift);
        ctor.Bind("soften", &soften);
        ctor.Bind("money_selected", &money);
        ctor.Bind("payment_choice", &payment_choice);
        ctor.Bind("committed", &committed);
        ctor.Bind("can_confirm", &can_confirm);
        ctor.Bind("can_increase", &can_increase);
        ctor.Bind("can_decrease", &can_decrease);
        ctor.Bind("has_breakdown", &has_breakdown);
        ctor.Bind("has_details", &has_details);
        ctor.Bind("has_denials", &has_denials);
        ctor.BindEventCallback(
            "read_key",
            [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { scroll_key(event); });
    }

    std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.relation_review." + std::string(key), args);
    }

    std::string amount(std::int64_t value, bool use_money) const {
        const auto style = use_money ? HundredthsStyle::Roubles : HundredthsStyle::TwoDigits;
        auto formatted = format_hundredths(*sheet.loc, value, style);
        return use_money ? formatted : text("influence_value", {Arg("value", std::move(formatted))});
    }

    std::string_view action_key() const { return gift ? "give" : soften ? "soften" : "reconcile"; }

    std::string named(std::string_view label, const std::string& name) const {
        return name.empty() ? text(label) : text("named", {Arg("label", text(label)), Arg("name", name)});
    }

    void add_date(std::string_view label, const RelationDate& date) {
        if (!date.label.empty())
            details.push_back({text(label), date.label, {}});
    }

    void prepare_mediation(const std::string& name_b) {
        const auto& preview = view.mediation;
        const auto& loc = *sheet.loc;
        const auto has_projected_opinions =
            preview.allowed || preview.delta_ab != core::Fixed32{} || preview.delta_ba != core::Fixed32{};
        const auto add_opinion =
            [&](const std::string& from, const std::string& to, core::Fixed32 current, core::Fixed32 change) {
                auto label = text("pair", {Arg("a", from), Arg("b", to)});
                forecast.push_back({std::move(label),
                                    points(loc, current),
                                    has_projected_opinions ? points(loc, change, true) : std::string{}});
            };
        add_opinion(view.name_a, name_b, view.row.opinion, preview.delta_ab);
        add_opinion(name_b, view.name_a, view.row.reverse_opinion, preview.delta_ba);
        if (has_projected_opinions) {
            forecast.push_back(
                {text("level"), loc.format(level_key(std::max(preview.level_ab, preview.level_ba))), {}});
        }
        if (preview.allowed || preview.unity_delta != core::Fixed32{})
            forecast.push_back({text("unity"), points(loc, preview.unity_delta, true), {}});
        for (const auto& source : view.row.sources) {
            if (source.label.empty() && source.key.empty())
                continue;
            const auto label = source.label.empty() ? loc.format(source.key) : source.label;
            details.push_back({label, points(loc, source.value, true), {}});
        }
        if (view.row.other != core::Fixed32{})
            details.push_back({text("other_sources"), points(loc, view.row.other, true), {}});
        add_date("since", view.row.since);
        if (preview.truce_until.label.empty())
            add_date("truce", view.row.truce_until);
        else
            add_date("truce", preview.truce_until);
        if (preview.cooldown_until.label.empty())
            add_date("next_mediation", view.row.mediation_ready);
        else
            add_date("next_mediation", preview.cooldown_until);

        const auto& explanation = preview.explanation;
        if (!explanation.note.empty())
            breakdown.push_back({explanation.note, {}, {}});
        for (const auto& line : explanation.lines)
            breakdown.push_back({line, {}, {}});
        add_terms(breakdown, explanation);
        if (!explanation.footer.empty())
            breakdown.push_back({explanation.footer, {}, {}});
        sheet.fields["power"] = explanation.value.empty() ? points(loc, preview.power) : explanation.value;
    }

    void prepare_gift() {
        const auto& preview = view.gift;
        if (preview.allowed || preview.head.valid() || !view.head_name.empty())
            forecast.push_back(
                {named("about_head", view.head_name), points(*sheet.loc, preview.delta_head, true), {}});
        if (preview.enemy.valid() || !view.enemy_name.empty())
            forecast.push_back(
                {named("about_enemy", view.enemy_name), points(*sheet.loc, preview.delta_enemy, true), {}});
    }

    void prepare() {
        gift = view.choice.action == RelationAction::Gift;
        soften = view.choice.action == RelationAction::Soften;
        money = view.choice.pay == RelationPayment::Money;
        payment_choice = view.payment_choice;
        committed = view.committed;
        sheet.busy = view.busy && !committed;
        const auto allowed = gift ? view.gift.allowed : view.mediation.allowed;
        can_confirm = confirm_handler && view.ready && allowed && !sheet.busy && !committed;
        const auto step = view.min_gift;
        const auto value = view.choice.amount;
        can_decrease = step > 0 && value > step && !sheet.busy && !committed;
        can_increase = step > 0 &&
                       (value < step || value <= std::numeric_limits<std::int64_t>::max() - step) &&
                       !sheet.busy && !committed;

        auto& fields = sheet.fields;
        fields["heading"] = text(gift ? "gift_title" : "mediation_title");
        const auto& name_b = view.name_b.empty() ? view.row.name : view.name_b;
        fields["subject"] = gift ? view.name_a : text("pair", {Arg("a", view.name_a), Arg("b", name_b)});
        fields["subheading"] = gift ? text("recipient") : named("mediator", view.head_name);
        fields["badge"] = gift ? std::string{} : sheet.loc->format(level_key(view.row.effective_level));
        fields["amount"] = amount(value, money);
        fields["minimum"] = step > 0 ? text("minimum", {Arg("value", amount(step, money))}) : std::string{};
        const auto& money_gift = !money && view.alternate_gift ? *view.alternate_gift : view.gift;
        const auto& influence_gift = money && view.alternate_gift ? *view.alternate_gift : view.gift;
        const auto money_cost = gift ? money_gift.cost_kop : view.mediation.cost_kop;
        const auto influence_cost =
            gift ? influence_gift.cost_influence_x100 : view.mediation.cost_influence_x100;
        const auto money_shortfall = gift ? money_gift.money_shortfall : view.mediation.money_shortfall;
        const auto influence_shortfall =
            gift ? influence_gift.influence_shortfall_x100 : view.mediation.influence_shortfall_x100;
        const auto quoted_mediation = view.mediation.allowed ||
                                      view.mediation.cooldown_until.days.has_value() || money_cost != 0 ||
                                      influence_cost != 0;
        fields["money_cost"] = (gift ? money_cost != 0 : quoted_mediation) ? amount(money_cost, true) : "—";
        fields["influence_cost"] =
            (gift ? influence_cost != 0 : quoted_mediation) ? amount(influence_cost, false) : "—";
        fields["money_funds"] = view.treasury_available
                                    ? text("treasury", {Arg("value", amount(view.treasury_kop, true))})
                                    : text("treasury_unavailable");
        fields["influence_funds"] =
            text("available_influence", {Arg("value", amount(view.influence_x100, false))});
        fields["money_shortfall"] = view.treasury_available && money_shortfall > 0
                                        ? text("shortfall", {Arg("value", amount(money_shortfall, true))})
                                        : std::string{};
        fields["influence_shortfall"] =
            influence_shortfall > 0 ? text("shortfall", {Arg("value", amount(influence_shortfall, false))})
                                    : std::string{};
        fields["funds"] = fields[money ? "money_funds" : "influence_funds"];
        fields["cost"] = text("cost", {Arg("value", fields[money ? "money_cost" : "influence_cost"])});
        fields["confirm"] = sheet.busy ? text("pending") : text(action_key());
        fields["cancel"] = text(committed ? "close" : "cancel");
        fields["result"] = view.result;

        forecast.clear();
        breakdown.clear();
        details.clear();
        denials.clear();
        if (gift)
            prepare_gift();
        else
            prepare_mediation(name_b);
        const auto& reasons = gift ? view.gift.denials : view.mediation.denials;
        for (const auto& reason : reasons)
            denials.push_back({reason.label.empty() ? sheet.loc->format(reason.key) : reason.label, {}, {}});
        const auto& shortfall = fields[money ? "money_shortfall" : "influence_shortfall"];
        if (!payment_choice && !shortfall.empty())
            denials.push_back({shortfall, {}, {}});
        has_breakdown = !breakdown.empty();
        has_details = !details.empty();
        has_denials = !denials.empty();
    }

    void scroll_key(Rml::Event& event) const {
        auto* document = sheet.document();
        if (!document)
            return;
        if (auto* content = document->GetElementById("relation-review-scroll")) {
            const auto key = event.GetParameter<int>("key_identifier", 0);
            const auto page = content->GetClientHeight();
            const auto position = content->GetScrollTop();
            if (key == Rml::Input::KI_PRIOR)
                content->SetScrollTop(position - page);
            else if (key == Rml::Input::KI_NEXT)
                content->SetScrollTop(position + page);
            else if (key == Rml::Input::KI_HOME)
                content->SetScrollTop(0.0f);
            else if (key == Rml::Input::KI_END)
                content->SetScrollTop(content->GetScrollHeight());
            else
                return;
            event.StopPropagation();
        }
    }

    void select(RelationChoice choice) {
        if (select_handler && choice != view.choice) {
            can_confirm = false;
            sheet.model.DirtyVariable("can_confirm");
            select_handler(choice);
        }
    }

    void act(std::string_view action) {
        if (sheet.page.empty() || sheet.busy)
            return;
        if (action == "close" || action == "escape") {
            sheet.present("");
            if (close_handler)
                close_handler();
            return;
        }
        if (committed)
            return;
        if (action == "confirm") {
            if (can_confirm) {
                sheet.busy = true;
                can_confirm = false;
                sheet.model.DirtyAllVariables();
                confirm_handler();
            }
            return;
        }

        auto choice = view.choice;
        if (!gift && action == "soften") {
            choice.action = RelationAction::Soften;
        } else if (!gift && action == "reconcile") {
            choice.action = RelationAction::Reconcile;
        } else if (payment_choice && (action == "money" || action == "influence")) {
            const auto payment = action == "money" ? RelationPayment::Money : RelationPayment::Influence;
            if (choice.pay != payment) {
                choice.pay = payment;
                if (gift)
                    choice.amount = view.alternate_gift ? view.alternate_gift->amount : 0;
            }
        } else if (gift && action == "increase" && can_increase) {
            choice.amount = choice.amount < view.min_gift ? view.min_gift : choice.amount + view.min_gift;
        } else if (gift && action == "decrease" && can_decrease) {
            choice.amount = std::max(view.min_gift, choice.amount - view.min_gift);
        }
        select(choice);
    }

    void reset_scroll() const {
        if (auto* doc = sheet.document()) {
            if (auto* scroll = doc->GetElementById("relation-review-scroll"))
                scroll->SetScrollTop(0.0f);
        }
    }
};

RelationReviewWindow::RelationReviewWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
RelationReviewWindow::~RelationReviewWindow() = default;

core::Result<std::unique_ptr<RelationReviewWindow>>
RelationReviewWindow::create(engine::UiContext& ui,
                             const std::filesystem::path& path,
                             const std::filesystem::path& icons,
                             const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<RelationReviewWindow>>;
    auto impl = std::make_unique<Impl>();
    auto& fields = impl->sheet.fields;
    fields["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    fields["close_icon"] = detail::relative_dir(icons, path) + "/close@muted.svg";
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "relation_review",
                          {"art",
                           "close_icon",
                           "heading",
                           "subject",
                           "subheading",
                           "badge",
                           "amount",
                           "minimum",
                           "funds",
                           "cost",
                           "money_cost",
                           "money_funds",
                           "money_shortfall",
                           "influence_cost",
                           "influence_funds",
                           "influence_shortfall",
                           "power",
                           "confirm",
                           "cancel",
                           "result",
                           "soften_label",
                           "reconcile_label",
                           "money_label",
                           "influence_label",
                           "amount_label",
                           "decrease_label",
                           "increase_label",
                           "close_label",
                           "forecast_label",
                           "power_label",
                           "details_label",
                           "blocked_label"},
                          *impl)) {
        return Result::err(core::Error{106, "cannot load the relation review window"});
    }
    constexpr std::pair<const char*, const char*> labels[] = {
        {"soften_label", "soften"},
        {"reconcile_label", "reconcile"},
        {"money_label", "money"},
        {"influence_label", "influence"},
        {"amount_label", "amount"},
        {"decrease_label", "decrease"},
        {"increase_label", "increase"},
        {"close_label", "close"},
        {"forecast_label", "forecast"},
        {"power_label", "power"},
        {"details_label", "details"},
        {"blocked_label", "blocked"},
    };
    for (auto [field, key] : labels) {
        fields[field] = impl->text(key);
    }
    return Result::ok(std::unique_ptr<RelationReviewWindow>(new RelationReviewWindow(std::move(impl))));
}

void RelationReviewWindow::set_snapshot(const RelationReview& snapshot) {
    const auto action = impl_->view.choice.action;
    const bool committed = impl_->view.committed;
    impl_->view = snapshot;
    impl_->prepare();
    if (visible()) {
        impl_->sheet.present("review");
        if (action != snapshot.choice.action || committed != snapshot.committed)
            impl_->reset_scroll();
    }
}

void RelationReviewWindow::show() {
    if (visible())
        return;
    impl_->prepare();
    impl_->sheet.present("review");
    impl_->reset_scroll();
}

void RelationReviewWindow::hide() {
    impl_->sheet.present("");
}

bool RelationReviewWindow::visible() const {
    return !impl_->sheet.page.empty();
}

Rml::ElementDocument* RelationReviewWindow::document() const {
    return impl_->sheet.document();
}

void RelationReviewWindow::set_select_handler(std::function<void(RelationChoice)> handler) {
    impl_->select_handler = std::move(handler);
}

void RelationReviewWindow::set_confirm_handler(std::function<void()> handler) {
    impl_->confirm_handler = std::move(handler);
    if (visible()) {
        impl_->prepare();
        impl_->sheet.model.DirtyAllVariables();
    }
}

void RelationReviewWindow::set_close_handler(std::function<void()> handler) {
    impl_->close_handler = std::move(handler);
}

}  // namespace pat::ui
