#include "pat/ui/army_dispatch_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "review_sheet.hpp"

namespace pat::ui {
namespace {
using loc::Arg;

struct DispatchRow {
    std::string label, value, note, tip;
};

// Only terms visible on the assault confirmation determine whether it remains valid.
bool same_assault(const SiegeView& a, const SiegeView& b) {
    return a.id == b.id && a.province == b.province && a.place == b.place && a.stage == b.stage &&
           a.besieger == b.besieger && a.level == b.level && a.stores_days == b.stores_days &&
           a.garrison == b.garrison && a.wall_pm == b.wall_pm && a.progress_pm == b.progress_pm &&
           a.ordered == b.ordered && a.can_assault == b.can_assault && a.denial == b.denial &&
           a.victory_pm == b.victory_pm && a.loss_multiplier_pm == b.loss_multiplier_pm &&
           a.assault == b.assault;
}
}  // namespace

struct ArmyDispatchWindow::Impl : detail::ReviewSheet {
    Rml::DataTypeRegister types;
    Handler handler;
    BattleReportView battle;
    SiegeView siege;
    FrontView front;
    ArmyFrontSelection selection;
    ArmyBulletinView bulletin;
    std::vector<DispatchRow> left, middle, right;
    std::map<std::string, Explanation> tips;
    ArmyDispatchRequest request;
    std::string source;
    bool confirmation = false, actionable = false, follow = false;

    ~Impl() { unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<DispatchRow>()) {
            row.RegisterMember("label", &DispatchRow::label);
            row.RegisterMember("value", &DispatchRow::value);
            row.RegisterMember("note", &DispatchRow::note);
            row.RegisterMember("tip", &DispatchRow::tip);
        }
        ctor.RegisterArray<std::vector<DispatchRow>>();
        ctor.Bind("left_rows", &left);
        ctor.Bind("middle_rows", &middle);
        ctor.Bind("right_rows", &right);
        ctor.Bind("confirmation", &confirmation);
        ctor.Bind("actionable", &actionable);
        ctor.Bind("follow", &follow);
    }

    std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return loc->format("ui.army_dispatch." + std::string(key), args);
    }
    std::string number(std::int64_t n) const { return format_number(*loc, n); }
    std::string percent(std::int64_t pm) const {
        return loc->format("ui.fmt.percent", {Arg("value", format_hundredths(*loc, pm * 10))});
    }
    std::string multiplier(std::int32_t pm) const {
        const auto hundredths = (static_cast<std::int64_t>(pm) + (pm >= 0 ? 5 : -5)) / 10;
        return text("multiplier",
                    {Arg("value", format_hundredths(*loc, hundredths, HundredthsStyle::TwoDigits))});
    }
    void row(std::vector<DispatchRow>& rows,
             std::string label,
             std::string value = {},
             std::string note = {},
             std::string tip = {}) {
        rows.push_back({std::move(label), std::move(value), std::move(note), std::move(tip)});
    }
    void explanation(std::string key, const Explanation& value) {
        if (!value.label.empty() || !value.terms.empty() || !value.lines.empty())
            tips.emplace(std::move(key), value);
    }
    void reset(std::string next) {
        source = std::move(next);
        left.clear();
        middle.clear();
        right.clear();
        tips.clear();
        actionable = false;
        follow = false;
        request = {};
        fields["warning"].clear();
        fields["notice"] = text("record_note");
        fields["back"] = text(confirmation ? "cancel" : "back");
        fields["close"] = text("close");
        fields["confirm"] = text("confirm");
    }
    void show_page() {
        fields["back"] = text(confirmation ? "cancel" : "back");
        fields["confirm"] = confirmation ? text("confirm") : fields["action"];
        present(source);
    }
    void battle_page() {
        confirmation = false;
        reset("battle");
        fields["heading"] = text("battle_title", {Arg("place", battle.province)});
        fields["subtitle"] = battle.date + " · " + battle.kind;
        fields["metric_title"] = text("recorded_chance");
        fields["metric"] = battle.probability;
        fields["metric_tip"] = "dispatch:probability";
        fields["left_title"] = text("sides");
        fields["middle_title"] = text("factors");
        fields["right_title"] = text("consequences");
        const auto winner = std::min<std::size_t>(battle.winner_side, battle.sides.size() - 1);
        fields["inspector_title"] = text("recorded_result");
        fields["inspector_value"] = battle.sides[winner].owner;
        fields["inspector_note"] = text("victory");
        fields["inspector_body"] = text("historical_note");
        explanation("probability", battle.probability_explanation);
        for (std::size_t i = 0; i < battle.sides.size(); ++i) {
            const auto& side = battle.sides[i];
            const auto tag = std::to_string(i);
            explanation("power" + tag, side.power_explanation);
            explanation("losses" + tag, side.losses_explanation);
            row(left, side.owner, text(i == winner ? "victory" : "defeat"), side.commander);
            row(left, text("strength"), side.strength, {}, "dispatch:power" + tag);
            row(left, text("power"), number(side.power), {}, "dispatch:power" + tag);
            row(right,
                text("losses_owner", {Arg("owner", side.owner)}),
                side.losses,
                side.fate,
                "dispatch:losses" + tag);
            if (!side.morale_before.empty() || !side.morale_after.empty())
                row(right,
                    text("morale"),
                    text("change", {Arg("before", side.morale_before), Arg("after", side.morale_after)}));
            for (const auto& branch : side.branches) {
                if (branch.before != 0 || branch.lost != 0)
                    row(right,
                        branch.label,
                        branch.losses,
                        text("before_strength", {Arg("n", branch.strength)}),
                        "dispatch:losses" + tag);
            }
        }
        for (const auto& factor : battle.deciding_factors)
            row(middle, factor.label, factor.value, {}, "dispatch:probability");
        if (middle.empty())
            row(middle, text("no_factors"));
        row(middle,
            text("recorded_chance"),
            battle.probability,
            text("historical_note"),
            "dispatch:probability");
        if (!battle.retreat_to.empty())
            row(right, text("retreat"), battle.retreat_to);
        show_page();
    }
    void siege_page() {
        reset("siege");
        fields["heading"] =
            text(confirmation ? "confirm_assault" : "siege_title", {Arg("place", siege.place)});
        fields["subtitle"] = siege.besieger + " · " + siege.stage;
        fields["metric_title"] = text("siege_progress");
        fields["metric"] = percent(siege.progress_pm);
        fields["metric_tip"] = "dispatch:progress";
        fields["left_title"] = text("fortress");
        fields["middle_title"] = text("siege_progress");
        fields["right_title"] = text("assault");
        fields["inspector_title"] = text("assault_chance");
        fields["inspector_value"] = siege.victory_pm ? percent(*siege.victory_pm) : text("unknown");
        fields["inspector_note"] = text("estimate_note");
        fields["inspector_body"] = text("assault_note");
        fields["notice"] = text(confirmation ? "confirm_assault_note" : "siege_note");
        fields["action"] = text("assault");
        fields["warning"] = siege.denial;
        if (siege.ordered)
            fields["warning"] = text("already_ordered");
        actionable = handler && siege.can_assault && !siege.ordered && siege.denial.empty();
        request = {ArmyDispatchAction::Assault, siege.id, 0, 0};
        explanation("progress", siege.progress);
        explanation("assault", siege.assault);
        row(left, text("place"), siege.place, siege.stage);
        row(left, text("garrison"), number(siege.garrison));
        row(left, text("fort_level"), number(siege.level));
        row(left, text("walls"), percent(siege.wall_pm));
        row(left, text("stores"), text("days", {Arg("n", number(siege.stores_days))}));
        row(middle, text("siege_progress"), percent(siege.progress_pm), {}, "dispatch:progress");
        row(middle, text("next_progress"), percent(siege.next_progress_pm), {}, "dispatch:progress");
        row(middle,
            text("surrender"),
            siege.weeks_to_surrender ? text("weeks", {Arg("n", number(*siege.weeks_to_surrender))})
                                     : text("unknown"));
        row(middle, text("besieger_losses"), number(siege.besieger_losses));
        row(middle, text("garrison_losses"), number(siege.garrison_losses));
        row(right, text("assault_chance"), fields["inspector_value"], {}, "dispatch:assault");
        row(right,
            text("loss_multiplier"),
            siege.loss_multiplier_pm ? multiplier(*siege.loss_multiplier_pm) : text("unknown"),
            {},
            "dispatch:assault");
        row(right,
            text("eligibility"),
            actionable ? text("available") : text("unavailable"),
            fields["warning"]);
        row(right, text("assault_note"));
        if (confirmation) {
            fields["left_title"] = text("assault");
            fields["middle_title"] = text("fortress");
            middle = std::move(left);
            left = std::move(right);
        }
        show_page();
    }
    void front_page() {
        reset("front");
        fields["heading"] =
            text(confirmation ? (selection.recall ? "confirm_recall" : "confirm_send") : "front_title");
        fields["subtitle"] = confirmation ? selection.label : front.state + " · " + front.state_since;
        fields["metric_title"] = text("pressure");
        fields["metric"] = front.pressure;
        fields["metric_tip"].clear();
        fields["left_title"] = text("front_state");
        fields["middle_title"] = text("forces");
        fields["right_title"] = text("service");
        fields["inspector_title"] = text("summons");
        fields["inspector_value"] = front.summoned ? front.call_deadline : text("no_call");
        fields["inspector_note"] = front.summons;
        fields["inspector_body"] = text("front_note");
        fields["notice"] =
            text(confirmation ? (selection.recall ? "recall_note" : "send_note") : "front_note");
        fields["action"] = text(selection.recall ? "recall" : "send");
        fields["warning"] = selection.label.empty() ? text("select_regiment") : selection.denial;
        actionable = handler && !selection.label.empty() && selection.denial.empty();
        request = {selection.recall ? ArmyDispatchAction::RecallFromFront : ArmyDispatchAction::SendToFront,
                   front.front,
                   selection.regiment,
                   selection.revision};
        row(left, text("state"), front.state, front.state_since);
        row(left, text("pressure"), front.pressure);
        row(left, text("enemy"), front.enemy);
        row(left, text("fatigue"), front.fatigue);
        row(middle, text("front_strength"), front.strength);
        row(middle, text("power"), front.power_value);
        row(middle, text("defence"), front.defence_value);
        row(middle, text("own_strength"), front.own_strength);
        row(middle, text("selected_regiment"), selection.label.empty() ? text("none") : selection.label);
        row(right, text("contribution"), front.contribution.points, front.contribution.since);
        row(right, text("service_losses"), front.contribution.losses);
        row(right, text("summons"), front.summons);
        if (front.summoned) {
            row(right, text("deadline"), front.call_deadline, front.call_since);
            row(right,
                text("obligation"),
                text(front.summons_satisfied ? "satisfied"
                     : front.summons_overdue ? "overdue"
                                             : "awaiting"));
        }
        if (front.contribution.refusal_charged)
            row(right, text("refusal_charged"));
        if (confirmation) {
            fields["left_title"] = fields["action"];
            fields["middle_title"] = text("service");
            left.clear();
            row(left, text("selected_regiment"), selection.label);
            row(left, text("front_title"), front.state);
            row(left, fields["notice"]);
            middle = std::move(right);
        }
        show_page();
    }
    void bulletin_page() {
        confirmation = false;
        reset("bulletin");
        fields["heading"] = bulletin.title;
        fields["subtitle"] = bulletin.date;
        fields["metric_title"] = text("dispatch");
        fields["metric"] = text("urgent");
        fields["metric_tip"].clear();
        fields["left_title"] = text("dispatch");
        fields["middle_title"] = text("consequences");
        fields["right_title"] = text("next");
        fields["inspector_title"] = text("urgent");
        fields["inspector_value"] = bulletin.date;
        fields["inspector_note"] = bulletin.title;
        fields["inspector_body"] = bulletin.consequence;
        fields["notice"] = text("bulletin_note");
        fields["action"] = bulletin.follow_label;
        follow = !bulletin.follow_label.empty();
        actionable = handler && follow;
        request = {ArmyDispatchAction::FollowBulletin, bulletin.target, 0, 0};
        row(left, bulletin.summary);
        row(middle, bulletin.consequence);
        row(right, text("bulletin_note"));
        if (follow)
            row(right, bulletin.follow_label);
        show_page();
    }
    void act(const std::string& action) {
        if (page.empty())
            return;
        if (action == "back" || action == "escape") {
            if (confirmation) {
                confirmation = false;
                if (source == "siege")
                    siege_page();
                else
                    front_page();
                return;
            }
            const ArmyDispatchRequest out{
                action == "back" ? ArmyDispatchAction::Back : ArmyDispatchAction::Close, 0, 0, 0};
            present("");
            if (handler)
                handler(out);
        } else if (action == "close") {
            present("");
            if (handler)
                handler({ArmyDispatchAction::Close, 0, 0, 0});
        } else if (action == "confirm" && actionable && handler) {
            if (!confirmation && !follow) {
                confirmation = true;
                if (source == "siege")
                    siege_page();
                else
                    front_page();
                return;
            }
            const auto out = request;
            present("");
            if (handler)
                handler(out);
        }
    }
};

ArmyDispatchWindow::ArmyDispatchWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ArmyDispatchWindow::~ArmyDispatchWindow() = default;

core::Result<std::unique_ptr<ArmyDispatchWindow>> ArmyDispatchWindow::create(
    engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<ArmyDispatchWindow>>;
    auto m = std::make_unique<Impl>();
    if (!m->load(ui,
                 document,
                 loc,
                 "army_dispatch",
                 {"heading",
                  "subtitle",
                  "metric_title",
                  "metric",
                  "metric_tip",
                  "left_title",
                  "middle_title",
                  "right_title",
                  "inspector_title",
                  "inspector_value",
                  "inspector_note",
                  "inspector_body",
                  "notice",
                  "warning",
                  "action",
                  "confirm",
                  "back",
                  "close"},
                 *m,
                 &m->types))
        return Result::err(core::Error{98, "cannot open the army dispatch window"});
    return Result::ok(std::unique_ptr<ArmyDispatchWindow>(new ArmyDispatchWindow(std::move(m))));
}

void ArmyDispatchWindow::set_handler(Handler handler) {
    impl_->handler = std::move(handler);
}
void ArmyDispatchWindow::show(const BattleReportView& view) {
    impl_->battle = view;
    impl_->battle_page();
}
void ArmyDispatchWindow::show(const SiegeView& view) {
    auto& m = *impl_;
    m.confirmation = m.page == "siege" && m.confirmation && same_assault(m.siege, view);
    m.siege = view;
    m.siege_page();
}
void ArmyDispatchWindow::show(const FrontView& view, const ArmyFrontSelection& selected) {
    auto& m = *impl_;
    m.confirmation = m.page == "front" && m.confirmation && m.front == view && m.selection == selected;
    m.front = view;
    m.selection = selected;
    m.front_page();
}
void ArmyDispatchWindow::show(const ArmyBulletinView& view) {
    impl_->bulletin = view;
    impl_->bulletin_page();
}
void ArmyDispatchWindow::close() {
    impl_->confirmation = false;
    impl_->present("");
}
Rml::ElementDocument* ArmyDispatchWindow::document() const {
    return impl_->document();
}
std::optional<Explanation> ArmyDispatchWindow::tooltip(std::string_view key) const {
    constexpr std::string_view prefix = "dispatch:";
    if (!key.starts_with(prefix) || impl_->page.empty())
        return std::nullopt;
    const auto path = split_tooltip_path(key.substr(prefix.size()));
    const auto it = impl_->tips.find(std::string(path.key));
    if (it == impl_->tips.end())
        return std::nullopt;
    const auto* node = find_term(it->second, path.terms);
    return node ? std::optional<Explanation>(*node) : std::nullopt;
}

}  // namespace pat::ui
