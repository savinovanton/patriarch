#include "pat/ui/summary_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {

using loc::Arg;

enum class Tab { Score, Chronicle, Decisions };
constexpr auto kTabs = std::to_array<std::string_view>({"tab-score", "tab-chronicle", "tab-decisions"});
constexpr double kPlotWidth = 1008.0;
constexpr double kPlotHeight = 108.0;
constexpr double kPlotHeightWithLegend = 87.0;

struct TextRow {
    int index = 0;
    std::string label;
    std::string value;
    std::string note;
};

struct PlotMark {
    std::string left;
    std::string width;
    std::string height;
    std::string color;
    bool player = false;
    int series = 0;
};

struct PlotYear {
    int index = 0;
    std::string left;
    std::string width;
    std::string label;
};

struct LegendRow {
    int index = 0;
    std::string label;
    std::string color;
    bool player = false;
};

std::string pixels(double size) {
    return std::format("{:.3f}dp", size);
}

std::string line_color(const FinalScoreLine& line) {
    if (line.player || line.color == 0) {
        return {};  // Theme colours for the player and for houses without a map colour.
    }
    return std::format(
        "#{:02x}{:02x}{:02x}", line.color & 255U, (line.color >> 8U) & 255U, (line.color >> 16U) & 255U);
}

struct OutcomeText {
    std::string_view caption;
    std::string_view title;
};

OutcomeText outcome_text(FinalOutcome outcome) {
    switch (outcome) {
        case FinalOutcome::Victory:
            return {"ui.summary.caption.victory", "ui.campaign.final.victory"};
        case FinalOutcome::Defeat:
            return {"ui.summary.caption.defeat", "ui.campaign.final.defeat"};
        case FinalOutcome::TimeLimit:
            return {"ui.summary.caption.time_limit", "ui.campaign.final.time_limit"};
        case FinalOutcome::Sandbox:
            return {"ui.summary.caption.sandbox", "ui.campaign.final.sandbox"};
        case FinalOutcome::None:
            return {};
    }
    return {};
}

}  // namespace

struct SummaryWindow::Impl : detail::ReviewSheet {
    FinalScreenView snapshot;
    std::function<void(SummaryAction)> handler;
    Tab tab = Tab::Score;
    int tab_index = 0;
    int opened_record = -1;
    int year_selected = -1;
    int series_selected = -1;
    int rev = 0;
    bool defeat = false;
    bool can_continue = false;
    bool graph_available = false;
    bool show_legend = false;
    bool chronicle_empty = true;
    bool decisions_empty = true;
    std::string focus;
    std::vector<TextRow> score;
    std::vector<TextRow> heads;
    std::vector<TextRow> chronicle;
    std::vector<TextRow> decisions;
    std::vector<TextRow> metrics;
    std::vector<int> years;
    std::vector<PlotMark> bars;
    std::vector<PlotYear> plot_years;
    std::vector<LegendRow> legend;

    ~Impl() { unload(); }

    std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return loc->format(key, args);
    }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<TextRow>()) {
            row.RegisterMember("index", &TextRow::index);
            row.RegisterMember("label", &TextRow::label);
            row.RegisterMember("value", &TextRow::value);
            row.RegisterMember("note", &TextRow::note);
        }
        if (auto bar = ctor.RegisterStruct<PlotMark>()) {
            bar.RegisterMember("left", &PlotMark::left);
            bar.RegisterMember("width", &PlotMark::width);
            bar.RegisterMember("height", &PlotMark::height);
            bar.RegisterMember("color", &PlotMark::color);
            bar.RegisterMember("player", &PlotMark::player);
            bar.RegisterMember("series", &PlotMark::series);
        }
        if (auto year = ctor.RegisterStruct<PlotYear>()) {
            year.RegisterMember("index", &PlotYear::index);
            year.RegisterMember("left", &PlotYear::left);
            year.RegisterMember("width", &PlotYear::width);
            year.RegisterMember("label", &PlotYear::label);
        }
        if (auto row = ctor.RegisterStruct<LegendRow>()) {
            row.RegisterMember("index", &LegendRow::index);
            row.RegisterMember("label", &LegendRow::label);
            row.RegisterMember("color", &LegendRow::color);
            row.RegisterMember("player", &LegendRow::player);
        }
        ctor.RegisterArray<std::vector<TextRow>>();
        ctor.RegisterArray<std::vector<PlotMark>>();
        ctor.RegisterArray<std::vector<PlotYear>>();
        ctor.RegisterArray<std::vector<LegendRow>>();
        ctor.Bind("tab", &tab_index);
        ctor.Bind("record", &opened_record);
        ctor.Bind("rev", &rev);
        ctor.Bind("defeat", &defeat);
        ctor.Bind("can_continue", &can_continue);
        ctor.Bind("graph_available", &graph_available);
        ctor.Bind("show_legend", &show_legend);
        ctor.Bind("chronicle_empty", &chronicle_empty);
        ctor.Bind("decisions_empty", &decisions_empty);
        ctor.Bind("score", &score);
        ctor.Bind("heads", &heads);
        ctor.Bind("chronicle", &chronicle);
        ctor.Bind("decisions", &decisions);
        ctor.Bind("metrics", &metrics);
        ctor.Bind("bars", &bars);
        ctor.Bind("years", &plot_years);
        ctor.Bind("legend", &legend);
        ctor.Bind("year_selected", &year_selected);
        ctor.Bind("series_selected", &series_selected);
        ctor.RegisterTransformFunc("summary_tr", [this](const Rml::VariantList& args) -> Rml::Variant {
            return Rml::Variant(args.size() > 1 ? text(args[1].Get<Rml::String>()) : std::string{});
        });
        ctor.BindEventCallback("tab_pick",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (!args.empty()) {
                                       select_tab(args.front().Get<int>());
                                   }
                               });
        ctor.BindEventCallback("year_pick",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (!args.empty()) {
                                       select_year(args.front().Get<int>());
                                   }
                               });
        ctor.BindEventCallback("series_pick",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (!args.empty()) {
                                       select_series(args.front().Get<int>());
                                   }
                               });
        ctor.BindEventCallback("record_pick",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (!args.empty()) {
                                       open_record(args.front().Get<int>());
                                   }
                               });
        ctor.BindEventCallback(
            "navigate",
            [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { navigate(event); });
    }

    std::string point_label(const FinalScorePoint& point) const {
        return text("ui.summary.graph_point", {Arg("year", point.year), Arg("score", point.score)});
    }

    const FinalScorePoint* point_at(const FinalScoreLine& line, int year) const {
        const auto found = std::ranges::find(line.points, year, &FinalScorePoint::year);
        return found == line.points.end() ? nullptr : &*found;
    }

    void build_chart() {
        plot_years.clear();
        bars.clear();
        graph_available = !years.empty();
        show_legend = graph_available && snapshot.graph.size() > 1;
        if (!graph_available) {
            fields["plot_detail"].clear();
            fields["first_year"].clear();
            fields["last_year"].clear();
            return;
        }
        const auto count = snapshot.graph.size();
        const double slot = kPlotWidth / static_cast<double>(years.size());
        const double width = slot * 0.87 / static_cast<double>(count);
        const double height = count > 1 ? kPlotHeightWithLegend : kPlotHeight;
        std::int32_t maximum = 1;
        for (const auto& line : snapshot.graph) {
            for (const auto& point : line.points) {
                maximum = std::max(maximum, point.score);
            }
        }
        for (std::size_t i = 0; i < years.size(); ++i) {
            plot_years.push_back({static_cast<int>(i),
                                  pixels(slot * static_cast<double>(i)),
                                  pixels(slot),
                                  text("ui.summary.year", {Arg("year", years[i])})});
        }
        for (std::size_t i = 0; i < count; ++i) {
            const auto& line = snapshot.graph[i];
            const auto color = line_color(line);

            for (std::size_t y = 0; y < years.size(); ++y) {
                if (const auto* point = point_at(line, years[y])) {
                    const double left =
                        slot * (static_cast<double>(y) + 0.065) + width * static_cast<double>(i);
                    const double amount = static_cast<double>(std::max(0, point->score)) / maximum;
                    bars.push_back({pixels(left),
                                    pixels(std::max(1.0, width - (count > 1 ? 1.0 : 0.0))),
                                    pixels(std::max(2.0, amount * height)),
                                    color,
                                    line.player,
                                    static_cast<int>(i)});
                }
            }
        }
        fields["first_year"] = text("ui.summary.year", {Arg("year", years.front())});
        fields["last_year"] =
            years.size() > 1 ? text("ui.summary.year", {Arg("year", years.back())}) : std::string{};
    }

    void update_plot_labels() {
        legend.clear();
        if (!graph_available) {
            return;
        }
        const auto selected_year = years[static_cast<std::size_t>(year_selected)];
        std::size_t player = 0;
        for (std::size_t i = 0; i < snapshot.graph.size(); ++i) {
            const auto& line = snapshot.graph[i];
            if (line.player) {
                player = i;
            }
            if (show_legend) {
                const auto* point = point_at(line, selected_year);
                const auto value =
                    point ? text("ui.fmt.number", {Arg("n", point->score)}) : text("ui.menu.load.unknown");
                legend.push_back(
                    {static_cast<int>(i),
                     text("ui.summary.graph_legend", {Arg("house", line.house), Arg("score", value)}),
                     line_color(line),
                     line.player});
            }
        }
        const auto series = series_selected >= 0 ? static_cast<std::size_t>(series_selected) : player;
        if (const auto* point = point_at(snapshot.graph[series], selected_year)) {
            fields["plot_detail"] = point_label(*point);
        } else {
            fields["plot_detail"] = text("ui.summary.year", {Arg("year", selected_year)});
        }
        model.DirtyVariable("year_selected");
        model.DirtyVariable("series_selected");
        model.DirtyVariable("legend");
        model.DirtyVariable("plot_detail");
    }

    std::string metric_label(const FinalDecisionMetric& metric) const {
        return metric.after.empty() ? text("ui.summary.metric_recorded",
                                           {Arg("label", metric.label), Arg("before", metric.before)})
                                    : text("ui.summary.decision_metric",
                                           {Arg("label", metric.label),
                                            Arg("before", metric.before),
                                            Arg("after", metric.after)});
    }

    void project() {
        defeat = snapshot.outcome == FinalOutcome::Defeat;
        can_continue = snapshot.can_continue && !defeat;
        const auto labels = outcome_text(snapshot.outcome);
        fields["caption"] = labels.caption.empty() ? std::string{} : text(labels.caption);
        fields["title"] =
            snapshot.title.empty() && !labels.title.empty() ? text(labels.title) : snapshot.title;
        fields["reason"] = defeat ? text("ui.summary.extinction_reason") : snapshot.reason;
        if (snapshot.outcome == FinalOutcome::Victory && !snapshot.goals.empty()) {
            fields["reason"] =
                text("ui.summary.victory_reason",
                     {Arg("goal", snapshot.goals.front().title), Arg("date", snapshot.end_date)});
        }
        fields["house"] = snapshot.house;
        const auto house_prefix = text("ui.campaign.final.custom_house", {Arg("name", "")});
        std::string_view house = snapshot.house;
        if (house.starts_with(house_prefix)) {
            house.remove_prefix(house_prefix.size());
        }
        fields["initial"] = house_initial(house);
        fields["chapter"] = defeat ? "chapter_defeat.jpg" : "chapter_archive.jpg";
        fields["rank"] = defeat              ? text("ui.summary.defeat_badge")
                         : snapshot.rank > 0 ? text("ui.summary.rank", {Arg("n", snapshot.rank)})
                                             : std::string{};
        fields["rank_date"] = snapshot.ranking_date;
        fields["duration"] = snapshot.years_played.empty() ? std::string{}
                                                           : text("ui.summary.history",
                                                                  {Arg("from", snapshot.start_date),
                                                                   Arg("to", snapshot.end_date),
                                                                   Arg("years", snapshot.years_played)});
        fields["total"] = snapshot.score.value;
        fields["goal_status"].clear();
        for (const auto& goal : snapshot.goals) {
            auto& line = fields["goal_status"];
            if (!line.empty()) {
                line += '\n';
            }
            line +=
                text("ui.summary.goal_status", {Arg("goal", goal.title), Arg("status", goal.status_label)});
        }
        if (defeat) {
            fields["goal_status"] = text("ui.summary.extinction_note");
        }
        score.clear();
        for (const auto& term : snapshot.score.terms) {
            score.push_back({0, term.label, term.value, term.note});
        }
        heads.clear();
        const auto first = snapshot.heads.size() > 2 ? snapshot.heads.size() - 2 : 0;
        for (std::size_t i = first; i < snapshot.heads.size(); ++i) {
            const auto& head = snapshot.heads[i];
            heads.push_back({0,
                             head.name,
                             monogram(head.name),
                             head.generation.empty() ? head.accession : head.generation});
        }
        chronicle.clear();
        for (const auto& entry : snapshot.chronicle) {
            chronicle.push_back({static_cast<int>(chronicle.size()), entry.date, entry.text, {}});
        }
        decisions.clear();
        for (const auto& entry : snapshot.decisions) {
            const auto first_metric =
                entry.metrics.empty() ? entry.choice : metric_label(entry.metrics.front());
            decisions.push_back({static_cast<int>(decisions.size()), entry.title, first_metric, entry.date});
        }
        chronicle_empty = chronicle.empty();
        decisions_empty = decisions.empty();
        std::set<int> unique_years;
        for (const auto& line : snapshot.graph) {
            for (const auto& point : line.points) {
                unique_years.insert(point.year);
            }
        }
        years.assign(unique_years.begin(), unique_years.end());
        year_selected = static_cast<int>(years.size()) - 1;
        series_selected = -1;
        build_chart();
        update_plot_labels();
        ++rev;
        model.DirtyAllVariables();
    }

    void select_tab(int index) {
        if (index < 0 || static_cast<std::size_t>(index) >= kTabs.size()) {
            return;
        }
        tab_index = index;
        tab = static_cast<Tab>(index);
        opened_record = -1;
        focus = kTabs[static_cast<std::size_t>(index)];
        model.DirtyVariable("tab");
        model.DirtyVariable("record");
    }

    void select_year(int index) {
        if (index >= 0 && static_cast<std::size_t>(index) < years.size() && year_selected != index) {
            year_selected = index;
            update_plot_labels();
        }
    }

    void select_series(int index) {
        if (index >= 0 && static_cast<std::size_t>(index) < snapshot.graph.size()) {
            series_selected = series_selected == index ? -1 : index;
            update_plot_labels();
        }
    }

    void open_record(int index) {
        if (index < 0 || tab == Tab::Score) {
            return;
        }
        const auto i = static_cast<std::size_t>(index);
        metrics.clear();
        fields["record_note"].clear();
        if (tab == Tab::Chronicle && i < snapshot.chronicle.size()) {
            fields["record_title"] = snapshot.chronicle[i].date;
            fields["record_body"] = snapshot.chronicle[i].text;
        } else if (tab == Tab::Decisions && i < snapshot.decisions.size()) {
            const auto& entry = snapshot.decisions[i];
            fields["record_title"] = entry.title;
            fields["record_body"] = entry.choice;
            if (!entry.consequences_due.empty()) {
                const bool recorded =
                    std::ranges::any_of(entry.metrics, [](const auto& m) { return !m.after.empty(); });
                fields["record_note"] =
                    text(recorded ? "ui.summary.decision_due" : "ui.summary.decision_pending",
                         {Arg("date", entry.consequences_due)});
            }
            for (const auto& metric : entry.metrics) {
                metrics.push_back({0, metric_label(metric), metric.delta, {}});
            }
        } else {
            return;
        }
        opened_record = index;
        focus = "record-back";
        model.DirtyAllVariables();
    }

    void act(std::string_view command) {
        if (page.empty()) {
            return;
        }
        if (command == "record_back" || command == "escape") {
            if (opened_record >= 0) {
                focus = std::format("{}{}", record_prefix(), opened_record);
                opened_record = -1;
                model.DirtyVariable("record");
            } else if (command == "escape") {
                select_tab(0);
            }
            return;
        }
        if (!handler) {
            return;
        }
        if (command == "main_menu") {
            handler(SummaryAction::MainMenu);
        } else if (command == "new_game") {
            handler(SummaryAction::NewGame);
        } else if (command == "sandbox" && can_continue) {
            handler(SummaryAction::Sandbox);
        }
    }

    std::string_view record_prefix() const { return tab == Tab::Chronicle ? "chronicle-" : "decision-"; }

    void navigate(Rml::Event& event) {
        const auto key = static_cast<Rml::Input::KeyIdentifier>(event.GetParameter<int>("key_identifier", 0));
        const auto* current = context->GetFocusElement();
        const std::string_view id = current ? current->GetId() : std::string_view{};
        if (key == Rml::Input::KI_ESCAPE) {
            event.StopPropagation();
            act("escape");
        } else if (key == Rml::Input::KI_LEFT || key == Rml::Input::KI_RIGHT) {
            const int direction = key == Rml::Input::KI_RIGHT ? 1 : -1;
            if (id.starts_with("year-") && !years.empty()) {
                const auto next =
                    std::clamp(year_selected + direction, 0, static_cast<int>(years.size()) - 1);
                select_year(next);
                focus = std::format("year-{}", next);
                event.StopPropagation();
            } else if (id.starts_with("tab-")) {
                const auto next =
                    (tab_index + direction + static_cast<int>(kTabs.size())) % static_cast<int>(kTabs.size());
                select_tab(next);
                event.StopPropagation();
            }
        } else if ((key == Rml::Input::KI_UP || key == Rml::Input::KI_DOWN) && tab != Tab::Score &&
                   opened_record < 0 && id.starts_with(record_prefix())) {
            int index = 0;
            const auto parsed =
                std::from_chars(id.data() + record_prefix().size(), id.data() + id.size(), index);
            const auto count = tab == Tab::Chronicle ? chronicle.size() : decisions.size();
            if (parsed.ec == std::errc{} && count > 0) {
                const int direction = key == Rml::Input::KI_DOWN ? 1 : -1;
                const auto next = std::clamp(index + direction, 0, static_cast<int>(count) - 1);
                focus = std::format("{}{}", record_prefix(), next);
                event.StopPropagation();
            }
        }
    }
};

SummaryWindow::SummaryWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
SummaryWindow::~SummaryWindow() = default;

core::Result<std::unique_ptr<SummaryWindow>> SummaryWindow::create(engine::UiContext& ui,
                                                                   const std::filesystem::path& document,
                                                                   const std::filesystem::path& icons,
                                                                   const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<SummaryWindow>>;
    auto impl = std::make_unique<Impl>();
    impl->fields["art"] = detail::relative_dir(icons.parent_path() / "art", document);
    impl->fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", document);
    if (!impl->load(ui,
                    document,
                    loc,
                    "game_summary",
                    {"art",
                     "decor",
                     "caption",
                     "title",
                     "reason",
                     "house",
                     "initial",
                     "chapter",
                     "rank",
                     "rank_date",
                     "duration",
                     "total",
                     "goal_status",
                     "plot_detail",
                     "first_year",
                     "last_year",
                     "record_title",
                     "record_body",
                     "record_note"},
                    *impl)) {
        return Result::err(core::Error{104, "cannot load the campaign summary " + document.generic_string()});
    }
    return Result::ok(std::unique_ptr<SummaryWindow>(new SummaryWindow(std::move(impl))));
}

void SummaryWindow::set_snapshot(const FinalScreenView& snapshot) {
    impl_->snapshot = snapshot;
    impl_->select_tab(0);
    impl_->project();
}

void SummaryWindow::set_action_handler(std::function<void(SummaryAction)> handler) {
    impl_->handler = std::move(handler);
}

void SummaryWindow::show(bool shown) {
    impl_->present(shown && impl_->snapshot.outcome != FinalOutcome::None ? "summary" : "");
    if (visible()) {
        impl_->focus = kTabs[static_cast<std::size_t>(impl_->tab_index)];
    } else {
        impl_->focus.clear();
    }
}

bool SummaryWindow::visible() const {
    return !impl_->page.empty();
}
Rml::ElementDocument* SummaryWindow::document() const {
    return impl_->document();
}

void SummaryWindow::update() {
    if (!visible() || impl_->focus.empty()) {
        return;
    }
    if (auto* doc = document()) {
        if (auto* target = doc->GetElementById(impl_->focus)) {
            if (std::string_view(target->GetId()).starts_with(impl_->record_prefix())) {
                auto* list = target->GetParentNode();
                const auto offset = target->GetAbsoluteTop() - list->GetAbsoluteTop();
                const auto overflow = offset + target->GetOffsetHeight() - list->GetClientHeight();
                if (offset < 0 || overflow > 0) {
                    list->SetScrollTop(list->GetScrollTop() + (offset < 0 ? offset : overflow));
                }
            }
            impl_->focus.clear();
            target->Focus();
        }
    }
}

}  // namespace pat::ui
