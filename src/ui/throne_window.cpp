#include "pat/ui/throne_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {

using loc::Arg;

struct Choice {
    std::string key, name, note, value;
    bool selected = false;
    bool endorsed = false;
};

struct Line {
    std::string label, value, note;
    std::string indent = "0dp";
};

struct Button {
    std::string label, reason, verb;
    bool enabled = false;
};

std::string person_key(FamilyId id) {
    return std::to_string(id.value());
}

bool same_request(const CrisisRequest& a, const CrisisRequest& b) {
    const auto fields = [](const CrisisRequest& r) {
        return std::tie(r.action,
                        r.person,
                        r.house,
                        r.plot,
                        r.kind,
                        r.points,
                        r.cost,
                        r.sequence,
                        r.expected_sovereign,
                        r.organizer);
    };
    return fields(a) == fields(b);
}

struct ActionText {
    const char* verb;
    const char* caption;
    const char* consequence;
    const char* success;
};

constexpr ActionText words(CrisisAction action) {
    using enum CrisisAction;
    switch (action) {
        case PressClaim:
            return {"press", "confirm_press", "press_effect", "pressed"};
        case WithdrawClaim:
            return {"withdraw", "confirm_withdraw", "withdraw_effect", "withdrawn"};
        case SupportClaim:
            return {"support", "confirm_support", "support_effect", "supported"};
        case RemoveSupport:
            return {"remove", "confirm_remove", "remove_effect", "removed"};
        default:
            return {"", "", "", ""};
    }
}

}  // namespace

struct ThroneWindow::Impl {
    struct Proposal {
        CrisisRequest request;
        std::string person, basis, previous_page;
    };

    detail::ReviewSheet sheet;
    ThroneView view;
    Submit submit;
    std::function<void()> closed, realm, plots;
    std::vector<Choice> claimants, people, bases;
    std::vector<Line> lines;
    std::vector<Button> actions;
    Button quick, stale;
    FamilyId selected_claimant, selected_person;
    std::size_t selected_basis = 0;
    std::string tab = "groups";
    std::optional<Proposal> proposal;
    std::string alert, result;
    bool dispatching = false;
    bool reigning = false;
    bool vacant = false;
    bool available = false;
    bool has_claimants = false;
    bool has_lines = false;
    bool can_confirm = false;
    bool can_realm = false;
    bool can_plots = false;
    bool can_review_claims = false;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<Choice>()) {
            row.RegisterMember("key", &Choice::key);
            row.RegisterMember("name", &Choice::name);
            row.RegisterMember("note", &Choice::note);
            row.RegisterMember("value", &Choice::value);
            row.RegisterMember("selected", &Choice::selected);
            row.RegisterMember("endorsed", &Choice::endorsed);
        }
        if (auto row = ctor.RegisterStruct<Line>()) {
            row.RegisterMember("label", &Line::label);
            row.RegisterMember("value", &Line::value);
            row.RegisterMember("note", &Line::note);
            row.RegisterMember("indent", &Line::indent);
        }
        if (auto row = ctor.RegisterStruct<Button>()) {
            row.RegisterMember("label", &Button::label);
            row.RegisterMember("reason", &Button::reason);
            row.RegisterMember("verb", &Button::verb);
            row.RegisterMember("enabled", &Button::enabled);
        }
        ctor.RegisterArray<std::vector<Choice>>();
        ctor.RegisterArray<std::vector<Line>>();
        ctor.RegisterArray<std::vector<Button>>();
        ctor.Bind("claimants", &claimants);
        ctor.Bind("people", &people);
        ctor.Bind("bases", &bases);
        ctor.Bind("lines", &lines);
        ctor.Bind("actions", &actions);
        ctor.Bind("quick", &quick);
        ctor.Bind("stale", &stale);
        ctor.Bind("tab", &tab);
        ctor.Bind("reigning", &reigning);
        ctor.Bind("vacant", &vacant);
        ctor.Bind("available", &available);
        ctor.Bind("has_claimants", &has_claimants);
        ctor.Bind("has_lines", &has_lines);
        ctor.Bind("can_confirm", &can_confirm);
        ctor.Bind("can_realm", &can_realm);
        ctor.Bind("can_plots", &can_plots);
        ctor.Bind("can_review_claims", &can_review_claims);
        ctor.BindEventCallback(
            "navigate",
            [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { navigate(event); });
    }

    std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.throne_window." + std::string(key), args);
    }

    std::string joined(const std::string& first, const std::string& second) const {
        if (first.empty() || second.empty()) {
            return first.empty() ? second : first;
        }
        return text("join", {Arg("first", first), Arg("second", second)});
    }

    std::string basis_name(std::string_view key) const {
        return key.empty() ? std::string{} : sheet.loc->format(key);
    }

    std::string person_line(const CrisisPerson& person) const {
        return joined(person.name, person.house_name);
    }

    std::string score(const std::string& value) const { return text("out_of", {Arg("value", value)}); }

    std::string denial(const CrisisControl& control) const {
        if (control.enabled && submit) {
            return {};
        }
        auto reason = control.reason.empty() ? text("disabled") : control.reason;
        if (!control.retry_on.empty()) {
            reason = joined(reason, sheet.loc->format("ui.reason.retry_on", {Arg("date", control.retry_on)}));
        }
        return reason;
    }

    const ThroneClaimant* claimant(FamilyId id) const {
        const auto it =
            std::ranges::find(view.claimants, id, [](const auto& item) { return item.character.id; });
        return it == view.claimants.end() ? nullptr : &*it;
    }

    const ThronePressClaim* press_person(FamilyId id) const {
        const auto it =
            std::ranges::find(view.press_claims, id, [](const auto& item) { return item.character.id; });
        return it == view.press_claims.end() ? nullptr : &*it;
    }

    const CrisisControl* current_control(const CrisisRequest& request) const {
        using enum CrisisAction;
        if (!view.available) {
            return nullptr;
        }
        if (request.action == PressClaim) {
            if (const auto* person = press_person(request.person)) {
                const auto it = std::ranges::find_if(person->options, [&](const auto& option) {
                    return option.control.request.kind == request.kind;
                });
                if (it != person->options.end()) {
                    return &it->control;
                }
            }
            return nullptr;
        }
        if (request.action == RemoveSupport && view.stale_support &&
            view.stale_support->character.id == request.person) {
            return &view.stale_support->remove;
        }
        const auto* pick = claimant(request.person);
        if (!pick) {
            return nullptr;
        }
        if (request.action == WithdrawClaim && pick->withdraw) {
            return &*pick->withdraw;
        }
        if (request.action == SupportClaim && pick->support) {
            return &*pick->support;
        }
        if (request.action == RemoveSupport && pick->remove_support) {
            return &*pick->remove_support;
        }
        return nullptr;
    }

    std::string action_label(CrisisAction action) const {
        using enum CrisisAction;
        switch (action) {
            case PressClaim:
                return view.press_label;
            case WithdrawClaim:
                return view.withdraw_label;
            case SupportClaim:
                return view.support_label;
            case RemoveSupport:
                return view.remove_support_label;
            default:
                return {};
        }
    }

    Button button(const CrisisControl& control) const {
        return {action_label(control.request.action),
                denial(control),
                words(control.request.action).verb,
                control.enabled && bool(submit)};
    }

    const CrisisPerson* endorsed() const {
        const auto it = std::ranges::find(view.claimants, true, &ThroneClaimant::is_my_support);
        if (it != view.claimants.end()) {
            return &it->character;
        }
        return view.stale_support ? &view.stale_support->character : nullptr;
    }

    const CrisisControl* endorsement(const ThroneClaimant& pick) const {
        if (pick.is_my_support && pick.remove_support) {
            return &*pick.remove_support;
        }
        return pick.support ? &*pick.support : nullptr;
    }

    void state_fields() {
        auto& f = sheet.fields;
        available = view.available;
        const auto* ruler = std::get_if<ThroneReigning>(&view.state);
        const auto* vacancy = std::get_if<ThroneVacant>(&view.state);
        reigning = available && ruler;
        vacant = available && vacancy;
        f["state_since"].clear();
        f["state_deadline"].clear();
        if (reigning) {
            f["state_tag"] = text("reigning");
            f["state_name"] = ruler->emperor.name;
            f["state_line"] = joined(ruler->emperor.house_name, ruler->city);
            f["state_since"] = ruler->since.empty() ? "" : text("since", {Arg("date", ruler->since)});
            f["initials"] = monogram(ruler->emperor.name);
            f["health"] = score(format_hundredths(*sheet.loc, ruler->health_x100));
            f["authority"] = score(format_hundredths(*sheet.loc, ruler->authority_x100));
            const auto bar = [](int hundredths) {
                return format_hundredths(std::clamp(hundredths, 0, 10'000)) + "%";
            };
            f["health_width"] = bar(ruler->health_x100);
            f["authority_width"] = bar(ruler->authority_x100);
        } else {
            f["initials"].clear();
        }
        if (vacant) {
            f["state_tag"] = text("vacant");
            f["state_name"] = text("interregnum");
            f["state_line"] = vacancy->reason;
            f["state_since"] =
                vacancy->since.empty() ? "" : text("vacant_since", {Arg("date", vacancy->since)});
            f["state_deadline"] =
                vacancy->until.empty() ? "" : text("deadline", {Arg("date", vacancy->until)});
            f["elapsed_value"] = text("days", {Arg("n", vacancy->days_elapsed)});
            f["remaining_value"] = text("days", {Arg("n", vacancy->days_left)});
            f["vacancy_note"] = vacancy->note;
            const auto total = static_cast<std::int64_t>(vacancy->days_elapsed) + vacancy->days_left;
            f["vacancy_width"] = std::to_string(total > 0 ? 100LL * vacancy->days_elapsed / total : 0) + "%";
        }
        f["law_value"] = view.law;
        f["heir_name"] = view.heir ? view.heir->character.name : text("no_heir");
        f["heir_line"] = view.heir ? joined(view.heir->reason, view.heir->character.house_name) : "";
    }

    void overview_fields() {
        auto& f = sheet.fields;
        f["heading"] = text("title");
        f["section"] = text("caption");
        f["subtitle"] = vacant ? text("vacant_intro") : text("overview_intro");
        f["notice_title"] = text("detail_prompt");
        f["notice_body"] = text("overview_hint");
        f["stale_note"].clear();
        quick = {};
        claimants.clear();
        if (!available) {
            return;
        }

        for (const auto& item : view.claimants) {
            auto basis = basis_name(item.basis_key);
            if (basis.empty() && item.is_designated) {
                basis = text("designated");
            }
            claimants.push_back({person_key(item.character.id),
                                 item.character.name,
                                 joined(item.character.house_name, basis),
                                 item.strength,
                                 item.character.id == selected_claimant,
                                 item.is_my_support});
        }
        if (const auto* pick = claimant(selected_claimant)) {
            if (const auto* control = endorsement(*pick)) {
                quick = button(*control);
            }
        }
        if (const auto* support = endorsed()) {
            f["notice_title"] = text("support_remains");
            if (const auto* claim = claimant(support->id); claim && !claim->support_note.empty()) {
                f["notice_title"] = text("support_announced");
                f["notice_body"] = joined(person_line(*support), claim->support_note);
            } else {
                f["notice_body"] = text("support_target", {Arg("name", support->name)});
            }
        }
        if (view.stale_support) {
            f["stale_note"] = text("stale_support_note", {Arg("name", view.stale_support->character.name)});
        }
        if (!result.empty() && result != text("supported")) {
            f["notice_title"] = text("applied");
            f["notice_body"] = result;
        }
        stale = view.stale_support ? button(view.stale_support->remove) : Button{};
        stale.verb = "stale";
    }

    void detail_fields(const ThroneClaimant& pick) {
        auto& f = sheet.fields;
        f["section"] = text("detail_caption");
        f["heading"] = text("detail");
        f["subtitle"] = person_line(pick.character);
        f["detail_score"] = score(pick.strength);
        f["detail_basis"] = basis_name(pick.basis_key);
        f["detail_hint"] = view.detail_hint.empty() ? text("detail_default") : view.detail_hint;
        f["total_value"] = pick.strength;
        f["detail_note"] = result.empty() ? pick.support_note : result;
        f["empty_lines"].clear();
        lines.clear();
        actions.clear();
        if (tab == "groups") {
            for (const auto& group : pick.groups) {
                lines.push_back({group.label, group.value, {}});
            }
        } else if (tab == "terms") {
            detail::visit_explanation_terms(pick.explanation, [&](const Explanation& term, int depth) {
                lines.push_back({term.label, term.value, term.note, std::to_string(depth * 22) + "dp"});
            });
            f["empty_lines"] = text("no_terms");
        } else {
            for (const auto& support : pick.supporters) {
                lines.push_back({support.name, {}, {}});
            }
            f["empty_lines"] = text("no_supporters");
        }
        if (pick.withdraw) {
            actions.push_back(button(*pick.withdraw));
        }
        if (const auto* control = endorsement(pick)) {
            actions.push_back(button(*control));
        }
    }

    void press_fields() {
        auto& f = sheet.fields;
        f["section"] = text("claim_caption");
        f["heading"] = view.press_label;
        f["subtitle"] = text("press_intro");
        people.clear();
        bases.clear();
        for (const auto& member : view.press_claims) {
            people.push_back({person_key(member.character.id),
                              member.character.name,
                              member.character.house_name,
                              {},
                              member.character.id == selected_person,
                              false});
        }
        const auto& member = *press_person(selected_person);
        f["press_name"] = person_line(member.character);
        for (std::size_t i = 0; i < member.options.size(); ++i) {
            const auto& option = member.options[i];
            bases.push_back({std::to_string(i),
                             basis_name(option.basis_key),
                             denial(option.control),
                             {},
                             i == selected_basis,
                             false});
        }
        quick = button(member.options.at(selected_basis).control);
        f["press_reason"] = quick.reason.empty() ? text("press_effect") : quick.reason;
    }

    void confirm_fields() {
        auto& f = sheet.fields;
        const auto& plan = *proposal;
        const auto wording = words(plan.request.action);
        const auto* control = current_control(plan.request);
        const bool current = control && same_request(control->request, plan.request);
        can_confirm = current && control->enabled && bool(submit) && !sheet.busy;
        f["section"] = text("decision_caption");
        f["heading"] = text(wording.caption);
        f["subtitle"] = plan.person;
        f["plan_person"] = plan.person;
        f["plan_basis"] = plan.basis;
        f["consequence"] = text(wording.consequence);
        f["confirm_error"] = sheet.busy ? text("queued") : current ? denial(*control) : text("stale");
        f["support_before_value"].clear();
        f["support_after_value"].clear();
        if (plan.request.action == CrisisAction::SupportClaim ||
            plan.request.action == CrisisAction::RemoveSupport) {
            const auto* before = endorsed();
            f["support_before_value"] = before ? person_line(*before) : text("no_support");
            f["support_after_value"] =
                plan.request.action == CrisisAction::SupportClaim ? plan.person : text("no_support");
        }
    }

    void present(std::string page) {
        if (!view.available && page != "confirm") {
            page = "overview";
        }
        if (!claimant(selected_claimant)) {
            if (page == "detail") {
                page = "overview";
            }
            selected_claimant = view.claimants.empty() ? FamilyId{} : view.claimants.front().character.id;
        }
        if (page == "press" && view.press_claims.empty()) {
            page = "overview";
        }
        if (page == "press" && !press_person(selected_person)) {
            select_person(view.press_claims.front());
        }
        state_fields();
        can_realm = bool(realm);
        can_plots = bool(plots);
        can_review_claims = available && !view.press_claims.empty();
        sheet.fields["alert"] = alert;
        if (page == "detail") {
            detail_fields(*claimant(selected_claimant));
        } else if (page == "press") {
            press_fields();
        } else if (page == "confirm") {
            confirm_fields();
        } else {
            overview_fields();
        }
        has_claimants = !claimants.empty();
        has_lines = !lines.empty();
        sheet.present(page);
    }

    void refresh() {
        if (!sheet.page.empty()) {
            present(sheet.page);
        }
    }

    void select_person(const ThronePressClaim& member) {
        selected_person = member.character.id;
        const auto enabled =
            std::ranges::find_if(member.options, [](const auto& option) { return option.control.enabled; });
        selected_basis =
            enabled == member.options.end() ? 0 : static_cast<std::size_t>(enabled - member.options.begin());
    }

    void start(const CrisisControl& candidate, const CrisisPerson& person, std::string basis = {}) {
        const auto* control = current_control(candidate.request);
        if (!control || !control->enabled || !same_request(candidate.request, control->request) || !submit) {
            return;
        }
        alert.clear();
        result.clear();
        proposal = Proposal{control->request, person_line(person), std::move(basis), sheet.page};
        present("confirm");
    }

    void finish(bool accepted) {
        if (!sheet.busy || !proposal) {
            return;
        }
        sheet.busy = false;
        if (accepted) {
            auto previous = proposal->previous_page;
            result = text(words(proposal->request.action).success);
            if (proposal->request.action == CrisisAction::PressClaim) {
                selected_claimant = proposal->request.person;
                previous = "overview";
            } else if (previous == "detail" && !claimant(proposal->request.person)) {
                previous = "overview";
            }
            proposal.reset();
            alert.clear();
            if (!sheet.page.empty()) {
                present(previous);
            }
        } else {
            alert = text("rejected");
            if (!sheet.page.empty()) {
                present("confirm");
            } else {
                proposal.reset();
            }
        }
    }

    void confirm() {
        const auto* current = current_control(proposal->request);
        if (!current || !current->enabled || !same_request(current->request, proposal->request) || !submit) {
            present("confirm");
            return;
        }
        const auto request = current->request;
        auto handler = submit;
        alert.clear();
        sheet.busy = true;
        dispatching = true;
        present("confirm");
        const bool queued = handler(request);
        dispatching = false;
        if (!queued && sheet.busy) {
            sheet.busy = false;
            alert = text("queue_failed");
            if (sheet.page.empty()) {
                proposal.reset();
            }
            refresh();
        }
    }

    void hide() {
        sheet.busy = false;
        proposal.reset();
        alert.clear();
        result.clear();
        sheet.present("");
    }

    void close() {
        hide();
        if (auto handler = closed) {
            handler();
        }
    }

    void back() {
        alert.clear();
        if (sheet.page == "confirm") {
            const auto previous = proposal->previous_page;
            proposal.reset();
            present(previous);
        } else if (sheet.page == "overview") {
            close();
        } else {
            present("overview");
        }
    }

    void transfer(std::function<void()> handler) {
        if (handler) {
            hide();
            handler();
        }
    }

    void act(std::string_view verb) {
        if (sheet.page.empty() || dispatching || sheet.busy) {
            return;
        }
        if (verb == "close") {
            close();
        } else if (verb == "back" || verb == "escape") {
            back();
        } else if (sheet.page == "confirm") {
            if (verb == "confirm") {
                confirm();
            }
        } else if (sheet.page == "press") {
            choose_press(verb);
        } else if (sheet.page == "overview" && verb == "realm") {
            transfer(realm);
        } else if (sheet.page == "overview" && verb == "plots") {
            transfer(plots);
        } else if (sheet.page == "overview" && verb == "claims" && can_review_claims) {
            present("press");
        } else if (sheet.page == "overview" && verb.starts_with("claim:")) {
            const auto it = std::ranges::find_if(view.claimants, [&](const auto& item) {
                return person_key(item.character.id) == verb.substr(6);
            });
            if (it != view.claimants.end()) {
                selected_claimant = it->character.id;
                tab = "groups";
                present("detail");
            }
        } else if (sheet.page == "detail" && (verb == "groups" || verb == "terms" || verb == "supporters")) {
            tab = verb;
            present("detail");
        } else {
            choose_order(verb);
        }
    }

    void choose_press(std::string_view verb) {
        if (verb == "press") {
            if (const auto* person = press_person(selected_person)) {
                const auto& option = person->options.at(selected_basis);
                start(option.control, person->character, basis_name(option.basis_key));
            }
        } else if (verb.starts_with("person:")) {
            const auto it = std::ranges::find_if(view.press_claims, [&](const auto& item) {
                return person_key(item.character.id) == verb.substr(7);
            });
            if (it != view.press_claims.end()) {
                select_person(*it);
                present("press");
            }
        } else if (verb.starts_with("basis:")) {
            const auto it = std::ranges::find(bases, verb.substr(6), &Choice::key);
            if (it != bases.end()) {
                selected_basis = static_cast<std::size_t>(it - bases.begin());
                present("press");
            }
        }
    }

    void choose_order(std::string_view verb) {
        if (verb == "stale" && view.stale_support) {
            start(view.stale_support->remove, view.stale_support->character);
        } else if (const auto* pick = claimant(selected_claimant)) {
            const auto* control =
                verb == "withdraw" && pick->withdraw ? &*pick->withdraw : endorsement(*pick);
            if (control && verb == words(control->request.action).verb) {
                start(*control, pick->character, basis_name(pick->basis_key));
            }
        }
    }

    void focus(std::string_view prefix, const std::string& key) {
        if (auto* element = sheet.document()->GetElementById(std::string(prefix) + key)) {
            element->Focus();
            auto* list = element->GetParentNode();
            const auto offset = element->GetAbsoluteTop() - list->GetAbsoluteTop();
            const auto overflow = offset + element->GetOffsetHeight() - list->GetClientHeight();
            if (offset < 0 || overflow > 0) {
                list->SetScrollTop(list->GetScrollTop() + (offset < 0 ? offset : overflow));
            }
        }
    }

    void navigate(Rml::Event& event) {
        using K = Rml::Input::KeyIdentifier;
        const auto key = static_cast<K>(event.GetParameter<int>("key_identifier", 0));
        if (key == K::KI_ESCAPE) {
            event.StopPropagation();
            act("back");
            return;
        }
        if (sheet.busy || (key != K::KI_UP && key != K::KI_DOWN && key != K::KI_LEFT && key != K::KI_RIGHT)) {
            return;
        }
        const auto* focused = sheet.context->GetFocusElement();
        const std::string_view id = focused ? std::string_view(focused->GetId()) : std::string_view{};
        if (sheet.page == "detail" && id.starts_with("throne-tab-") &&
            (key == K::KI_LEFT || key == K::KI_RIGHT)) {
            constexpr std::array<std::string_view, 3> tabs{"groups", "terms", "supporters"};
            const auto pos = std::ranges::find(tabs, tab) - tabs.begin();
            const auto next = (pos + (key == K::KI_LEFT ? 2 : 1)) % 3;
            act(tabs[static_cast<std::size_t>(next)]);
            if (auto* target = sheet.document()->GetElementById("throne-tab-" + tab)) {
                target->Focus();
            }
            event.StopPropagation();
        } else if (key == K::KI_UP || key == K::KI_DOWN) {
            move_choice(event, id, key == K::KI_UP);
        }
    }

    void move_choice(Rml::Event& event, std::string_view id, bool up) {
        if (sheet.page == "overview" && (id.starts_with("throne-claimant-") || id == "throne_window")) {
            const auto next = move_key(claimants, up);
            const auto it = std::ranges::find_if(
                view.claimants, [&](const auto& item) { return person_key(item.character.id) == next; });
            if (it != view.claimants.end()) {
                selected_claimant = it->character.id;
                present("overview");
                focus("throne-claimant-", next);
                event.StopPropagation();
            }
        } else if (sheet.page == "press" && id.starts_with("throne-person-") && !people.empty()) {
            const auto next = move_key(people, up);
            choose_press("person:" + next);
            focus("throne-person-", next);
            event.StopPropagation();
        } else if (sheet.page == "press" && id.starts_with("throne-basis-") && !bases.empty()) {
            const auto next = move_key(bases, up);
            choose_press("basis:" + next);
            focus("throne-basis-", next);
            event.StopPropagation();
        }
    }

    static std::string move_key(const std::vector<Choice>& choices, bool up) {
        if (choices.empty()) {
            return {};
        }
        const auto it = std::ranges::find(choices, true, &Choice::selected);
        const auto count = static_cast<std::ptrdiff_t>(choices.size());
        const auto index = it == choices.end() ? 0 : (it - choices.begin() + (up ? count - 1 : 1)) % count;
        return choices[static_cast<std::size_t>(index)].key;
    }
};

ThroneWindow::ThroneWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ThroneWindow::~ThroneWindow() = default;

core::Result<std::unique_ptr<ThroneWindow>> ThroneWindow::create(engine::UiContext& ui,
                                                                 const std::filesystem::path& path,
                                                                 const std::filesystem::path& icons,
                                                                 const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<ThroneWindow>>;
    auto impl = std::make_unique<Impl>();
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "throne_window",
                          {"art",
                           "decor",
                           "section",
                           "heading",
                           "subtitle",
                           "state_tag",
                           "state_name",
                           "state_line",
                           "state_since",
                           "state_deadline",
                           "initials",
                           "health",
                           "health_width",
                           "authority",
                           "authority_width",
                           "law_value",
                           "heir_name",
                           "heir_line",
                           "elapsed_value",
                           "remaining_value",
                           "vacancy_note",
                           "vacancy_width",
                           "notice_title",
                           "notice_body",
                           "stale_note",
                           "detail_score",
                           "detail_basis",
                           "detail_hint",
                           "detail_note",
                           "total_value",
                           "empty_lines",
                           "press_name",
                           "press_reason",
                           "plan_person",
                           "plan_basis",
                           "consequence",
                           "confirm_error",
                           "support_before_value",
                           "support_after_value",
                           "alert",
                           "close_label",
                           "close_symbol",
                           "health_label",
                           "authority_label",
                           "law_label",
                           "heir_label",
                           "elapsed_label",
                           "remaining_label",
                           "claimants_label",
                           "no_claimants",
                           "support_announced",
                           "strength_label",
                           "realm_label",
                           "plots_label",
                           "claims_label",
                           "back_label",
                           "detail_notice",
                           "groups_label",
                           "terms_label",
                           "supporters_label",
                           "total_label",
                           "people_label",
                           "basis_label",
                           "conditions",
                           "confirm_label",
                           "cancel_label",
                           "support_before",
                           "support_after",
                           "unavailable"},
                          *impl)) {
        return Result::err({105, "cannot load throne window"});
    }
    auto& f = impl->sheet.fields;
    f["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    f["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);

    for (const auto key :
         {"close_label",       "close_symbol",   "health_label",    "authority_label", "law_label",
          "heir_label",        "elapsed_label",  "remaining_label", "claimants_label", "no_claimants",
          "support_announced", "strength_label", "realm_label",     "plots_label",     "claims_label",
          "back_label",        "detail_notice",  "groups_label",    "terms_label",     "supporters_label",
          "total_label",       "people_label",   "basis_label",     "conditions",      "confirm_label",
          "cancel_label",      "support_before", "support_after",   "unavailable"}) {
        const auto field = std::string_view(key);
        const auto label = field.ends_with("_label") ? field.substr(0, field.size() - 6) : field;
        f[key] = impl->text(label);
    }
    return Result::ok(std::unique_ptr<ThroneWindow>(new ThroneWindow(std::move(impl))));
}

void ThroneWindow::update(const ThroneView& view) {
    impl_->view = view;
    impl_->refresh();
}

void ThroneWindow::action_finished(bool accepted) {
    impl_->finish(accepted);
}

void ThroneWindow::show(bool show_window) {
    if (!show_window) {
        impl_->hide();
    } else if (!visible()) {
        impl_->present("overview");
    }
}

bool ThroneWindow::visible() const {
    return !impl_->sheet.page.empty();
}

Rml::ElementDocument* ThroneWindow::document() const {
    return impl_->sheet.document();
}

void ThroneWindow::set_close_handler(std::function<void()> handler) {
    impl_->closed = std::move(handler);
}

void ThroneWindow::set_realm_handler(std::function<void()> handler) {
    impl_->realm = std::move(handler);
    impl_->refresh();
}

void ThroneWindow::set_plots_handler(std::function<void()> handler) {
    impl_->plots = std::move(handler);
    impl_->refresh();
}

void ThroneWindow::set_action_handler(Submit handler) {
    impl_->submit = std::move(handler);
    impl_->refresh();
}

}  // namespace pat::ui
