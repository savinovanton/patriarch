#include "pat/ui/realm_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <numeric>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {

using loc::Arg;

struct Row {
    std::string label, note, value;
    bool warning = false;
    bool active = false;
    std::string indent = "0dp";
};

constexpr std::array<std::string_view, 4> kPhaseNames{"crisis.phase.smoulder.name",
                                                      "crisis.phase.unrest.name",
                                                      "crisis.phase.plots.name",
                                                      "crisis.phase.coup_window.name"};

}  // namespace

struct RealmWindow::Impl {
    detail::ReviewSheet sheet;
    RealmStateView view;
    std::vector<Row> components, conditions, projects, warnings, metrics, factors, upkeep_rows;
    std::function<void()> closed, throne, plots;
    std::function<void(std::uint32_t)> coup;
    bool available = false;
    bool can_throne = false;
    bool can_plots = false;
    bool can_coup = false;
    bool unstable = false;
    bool component_negative = false;
    bool dropping = false;
    bool window_open = false;
    bool has_suspicion = false;
    bool has_warnings = false;
    bool has_projects = false;
    bool project_assigned = false;
    bool has_factors = false;
    bool has_upkeep = false;
    std::size_t component = 0;
    std::size_t project = 0;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<Row>()) {
            row.RegisterMember("label", &Row::label);
            row.RegisterMember("note", &Row::note);
            row.RegisterMember("value", &Row::value);
            row.RegisterMember("warning", &Row::warning);
            row.RegisterMember("active", &Row::active);
            row.RegisterMember("indent", &Row::indent);
        }
        ctor.RegisterArray<std::vector<Row>>();
        ctor.Bind("components", &components);
        ctor.Bind("conditions", &conditions);
        ctor.Bind("projects", &projects);
        ctor.Bind("warnings", &warnings);
        ctor.Bind("metrics", &metrics);
        ctor.Bind("factors", &factors);
        ctor.Bind("upkeep_rows", &upkeep_rows);
        ctor.Bind("available", &available);
        ctor.Bind("can_throne", &can_throne);
        ctor.Bind("can_plots", &can_plots);
        ctor.Bind("can_coup", &can_coup);
        ctor.Bind("unstable", &unstable);
        ctor.Bind("component_negative", &component_negative);
        ctor.Bind("dropping", &dropping);
        ctor.Bind("window_open", &window_open);
        ctor.Bind("has_suspicion", &has_suspicion);
        ctor.Bind("has_warnings", &has_warnings);
        ctor.Bind("has_projects", &has_projects);
        ctor.Bind("project_assigned", &project_assigned);
        ctor.Bind("has_factors", &has_factors);
        ctor.Bind("has_upkeep", &has_upkeep);
        ctor.BindEventCallback("inspect",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (available && sheet.page == "overview" && !args.empty()) {
                                       const auto index = static_cast<std::size_t>(args.front().Get<int>());
                                       if (index < view.components.size()) {
                                           component = index;
                                           present("component");
                                       }
                                   }
                               });
        ctor.BindEventCallback("select_project",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (available && sheet.page == "agenda" && !args.empty()) {
                                       const auto index = static_cast<std::size_t>(args.front().Get<int>());
                                       if (index < view.agenda.size()) {
                                           project = index;
                                           present("agenda");
                                       }
                                   }
                               });
        ctor.BindEventCallback(
            "navigate",
            [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { navigate(event); });
    }

    std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.realm_window." + std::string(key), args);
    }

    std::string amount(std::int64_t value) const { return format_hundredths(*sheet.loc, value); }

    std::string signed_amount(std::int64_t value) const {
        if (value % 100 == 0) {
            return format_delta(*sheet.loc, value / 100);
        }
        auto decimal = format_hundredths(*sheet.loc, value, HundredthsStyle::TwoDigits);
        if (value > 0) {
            decimal.insert(0, "+");
        }
        return decimal;
    }

    std::string phase_name(std::uint8_t number) const {
        if (number == view.phase && !view.phase_name.empty()) {
            return view.phase_name;
        }
        if (number < kPhaseNames.size()) {
            return sheet.loc->format(kPhaseNames[number]);
        }
        return {};
    }

    std::string phase_label(std::uint8_t number) const {
        return text("phase_number", {Arg("n", number), Arg("name", phase_name(number))});
    }

    static void flatten(std::vector<Row>& rows, const Explanation& tree) {
        rows.clear();
        const auto add_note = [&](const std::string& note) {
            if (!note.empty()) {
                rows.push_back({{}, note, {}});
            }
        };
        add_note(tree.note);
        for (const auto& line : tree.lines) {
            add_note(line);
        }
        detail::visit_explanation_terms(tree, [&](const Explanation& term, int depth) {
            rows.push_back({term.label,
                            term.note,
                            term.value,
                            term.tone == TipTone::Warning,
                            false,
                            std::to_string(depth * 22) + "dp"});
        });
        if (!tree.total_label.empty() && !tree.value.empty()) {
            rows.push_back({tree.total_label, {}, tree.value, false, true});
        }
        add_note(tree.footer);
    }

    void overview() {
        auto& f = sheet.fields;
        f["heading"] = text("title");
        f["subtitle"] = text("overview_intro");
        f["stability"] = amount(view.stability_x100);
        f["stability_width"] = format_hundredths(std::clamp(view.stability_x100, 0, 10'000)) + "%";
        f["delta"] = text("monthly", {Arg("value", signed_amount(view.delta_month_x100))});
        f["band"] = view.band_name;
        f["phase_value"] = phase_label(view.phase);
        f["phase_hint"] = view.phase_hint;
        f["recalc_value"] = view.next_recalc;
        components.clear();
        for (const auto& item : view.components) {
            components.push_back({item.label,
                                  item.reason,
                                  signed_amount(item.contribution_x100),
                                  item.contribution_x100 < 0,
                                  item.contribution_x100 > 0});
        }
        const auto sum = std::accumulate(
            view.components.begin(),
            view.components.end(),
            std::int64_t{0},
            [](std::int64_t running, const auto& item) { return running + item.contribution_x100; });
        f["math_value"] = text("math",
                               {Arg("base", amount(view.base_x100)),
                                Arg("sum", signed_amount(sum)),
                                Arg("legacy", signed_amount(view.legacy_x100)),
                                Arg("clamp", signed_amount(view.clamp_x100)),
                                Arg("total", amount(view.stability_x100))});
    }

    void inspect() {
        auto& f = sheet.fields;
        const auto& item = view.components[component];
        f["heading"] = item.label;
        f["subtitle"] = item.reason;
        f["component_actual"] = signed_amount(item.contribution_x100);
        component_negative = item.contribution_x100 < 0;
        f["component_hint"] = view.band_hint;
        const auto percent = sheet.loc->format(
            "ui.fmt.percent", {Arg("value", amount(static_cast<std::int64_t>(item.weight_pm) * 10))});
        metrics = {
            {text("current_input"), {}, item.input_x100 ? signed_amount(*item.input_x100) : text("no_input")},
            {text("target"), {}, signed_amount(item.target_x100)},
            {text("weight"), {}, percent}};
        flatten(factors, item.input);
        has_factors = !factors.empty();
    }

    void phase() {
        auto& f = sheet.fields;
        f["heading"] = text("phases");
        f["subtitle"] = text("phase_intro");
        f["phase_value"] = phase_label(view.phase);
        f["phase_hint"] = view.phase_hint;
        f["window_state"] = sheet.loc->format(view.window_open ? "ui.crisis.plots.window.open"
                                                               : "ui.crisis.plots.window.closed");
        f["emperor_name"] =
            view.emperor.name.empty() ? sheet.loc->format("ui.crisis.realm.vacant") : view.emperor.name;
        f["emperor_house"] = view.emperor.house_name;
        f["emperor_health"] = view.emperor.id.valid() ? view.health : "";
        f["emperor_authority"] = view.emperor.id.valid() ? amount(view.authority_x100) : "";
        f["emperor_protection"] = view.protected_now && !view.protected_until.empty()
                                      ? text("protected", {Arg("date", view.protected_until)})
                                      : "";
        metrics = {{text("duration"), {}, text("days", {Arg("n", view.days_in_phase)})},
                   {text("max_phase"), {}, phase_label(view.max_phase)},
                   {text("recalc"), {}, view.next_recalc}};
        conditions.clear();
        for (const auto& item : view.conditions) {
            const auto state = sheet.loc->format(item.met ? "ui.crisis.realm.yes" : "ui.crisis.realm.no");
            conditions.push_back({item.label, item.value == state ? "" : item.value, state, item.met, false});
        }
    }

    void agenda() {
        if (has_projects && view.agenda[project].name.empty()) {
            const auto first =
                std::ranges::find_if(view.agenda, [](const auto& item) { return !item.name.empty(); });
            project = static_cast<std::size_t>(first - view.agenda.begin());
        }
        auto& f = sheet.fields;
        f["heading"] = text("agenda");
        f["subtitle"] = text("agenda_intro");
        projects.clear();
        for (std::size_t i = 0; i < view.agenda.size(); ++i) {
            const auto& item = view.agenda[i];
            projects.push_back({item.name,
                                text(item.assigned && item.level > 0 ? "project_status" : "project_idle"),
                                {},
                                false,
                                i == project});
        }
        const auto& item = view.agenda[project];
        f["project_name"] = item.name;
        f["project_desc"] = item.description;
        project_assigned = item.assigned;
        metrics = {{text("project_level"), {}, format_number(*sheet.loc, item.level)},
                   {text("project_months"),
                    {},
                    item.months == 0 ? text("project_first_month")
                                     : text("project_month_count", {Arg("n", item.months)})},
                   {text("project_cost"),
                    {},
                    format_hundredths(*sheet.loc, item.upkeep_kop, HundredthsStyle::Roubles)}};
        flatten(factors, item.factors);
        flatten(upkeep_rows, item.upkeep);
        has_factors = !factors.empty();
        has_upkeep = !upkeep_rows.empty();
    }

    void review_warnings() {
        auto& f = sheet.fields;
        f["heading"] = text("warnings");
        f["subtitle"] = text("warnings_intro");
        warnings.clear();
        for (const auto& item : view.warnings) {
            warnings.push_back({item.text, {}, {}, item.urgent, false});
        }
        has_warnings = !warnings.empty();
        has_suspicion = view.my_suspicion.has_value();
        if (view.my_suspicion) {
            const auto& suspicion = *view.my_suspicion;
            f["suspicion_value"] = amount(suspicion.value_x100);
            f["suspicion_band"] = suspicion.band_name;
            f["suspicion_monthly"] =
                suspicion.monthly_delta_x100 ? signed_amount(*suspicion.monthly_delta_x100) : "";
            flatten(factors, suspicion.monthly);
            has_factors = !factors.empty();
        }
    }

    void present(std::string page) {
        available = view.available;
        can_throne = available && view.can_open_throne && bool(throne);
        can_plots = available && view.can_open_plots && bool(plots);
        can_coup = available && view.ready_coup != 0 && bool(coup);
        unstable = view.band >= 2;
        dropping = view.delta_month_x100 < 0;
        window_open = view.window_open;
        has_projects = std::ranges::any_of(view.agenda, [](const auto& item) { return !item.name.empty(); });
        auto& f = sheet.fields;
        f["initials"] = monogram(view.emperor.name);
        if (!available) {
            f["heading"] = text("title");
            f["subtitle"].clear();
            page = "overview";
        } else if (page == "component") {
            inspect();
        } else if (page == "phase") {
            phase();
        } else if (page == "agenda") {
            agenda();
        } else if (page == "warnings") {
            review_warnings();
        } else {
            overview();
        }
        sheet.present(page);
    }

    void refresh() {
        if (!sheet.page.empty()) {
            present(sheet.page);
        }
    }

    void close() {
        sheet.present("");
        if (auto handler = closed) {
            handler();
        }
    }

    void transfer(std::function<void()> handler) {
        if (handler) {
            sheet.present("");
            handler();
        }
    }

    void act(std::string_view verb) {
        if (sheet.page.empty()) {
            return;
        }
        if (verb == "close" || ((verb == "back" || verb == "escape") && sheet.page == "overview")) {
            close();
        } else if (verb == "back" || verb == "escape") {
            present("overview");
        } else if (available && (verb == "phase" || verb == "agenda" || verb == "warnings")) {
            present(std::string(verb));
        } else if (verb == "throne" && can_throne) {
            transfer(throne);
        } else if (verb == "plots" && can_plots) {
            transfer(plots);
        } else if (verb == "coup" && can_coup) {
            const auto plot = view.ready_coup;
            auto handler = coup;
            sheet.present("");
            handler(plot);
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
        if (!available || (key != K::KI_UP && key != K::KI_DOWN)) {
            return;
        }
        const auto* focus = sheet.context->GetFocusElement();
        if (!focus) {
            return;
        }
        const std::string_view id = focus->GetId();
        if (sheet.page == "overview" && id.starts_with("realm-component-")) {
            move_focus(event, id, "realm-component-", components.size(), key == K::KI_UP);
        } else if (sheet.page == "agenda" && id.starts_with("realm-project-")) {
            move_focus(event, id, "realm-project-", projects.size(), key == K::KI_UP);
        }
    }

    void move_focus(
        Rml::Event& event, std::string_view id, std::string_view prefix, std::size_t count, bool up) const {
        for (std::size_t index = 0; index < count; ++index) {
            if (id == std::string(prefix) + std::to_string(index)) {
                const auto next = (index + (up ? count - 1 : 1)) % count;
                if (auto* element =
                        sheet.document()->GetElementById(std::string(prefix) + std::to_string(next))) {
                    element->Focus();
                    event.StopPropagation();
                }
                return;
            }
        }
    }
};

RealmWindow::RealmWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
RealmWindow::~RealmWindow() = default;

core::Result<std::unique_ptr<RealmWindow>> RealmWindow::create(engine::UiContext& ui,
                                                               const std::filesystem::path& path,
                                                               const std::filesystem::path& icons,
                                                               const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<RealmWindow>>;
    auto impl = std::make_unique<Impl>();
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "realm_window",
                          {"art",
                           "decor",
                           "initials",
                           "heading",
                           "subtitle",
                           "stability",
                           "stability_width",
                           "delta",
                           "band",
                           "phase_value",
                           "phase_hint",
                           "recalc_value",
                           "math_value",
                           "component_actual",
                           "component_hint",
                           "window_state",
                           "emperor_name",
                           "emperor_house",
                           "emperor_health",
                           "emperor_authority",
                           "emperor_protection",
                           "project_name",
                           "project_desc",
                           "suspicion_value",
                           "suspicion_band",
                           "suspicion_monthly",
                           "caption",
                           "close",
                           "close_symbol",
                           "unavailable",
                           "stability_label",
                           "phase_label",
                           "recalc",
                           "component_label",
                           "contribution_label",
                           "parts",
                           "actual",
                           "no_terms",
                           "component_detail",
                           "conditions_label",
                           "emperor",
                           "authority",
                           "project_factors",
                           "project_upkeep",
                           "no_projects",
                           "no_warnings",
                           "suspicion",
                           "suspicion_delta",
                           "suspicion_hidden",
                           "back",
                           "throne",
                           "plots",
                           "phases",
                           "agenda",
                           "warnings_label",
                           "coup_label"},
                          *impl)) {
        return Result::err({106, "cannot load realm window"});
    }
    auto& f = impl->sheet.fields;
    f["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    f["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    for (const auto key : {"caption",
                           "close",
                           "close_symbol",
                           "unavailable",
                           "stability_label",
                           "phase_label",
                           "recalc",
                           "component_label",
                           "contribution_label",
                           "parts",
                           "actual",
                           "no_terms",
                           "component_detail",
                           "emperor",
                           "authority",
                           "project_factors",
                           "project_upkeep",
                           "no_projects",
                           "no_warnings",
                           "suspicion",
                           "suspicion_delta",
                           "suspicion_hidden",
                           "back",
                           "throne",
                           "plots",
                           "phases",
                           "agenda"}) {
        f[key] = impl->text(key);
    }
    f["conditions_label"] = impl->text("conditions");
    f["warnings_label"] = impl->text("warnings");
    f["coup_label"] = impl->text("coup");
    return Result::ok(std::unique_ptr<RealmWindow>(new RealmWindow(std::move(impl))));
}

void RealmWindow::update(const RealmStateView& view) {
    impl_->view = view;
    impl_->refresh();
}

void RealmWindow::show(bool show_window) {
    if (!show_window) {
        impl_->sheet.present("");
    } else if (!visible()) {
        impl_->present("overview");
    }
}

bool RealmWindow::visible() const {
    return !impl_->sheet.page.empty();
}

Rml::ElementDocument* RealmWindow::document() const {
    return impl_->sheet.document();
}

void RealmWindow::set_close_handler(std::function<void()> handler) {
    impl_->closed = std::move(handler);
}

void RealmWindow::set_throne_handler(std::function<void()> handler) {
    impl_->throne = std::move(handler);
    impl_->refresh();
}

void RealmWindow::set_plots_handler(std::function<void()> handler) {
    impl_->plots = std::move(handler);
    impl_->refresh();
}

void RealmWindow::set_coup_handler(std::function<void(std::uint32_t)> handler) {
    impl_->coup = std::move(handler);
    impl_->refresh();
}

}  // namespace pat::ui
