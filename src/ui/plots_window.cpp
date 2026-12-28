#include "pat/ui/plots_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <initializer_list>
#include <limits>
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
using enum CrisisAction;

constexpr std::array<std::string_view, 5> kKinds{"ui.crisis.plots.contribution.money",
                                                 "ui.crisis.plots.contribution.forces",
                                                 "ui.crisis.plots.contribution.influence",
                                                 "ui.crisis.plots.contribution.access",
                                                 "ui.crisis.plots.contribution.information"};

struct Record {
    std::string key, name, note, value;
    bool selected = false;
    bool denied = false;
    std::string tip{};
};

struct Line {
    std::string label, value, note, width;
};

struct Option {
    const CrisisPerson* person;
    const CrisisControl* control;
    std::optional<std::int32_t> score = {};
    const Explanation* explanation = nullptr;
    const Explanation* decision = nullptr;
};

struct Wording {
    const char* confirm;
    const char* effect;
    const char* success;
};

constexpr Wording wording(CrisisAction action) {
    switch (action) {
        case StartPlot:
            return {"confirm_create", "effect_create", "applied_create"};
        case Invite:
            return {"confirm_invite", "effect_invite", "applied_invite"};
        case JoinPlot:
            return {"confirm_join", "effect_join", "applied_join"};
        case LeavePlot:
            return {"confirm_leave", "effect_leave", "applied_leave"};
        case Contribute:
            return {"confirm_contribution", "effect_contribution", "applied_contribution"};
        case Denounce:
            return {"report_title", "report_intro", "applied_report"};
        default:
            return {"", "", ""};
    }
}

auto request_fields(const CrisisRequest& r) {
    return std::tie(r.action,
                    r.plot,
                    r.person,
                    r.house,
                    r.kind,
                    r.points,
                    r.cost,
                    r.sequence,
                    r.expected_sovereign,
                    r.organizer);
}

bool picker_page(std::string_view page) {
    return page == "create" || page == "invite" || page == "join" || page == "leave";
}

std::string member_key(FamilyId id) {
    return std::to_string(id.value());
}

std::string invite_key(std::uint32_t plot, CrisisHouseId house) {
    return "plots.invite." + std::to_string(plot) + "." + std::to_string(house.value());
}

const char* access_key(PlotAccess access) {
    using enum PlotAccess;
    switch (access) {
        case Rumour:
            return "rumour";
        case Known:
            return "known";
        case Member:
            return "member";
        case Organizer:
            return "organizer";
    }
    return "known";
}

}  // namespace

struct PlotsWindow::Impl {
    struct Proposal {
        CrisisRequest request;
        std::string person, subject, detail, previous;
        std::string confirmed, false_report, warning;
        bool requires_review = false;
    };

    detail::ReviewSheet sheet;
    PlotListView view;
    Submit submit;
    Quote quote;
    std::function<void()> closed, realm, throne;
    std::function<void(std::uint32_t)> coup;
    std::vector<Record> rows, members, actors, kinds, pending, verdicts, outcomes;
    std::vector<Line> metrics, factors;
    std::uint32_t plot_id = 0;
    FamilyId actor;
    std::uint8_t kind = 0;
    std::string points = "1";
    std::optional<CrisisControl> prepared;
    std::optional<Proposal> proposal;
    std::string alert, result;
    bool dispatching = false;
    bool available = false;
    bool has_plot = false;
    bool can_create = false;
    bool can_confirm = false;
    bool can_prepare = false;
    bool can_coup = false;
    bool has_coup = false;
    bool can_throne = false;
    bool can_realm = false;
    bool has_join = false;
    bool has_invite = false;
    bool has_leave = false;
    bool has_contribute = false;
    bool has_detection = false;
    bool has_report = false;
    bool window_open = false;
    bool has_reports = false;
    bool has_results = false;
    bool has_factors = false;
    bool has_rows = false;
    bool has_pending = false;
    bool has_verdicts = false;
    bool has_outcomes = false;
    bool report_confirmation = false;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<Record>()) {
            row.RegisterMember("key", &Record::key);
            row.RegisterMember("name", &Record::name);
            row.RegisterMember("note", &Record::note);
            row.RegisterMember("value", &Record::value);
            row.RegisterMember("selected", &Record::selected);
            row.RegisterMember("denied", &Record::denied);
            row.RegisterMember("tip", &Record::tip);
        }
        if (auto line = ctor.RegisterStruct<Line>()) {
            line.RegisterMember("label", &Line::label);
            line.RegisterMember("value", &Line::value);
            line.RegisterMember("note", &Line::note);
            line.RegisterMember("width", &Line::width);
        }
        ctor.RegisterArray<std::vector<Record>>();
        ctor.RegisterArray<std::vector<Line>>();
        ctor.Bind("rows", &rows);
        ctor.Bind("members", &members);
        ctor.Bind("actors", &actors);
        ctor.Bind("kinds", &kinds);
        ctor.Bind("pending", &pending);
        ctor.Bind("verdicts", &verdicts);
        ctor.Bind("outcomes", &outcomes);
        ctor.Bind("metrics", &metrics);
        ctor.Bind("factors", &factors);
        ctor.Bind("points", &points);
        ctor.Bind("available", &available);
        ctor.Bind("has_plot", &has_plot);
        ctor.Bind("can_create", &can_create);
        ctor.Bind("can_confirm", &can_confirm);
        ctor.Bind("can_prepare", &can_prepare);
        ctor.Bind("can_coup", &can_coup);
        ctor.Bind("has_coup", &has_coup);
        ctor.Bind("can_throne", &can_throne);
        ctor.Bind("can_realm", &can_realm);
        ctor.Bind("has_join", &has_join);
        ctor.Bind("has_invite", &has_invite);
        ctor.Bind("has_leave", &has_leave);
        ctor.Bind("has_contribute", &has_contribute);
        ctor.Bind("has_detection", &has_detection);
        ctor.Bind("has_report", &has_report);
        ctor.Bind("window_open", &window_open);
        ctor.Bind("has_reports", &has_reports);
        ctor.Bind("has_results", &has_results);
        ctor.Bind("has_factors", &has_factors);
        ctor.Bind("has_rows", &has_rows);
        ctor.Bind("has_pending", &has_pending);
        ctor.Bind("has_verdicts", &has_verdicts);
        ctor.Bind("has_outcomes", &has_outcomes);
        ctor.Bind("report_confirmation", &report_confirmation);
        ctor.BindEventCallback(
            "navigate",
            [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { navigate(event); });
        ctor.BindEventCallback("amount",
                               [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) {
                                   if (sheet.page == "contribute" && !sheet.busy) {
                                       points = event.GetParameter<Rml::String>("value", "");
                                       present("contribute");
                                   }
                               });
    }

    std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.plots_window." + std::string(key), args);
    }

    std::string number(std::int64_t value) const { return format_number(*sheet.loc, value); }

    std::string amount(std::int64_t value) const { return format_hundredths(*sheet.loc, value); }

    std::string joined(const std::string& first, const std::string& second) const {
        if (first.empty() || second.empty()) {
            return first.empty() ? second : first;
        }
        return text("join", {Arg("first", first), Arg("second", second)});
    }

    std::string person_name(const CrisisPerson& person) const {
        return joined(person.name, person.house_name);
    }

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

    const PlotView* plot(std::uint32_t id) const {
        const auto found = std::ranges::find(view.plots, id, &PlotView::id);
        return found == view.plots.end() ? nullptr : &*found;
    }

    const PlotMemberView* member(const PlotView& target, FamilyId person) const {
        const auto found =
            std::ranges::find(target.members, person, [](const auto& entry) { return entry.character.id; });
        return found == target.members.end() ? nullptr : &*found;
    }

    void explain(const Explanation& tree) {
        factors.clear();
        const auto add_note = [&](const std::string& note) {
            if (!note.empty()) {
                factors.push_back({{}, {}, note, "0dp"});
            }
        };
        add_note(tree.note);
        for (const auto& line : tree.lines) {
            add_note(line);
        }
        detail::visit_explanation_terms(tree, [&](const Explanation& term, int depth) {
            factors.push_back({term.label, term.value, term.note, std::to_string(depth * 20) + "dp"});
        });
        if (!tree.total_label.empty() && !tree.value.empty()) {
            factors.push_back({tree.total_label, tree.value, {}, "0dp"});
        }
        add_note(tree.footer);
    }

    void metric(std::string_view key, std::int32_t value, bool scaled) {
        const auto caption = scaled ? text("out_of", {Arg("value", amount(value))}) : number(value);
        const auto bar = scaled ? std::clamp(value, 0, 10000) : std::clamp(value, 0, 100) * 100;
        metrics.push_back({text(key), caption, {}, format_hundredths(bar) + "%"});
    }

    std::string member_note(const PlotMemberView& entry) const {
        auto label = entry.role;
        if (entry.contributions) {
            for (std::size_t i = 0; i < entry.contributions->points.size(); ++i) {
                const auto points_here = entry.contributions->points[i];
                if (points_here != 0) {
                    label = joined(label, joined(sheet.loc->format(kKinds[i]), number(points_here)));
                }
            }
        }
        return label;
    }

    void overview(const PlotView* target) {
        auto& f = sheet.fields;
        f["heading"] = text("title");
        f["subtitle"] = !target && view.available ? view.empty_note : text("intro");
        f["empty_heading"] = view.empty_title;
        f["create_reason"] = view.create_reason;
        if (!can_create && f["create_reason"].empty()) {
            f["create_reason"] = text("disabled");
        }
        f["initials"].clear();
        has_coup = can_coup = has_join = has_invite = has_leave = has_contribute = has_detection =
            has_report = window_open = false;
        if (!target) {
            return;
        }
        f["plot_access"] = text(access_key(target->access));
        f["plot_kind"] = target->kind;
        f["plot_state"] = upper_text(target->state_label);
        f["plot_candidate"] = person_name(target->candidate);
        f["plot_organizer"] = person_name(target->organizer);
        f["initials"] = monogram(target->organizer.name);
        f["window_note"] = target->window.note;
        window_open = target->window.open;
        const bool insider = target->access == PlotAccess::Organizer || target->access == PlotAccess::Member;
        metrics.clear();
        if (target->strength) {
            metric("strength", *target->strength, false);
        }
        if (insider && target->secrecy_x100) {
            metric("secrecy", *target->secrecy_x100, true);
        }
        if (insider && target->readiness_x100) {
            metric("readiness", *target->readiness_x100, true);
        }
        members.clear();
        for (const auto& entry : target->members) {
            const bool show_contribution = insider && entry.contributions.has_value();
            members.push_back({member_key(entry.character.id),
                               person_name(entry.character),
                               show_contribution ? member_note(entry) : entry.role,
                               show_contribution ? number(entry.contributions->total) : ""});
        }
        has_join = !target->join.empty();
        has_invite = target->access == PlotAccess::Organizer && !target->invitations.empty();
        has_leave = insider && std::ranges::any_of(target->members,
                                                   [](const auto& entry) { return entry.leave.has_value(); });
        has_contribute = insider && std::ranges::any_of(target->members, [](const auto& entry) {
                             return !entry.contribute.empty();
                         });
        has_detection = target->access == PlotAccess::Organizer && target->detection.has_value();
        has_report = target->denounce && (target->denounce->send || target->denounce->pending);
        has_coup = bool(coup) && target->access == PlotAccess::Organizer && target->execute.has_value();
        can_coup = has_coup && (target->execute->enabled || target->state == PlotStage::Executing);
        f["coup_reason"] = has_coup && !can_coup ? target->execute->reason : "";
    }

    void list() {
        auto& f = sheet.fields;
        f["heading"] = text("title");
        f["subtitle"] = text("intro");
        f["list_label"] = text("list");
        rows.clear();
        for (const auto& target : view.plots) {
            rows.push_back({std::to_string(target.id),
                            joined(target.kind, person_name(target.candidate)),
                            joined(text(access_key(target.access)), target.state_label),
                            {},
                            target.id == plot_id});
        }
    }

    std::vector<Option> options(std::string_view page, const PlotView* target) const {
        std::vector<Option> choices;
        if (page == "create") {
            for (const auto& item : view.create) {
                choices.push_back({&item.candidate, &item.create, item.strength_x100});
            }
        } else if (target && target->access == PlotAccess::Organizer && page == "invite") {
            for (const auto& item : target->invitations) {
                choices.push_back(
                    {&item.character, &item.invite, item.score_x100, &item.explanation, &item.decision});
            }
        } else if (target && page == "join") {
            for (const auto& [person, control] : target->join) {
                choices.push_back({&person, &control});
            }
        } else if (target &&
                   (target->access == PlotAccess::Organizer || target->access == PlotAccess::Member) &&
                   page == "leave") {
            for (const auto& item : target->members) {
                if (item.leave) {
                    choices.push_back({&item.character, &*item.leave});
                }
            }
        }
        return choices;
    }

    void picker(std::string_view page, const PlotView* target) {
        auto& f = sheet.fields;
        f["heading"] = text(page == "join" ? "join_plot" : page);
        f["subtitle"] = text(std::string(page) + "_intro");
        f["list_label"] = text(page == "create" ? "candidates" : std::string(page) + "_targets");
        f["choice_warning"] = page == "create" ? view.creation_warning : "";
        f["choice_name"].clear();
        f["choice_score"].clear();
        f["choice_reason"] = text("choose");
        f["choice_empty"] =
            page == "create" && !view.create_reason.empty() ? view.create_reason : text("none_available");
        rows.clear();
        factors.clear();
        const auto choices = options(page, target);
        auto selected = std::ranges::find(choices, actor, [](const auto& item) { return item.person->id; });
        if (selected == choices.end()) {
            selected = std::ranges::find_if(choices, [](const auto& item) { return item.control->enabled; });
            if (selected == choices.end()) {
                selected = choices.begin();
            }
            if (selected != choices.end()) {
                actor = selected->person->id;
            }
        }
        for (const auto& item : choices) {
            rows.push_back({member_key(item.person->id),
                            person_name(*item.person),
                            denial(*item.control),
                            item.score ? amount(*item.score) : "",
                            item.person->id == actor,
                            !item.control->enabled});
            if (page == "invite" && item.decision && !item.decision->label.empty())
                rows.back().tip = invite_key(target->id, item.person->house);
        }
        can_prepare = selected != choices.end() && selected->control->enabled && bool(submit);
        if (selected != choices.end()) {
            f["choice_name"] = person_name(*selected->person);
            f["choice_reason"] = denial(*selected->control);
            if (selected->score) {
                f["choice_score"] = joined(text(page == "create" ? "claim_strength" : "join_score"),
                                           amount(*selected->score));
            }
            if (selected->explanation) {
                explain(*selected->explanation);
            }
        }
    }

    std::optional<std::int16_t> selected_points() const {
        int count = 0;
        const auto* end = points.data() + points.size();
        const auto parsed = std::from_chars(points.data(), end, count);
        if (parsed.ec != std::errc{} || parsed.ptr != end || count < 1 ||
            count > std::numeric_limits<std::int16_t>::max()) {
            return {};
        }
        return static_cast<std::int16_t>(count);
    }

    std::optional<CrisisControl>
    quote_for(const PlotView& target, FamilyId person, std::uint8_t slot, std::int16_t count) const {
        if (target.access != PlotAccess::Organizer && target.access != PlotAccess::Member) {
            return {};
        }
        const auto* entry = member(target, person);
        if (!entry) {
            return {};
        }
        const auto it = std::ranges::find_if(
            entry->contribute, [&](const auto& option) { return option.quote.request.kind == slot; });
        if (it == entry->contribute.end()) {
            return {};
        }
        if (!quote && count != 1) {
            return {};
        }
        const auto control = quote ? quote(target.id, person, slot, count) : it->quote;
        const auto& request = control.request;
        if (request.action != Contribute || request.plot != target.id || request.person != person ||
            request.kind != slot || request.points != count) {
            return {};
        }
        return control;
    }

    std::string price(const CrisisRequest& request) const {
        return request.cost > 0 ? format_hundredths(*sheet.loc, request.cost, HundredthsStyle::Roubles)
                                : text("no_cost");
    }

    void contribution(const PlotView& target) {
        auto& f = sheet.fields;
        f["heading"] = text("contribution_title");
        f["subtitle"] = text("contribution_intro");
        f["quote_actor"].clear();
        f["quote_reason"] = text("none_available");
        f["quote_cost"].clear();
        f["already_value"].clear();
        actors.clear();
        kinds.clear();
        prepared.reset();
        const auto* more = member(target, actor);
        if (!more || more->contribute.empty()) {
            const auto first = std::ranges::find_if(
                target.members, [](const auto& item) { return !item.contribute.empty(); });
            if (first != target.members.end()) {
                more = &*first;
                actor = more->character.id;
            }
        }
        for (const auto& entry : target.members) {
            if (!entry.contribute.empty()) {
                actors.push_back({member_key(entry.character.id),
                                  person_name(entry.character),
                                  entry.role,
                                  {},
                                  entry.character.id == actor});
            }
        }
        can_prepare = false;
        if (!more || more->contribute.empty()) {
            return;
        }
        f["quote_actor"] = person_name(more->character);
        auto option = std::ranges::find_if(more->contribute,
                                           [&](const auto& item) { return item.quote.request.kind == kind; });
        if (option == more->contribute.end()) {
            option = more->contribute.begin();
            kind = option->quote.request.kind;
        }
        for (const auto& item : more->contribute) {
            const auto slot = item.quote.request.kind;
            kinds.push_back({std::to_string(slot), item.label, {}, {}, slot == kind});
        }
        const auto count = selected_points();
        if (count) {
            prepared = quote_for(target, actor, kind, *count);
        }
        can_prepare = prepared && prepared->enabled && bool(submit);
        f["quote_reason"] = count ? prepared ? denial(*prepared) : text("disabled") : text("amount_error");
        if (prepared) {
            f["quote_cost"] = price(prepared->request);
        }
        if (more->contributions && kind < more->contributions->points.size()) {
            f["already_value"] = number(more->contributions->points[kind]);
        }
    }

    void risk(const PlotView& target) {
        auto& f = sheet.fields;
        f["heading"] = text("detection");
        f["subtitle"] = target.kind;
        const auto& detection = *target.detection;
        f["detection_chance"] = sheet.loc->format(
            "ui.fmt.percent", {Arg("value", amount(static_cast<std::int64_t>(detection.chance_pm) * 10))});
        explain(detection.explanation);
    }

    void reports() {
        auto& f = sheet.fields;
        const bool sent = result == text("applied_report");
        f["section"] = sent ? text("report_section") : text("section");
        f["heading"] = sent ? text("report_sent") : text("reports");
        f["subtitle"] = text("reports_intro");
        pending.clear();
        verdicts.clear();
        outcomes.clear();
        for (const auto& item : view.pending_reports) {
            if (item.pending) {
                pending.push_back({std::to_string(item.pending->id),
                                   item.accused_name,
                                   item.pending->note,
                                   text("days_left", {Arg("n", item.pending->days_left)})});
            }
        }
        for (const auto& item : view.verdicts) {
            verdicts.push_back({{}, joined(item.title, item.accused), item.description, item.date});
        }
        for (const auto& item : view.outcomes) {
            outcomes.push_back(
                {std::to_string(item.sequence), item.title, person_name(item.candidate), item.date});
        }
        has_pending = !pending.empty();
        has_verdicts = !verdicts.empty();
        has_outcomes = !outcomes.empty();
    }

    std::optional<CrisisControl> control_for(const Proposal& plan) const {
        if (!view.available) {
            return {};
        }
        const auto& request = plan.request;
        const auto* target = plot(request.plot);
        if (request.action == Contribute && target) {
            return quote_for(*target, request.person, request.kind, request.points);
        }
        if (request.action == Denounce && target && target->denounce &&
            target->denounce->accused == request.house) {
            return target->denounce->send;
        }
        const auto choices = options(plan.previous, target);
        const auto found = std::ranges::find_if(choices, [&](const auto& item) {
            return item.control->request.action == request.action &&
                   item.control->request.person == request.person &&
                   item.control->request.house == request.house;
        });
        return found == choices.end() ? std::optional<CrisisControl>{} : *found->control;
    }

    void confirmation(const std::optional<CrisisControl>& current) {
        auto& plan = *proposal;
        auto& f = sheet.fields;
        report_confirmation = plan.request.action == Denounce;
        f["section"] = text(report_confirmation ? "report_section" : "section");
        f["heading"] = text(wording(plan.request.action).confirm);
        f["subtitle"] = report_confirmation ? text("report_intro") : plan.subject;
        f["plan_name"] =
            report_confirmation ? text("report_question", {Arg("plot", plan.subject)}) : plan.person;
        f["plan_subtitle"] = plan.detail;
        f["plan_effect"] = text(wording(plan.request.action).effect);
        f["plan_price"] = plan.request.action == Contribute ? price(plan.request) : "";
        f["report_confirmed"] = plan.confirmed;
        f["report_false"] = plan.false_report;
        f["plan_warning"] = plan.request.action == StartPlot ? view.creation_warning : plan.warning;
        f["plan_risk"] = plan.request.action == StartPlot ? view.coup_warning : "";
        if (report_confirmation) {
            if (const auto* target = plot(plan.request.plot); target && target->denounce) {
                f["plan_warning"] = target->denounce->participation_warning;
            }
        }
        const bool same = current && request_fields(current->request) == request_fields(plan.request);
        can_confirm = !sheet.busy && same && current->enabled && bool(submit) && !plan.requires_review;
        if (sheet.busy) {
            f["confirm_reason"] = text("queued");
        } else if (plan.requires_review || !same) {
            f["confirm_reason"] = text(plan.request.action == Contribute ? "stale_quote" : "stale");
        } else {
            f["confirm_reason"] = denial(*current);
        }
    }

    void present(std::string page) {
        available = view.available;
        const auto* previous = plot(plot_id);
        if (!previous && !view.plots.empty()) {
            plot_id = view.plots.front().id;
            previous = &view.plots.front();
        }
        has_plot = available && previous;
        can_throne = bool(throne);
        can_realm = bool(realm);
        can_create = available && !view.create.empty();
        has_reports = !view.pending_reports.empty() || !view.verdicts.empty() || !view.outcomes.empty();
        has_results = bool(coup);
        auto& f = sheet.fields;
        f["section"] = text("section");
        f["alert"] = alert;
        f["result"] = result;
        if (!available && page != "confirm") {
            page = "overview";
        } else if (!has_plot && (page == "list" || page == "invite" || page == "join" || page == "leave" ||
                                 page == "contribute" || page == "risk")) {
            page = "overview";
        }
        if (page == "confirm") {
            const auto current = sheet.busy ? std::optional<CrisisControl>{} : control_for(*proposal);
            if (!sheet.busy && proposal->request.action == Contribute &&
                (!current || request_fields(current->request) != request_fields(proposal->request))) {
                proposal->requires_review = true;
            }
            confirmation(current);
        } else if (picker_page(page)) {
            picker(page, previous);
        } else if (page == "list") {
            list();
        } else if (page == "contribute") {
            contribution(*previous);
        } else if (page == "reports") {
            reports();
        } else if (page == "risk" && previous->access == PlotAccess::Organizer && previous->detection) {
            risk(*previous);
        } else {
            page = "overview";
            overview(available ? previous : nullptr);
        }
        has_rows = !rows.empty();
        has_factors = !factors.empty();
        sheet.present(page);
    }

    void refresh() {
        if (!sheet.page.empty()) {
            present(sheet.page);
        }
    }

    void set_proposal(Proposal plan) {
        alert.clear();
        result.clear();
        proposal = std::move(plan);
        present("confirm");
    }

    void confirm() {
        const auto current = control_for(*proposal);
        if (!current || request_fields(current->request) != request_fields(proposal->request)) {
            proposal->requires_review = true;
        }
        if (!current || !current->enabled || !submit || proposal->requires_review) {
            confirmation(current);
            sheet.present("confirm");
            return;
        }
        alert.clear();
        sheet.busy = true;
        dispatching = true;
        present("confirm");
        auto handler = submit;
        const bool queued = handler(current->request);
        dispatching = false;
        if (!queued && sheet.busy) {
            sheet.busy = false;
            alert = text("queue_failed");
            refresh();
        }
    }

    void finish(bool accepted) {
        if (!sheet.busy || !proposal) {
            return;
        }
        sheet.busy = false;
        if (!accepted) {
            alert = text("rejected");
            refresh();
            return;
        }
        const auto request = proposal->request;
        result = text(wording(request.action).success);
        alert.clear();
        proposal.reset();
        if (request.action == StartPlot) {
            const auto created = std::ranges::find_if(view.plots, [&](const auto& item) {
                return item.access == PlotAccess::Organizer && item.candidate.id == request.person;
            });
            if (created != view.plots.end()) {
                plot_id = created->id;
            }
        }
        present(request.action == Denounce ? "reports" : "overview");
    }

    void hide() {
        sheet.busy = false;
        proposal.reset();
        prepared.reset();
        actor = {};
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
            const auto previous = proposal->previous;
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

    void review_plot(std::uint32_t id) {
        if (auto handler = coup) {
            hide();
            handler(id);
        }
    }

    void start_selected() {
        const auto page = sheet.page;
        const auto* target = plot(plot_id);
        if (!can_prepare) {
            return;
        }
        if (page == "contribute" && prepared && target) {
            const auto& request = prepared->request;
            const auto& person = member(*target, request.person)->character;
            const auto type = std::ranges::find(kinds, std::to_string(request.kind), &Record::key);
            set_proposal({.request = request,
                          .person = person_name(person),
                          .subject = target->kind,
                          .detail = joined(type->name, number(request.points)),
                          .previous = page,
                          .confirmed = {},
                          .false_report = {},
                          .warning = {}});
        } else {
            const auto choices = options(page, target);
            const auto chosen =
                std::ranges::find(choices, actor, [](const auto& item) { return item.person->id; });
            if (chosen != choices.end()) {
                set_proposal({.request = chosen->control->request,
                              .person = person_name(*chosen->person),
                              .subject = target && page != "create" ? target->kind : "",
                              .detail = sheet.fields["choice_score"],
                              .previous = page,
                              .confirmed = {},
                              .false_report = {},
                              .warning = {}});
            }
        }
    }

    void start_report(const PlotView& target) {
        const auto& report = *target.denounce;
        if (report.pending) {
            present("reports");
        } else if (report.send) {
            set_proposal({.request = report.send->request,
                          .person = report.accused_name,
                          .subject = target.kind,
                          .detail = report.accused_name,
                          .previous = "overview",
                          .confirmed = report.confirmed,
                          .false_report = report.false_report,
                          .warning = report.participation_warning});
        }
    }

    void choose(std::string_view verb) {
        const auto key = verb.substr(verb.find(':') + 1);
        if (verb.starts_with("plot:")) {
            const auto found = std::ranges::find_if(
                view.plots, [&](const auto& target) { return std::to_string(target.id) == key; });
            if (found != view.plots.end()) {
                plot_id = found->id;
                present("overview");
            }
        } else if (verb.starts_with("outcome:")) {
            const auto found = std::ranges::find_if(
                view.outcomes, [&](const auto& outcome) { return std::to_string(outcome.sequence) == key; });
            if (found != view.outcomes.end()) {
                review_plot(found->plot);
            }
        } else if (verb.starts_with("kind:")) {
            const auto found = std::ranges::find(kinds, key, &Record::key);
            if (found != kinds.end()) {
                unsigned slot = 0;
                const auto parsed = std::from_chars(key.data(), key.data() + key.size(), slot);
                if (parsed.ec == std::errc{} && slot < kKinds.size()) {
                    kind = static_cast<std::uint8_t>(slot);
                    present("contribute");
                }
            }
        } else if (verb.starts_with("actor:")) {
            const auto& active = sheet.page == "contribute" ? actors : rows;
            if (std::ranges::find(active, key, &Record::key) != active.end()) {
                std::uint32_t id = 0;
                const auto parsed = std::from_chars(key.data(), key.data() + key.size(), id);
                if (parsed.ec == std::errc{} && parsed.ptr == key.data() + key.size()) {
                    actor = FamilyId(id);
                    refresh();
                }
            }
        }
    }

    void open_option(std::string_view verb) {
        if ((verb == "create" && can_create) || (verb == "join" && has_join) ||
            (verb == "invite" && has_invite) || (verb == "leave" && has_leave)) {
            actor = {};
            present(std::string(verb));
        } else if (verb == "contribute" && has_contribute) {
            actor = {};
            kind = 0;
            points = "1";
            present("contribute");
        } else if (verb == "risk" && has_detection) {
            present("risk");
        } else if (verb == "denounce" && has_report) {
            start_report(*plot(plot_id));
        } else if (verb == "coup" && can_coup) {
            review_plot(plot_id);
        }
    }

    void act(std::string_view verb) {
        if (sheet.page.empty() || sheet.busy || dispatching) {
            return;
        }
        if (verb == "close") {
            close();
        } else if (verb == "escape" || verb == "back") {
            back();
        } else if (sheet.page == "confirm") {
            if (verb == "confirm") {
                confirm();
            }
        } else if (sheet.page == "overview" && verb == "realm") {
            transfer(realm);
        } else if (sheet.page == "overview" && verb == "throne") {
            transfer(throne);
        } else if (available && sheet.page == "overview") {
            if (verb == "list" || verb == "reports") {
                present(std::string(verb));
            } else {
                open_option(verb);
            }
        } else if (verb == "prepare" && (picker_page(sheet.page) || sheet.page == "contribute")) {
            start_selected();
        } else if (sheet.page == "contribute" && (verb == "less" || verb == "more")) {
            const int count = selected_points().value_or(1);
            points = std::to_string(std::clamp(count + (verb == "more" ? 1 : -1),
                                               1,
                                               static_cast<int>(std::numeric_limits<std::int16_t>::max())));
            present("contribute");
        } else if ((sheet.page == "list" && verb.starts_with("plot:")) ||
                   (sheet.page == "reports" && verb.starts_with("outcome:")) ||
                   (picker_page(sheet.page) && verb.starts_with("actor:")) ||
                   (sheet.page == "contribute" &&
                    (verb.starts_with("actor:") || verb.starts_with("kind:")))) {
            choose(verb);
        }
    }

    void move_focus(Rml::Event& event,
                    const std::vector<Record>& items,
                    std::string_view id,
                    std::string_view prefix,
                    std::string_view pick,
                    bool previous) {
        if (!id.starts_with(prefix) || items.empty()) {
            return;
        }
        const auto from = std::ranges::find(items, id.substr(prefix.size()), &Record::key);
        if (from == items.end()) {
            return;
        }
        const auto length = static_cast<std::ptrdiff_t>(items.size());
        const auto offset = (from - items.begin() + (previous ? length - 1 : 1)) % length;
        const auto key = items[static_cast<std::size_t>(offset)].key;
        if (!pick.empty()) {
            choose(std::string(pick) + key);
        }
        if (auto* element = sheet.document()->GetElementById(std::string(prefix) + key)) {
            element->Focus();
            auto* parent = element->GetParentNode();
            const auto top = element->GetAbsoluteTop() - parent->GetAbsoluteTop();
            const auto bottom = top + element->GetOffsetHeight() - parent->GetClientHeight();
            if (top < 0 || bottom > 0) {
                parent->SetScrollTop(parent->GetScrollTop() + (top < 0 ? top : bottom));
            }
        }
        event.StopPropagation();
    }

    void navigate(Rml::Event& event) {
        using K = Rml::Input::KeyIdentifier;
        const auto key = static_cast<K>(event.GetParameter<int>("key_identifier", 0));
        if (key == K::KI_ESCAPE) {
            event.StopPropagation();
            act("back");
            return;
        }
        const auto* focus = sheet.context->GetFocusElement();
        if (sheet.busy || !focus) {
            return;
        }
        const std::string_view id = focus->GetId();
        if (sheet.page == "contribute" && (key == K::KI_LEFT || key == K::KI_RIGHT)) {
            move_focus(event, kinds, id, "plots-kind-", "kind:", key == K::KI_LEFT);
        } else if (key == K::KI_UP || key == K::KI_DOWN) {
            const bool up = key == K::KI_UP;
            if (sheet.page == "contribute") {
                move_focus(event, actors, id, "plots-contributor-", "actor:", up);
            } else if (sheet.page == "list") {
                move_focus(event, rows, id, "plots-entry-", "", up);
            } else if (picker_page(sheet.page)) {
                move_focus(event, rows, id, "plots-choice-", "actor:", up);
            } else if (sheet.page == "reports") {
                move_focus(event, outcomes, id, "plots-outcome-", "", up);
            }
        }
    }
};

PlotsWindow::PlotsWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
PlotsWindow::~PlotsWindow() = default;

core::Result<std::unique_ptr<PlotsWindow>> PlotsWindow::create(engine::UiContext& ui,
                                                               const std::filesystem::path& path,
                                                               const std::filesystem::path& icons,
                                                               const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<PlotsWindow>>;
    auto impl = std::make_unique<Impl>();
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "plots_window",
                          {"art",
                           "decor",
                           "section",
                           "heading",
                           "subtitle",
                           "empty_heading",
                           "create_reason",
                           "plot_access",
                           "plot_kind",
                           "plot_state",
                           "plot_candidate",
                           "plot_organizer",
                           "initials",
                           "window_note",
                           "coup_reason",
                           "list_label",
                           "choice_warning",
                           "choice_name",
                           "choice_score",
                           "choice_reason",
                           "choice_empty",
                           "quote_actor",
                           "quote_reason",
                           "quote_cost",
                           "already_value",
                           "detection_chance",
                           "plan_name",
                           "plan_subtitle",
                           "plan_effect",
                           "plan_price",
                           "report_confirmed",
                           "report_false",
                           "plan_warning",
                           "plan_risk",
                           "confirm_reason",
                           "alert",
                           "result",
                           "close",
                           "close_symbol",
                           "throne",
                           "realm",
                           "unavailable",
                           "empty_hint",
                           "list",
                           "reports",
                           "create",
                           "join_plot",
                           "invite",
                           "leave",
                           "contribute",
                           "denounce",
                           "review",
                           "record",
                           "plot_candidate_label",
                           "organizer_label",
                           "members_label",
                           "detection",
                           "detection_value",
                           "amount_label",
                           "less",
                           "more",
                           "cost",
                           "already_contributed",
                           "preview",
                           "conditions",
                           "back",
                           "cancel",
                           "confirm",
                           "confirmed",
                           "false_report",
                           "report_send",
                           "pending_label",
                           "verdicts_label",
                           "outcomes_label",
                           "reports_empty",
                           "no_factors",
                           "window_label"},
                          *impl)) {
        return Result::err({108, "cannot load plots window"});
    }
    auto& f = impl->sheet.fields;
    f["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    f["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    for (const auto key : {"close",
                           "close_symbol",
                           "throne",
                           "realm",
                           "unavailable",
                           "empty_hint",
                           "list",
                           "reports",
                           "create",
                           "join_plot",
                           "invite",
                           "leave",
                           "contribute",
                           "denounce",
                           "review",
                           "record",
                           "organizer_label",
                           "detection",
                           "detection_value",
                           "less",
                           "more",
                           "cost",
                           "already_contributed",
                           "preview",
                           "conditions",
                           "back",
                           "cancel",
                           "confirm",
                           "confirmed",
                           "false_report",
                           "report_send",
                           "reports_empty",
                           "no_factors",
                           "window_label"}) {
        f[key] = impl->text(key);
    }
    f["plot_candidate_label"] = impl->text("plot_candidate");
    f["members_label"] = impl->text("members");
    f["amount_label"] = impl->text("amount");
    f["pending_label"] = impl->text("pending");
    f["verdicts_label"] = impl->text("verdicts");
    f["outcomes_label"] = impl->text("outcomes");
    return Result::ok(std::unique_ptr<PlotsWindow>(new PlotsWindow(std::move(impl))));
}

void PlotsWindow::update(const PlotListView& view) {
    impl_->view = view;
    impl_->refresh();
}

void PlotsWindow::action_finished(bool accepted) {
    impl_->finish(accepted);
}

void PlotsWindow::show(bool show_window) {
    if (!show_window) {
        impl_->hide();
    } else if (!visible()) {
        impl_->present("overview");
    }
}

bool PlotsWindow::visible() const {
    return !impl_->sheet.page.empty();
}

const Explanation* PlotsWindow::tooltip(std::string_view key) const {
    const auto* doc = document();
    if (!doc || !doc->IsVisible() || impl_->sheet.page != "invite" || !impl_->view.available ||
        !key.starts_with("plots.invite."))
        return nullptr;
    const auto* plot = impl_->plot(impl_->plot_id);
    if (!plot || plot->access != PlotAccess::Organizer)
        return nullptr;
    for (const auto& invitation : plot->invitations) {
        const auto& request = invitation.invite.request;
        if (invite_key(plot->id, invitation.character.house) != key ||
            request.action != CrisisAction::Invite || request.plot != plot->id ||
            request.person != invitation.character.id || request.house != invitation.character.house ||
            invitation.decision.label.empty())
            continue;
        const auto shown = std::ranges::find(impl_->rows, key, &Record::tip);
        if (shown != impl_->rows.end() && shown->key == member_key(invitation.character.id))
            return &invitation.decision;
    }
    return nullptr;
}

Rml::ElementDocument* PlotsWindow::document() const {
    return impl_->sheet.document();
}

void PlotsWindow::set_action_handler(Submit handler) {
    impl_->submit = std::move(handler);
    impl_->refresh();
}

void PlotsWindow::set_quote_handler(Quote handler) {
    impl_->quote = std::move(handler);
    impl_->refresh();
}

void PlotsWindow::set_close_handler(std::function<void()> handler) {
    impl_->closed = std::move(handler);
}

void PlotsWindow::set_realm_handler(std::function<void()> handler) {
    impl_->realm = std::move(handler);
    impl_->refresh();
}

void PlotsWindow::set_throne_handler(std::function<void()> handler) {
    impl_->throne = std::move(handler);
    impl_->refresh();
}

void PlotsWindow::set_coup_handler(std::function<void(std::uint32_t)> handler) {
    impl_->coup = std::move(handler);
    impl_->refresh();
}

}  // namespace pat::ui
