#include "pat/ui/ai_window.hpp"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "review_row.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {

constexpr std::size_t kHousePage = 12;
constexpr std::size_t kLogPage = 8;

struct AgentRow {
    std::string key, index, name, mode, archetype, attention, due, goals, tier;
    bool selected = false;
    bool operator==(const AgentRow&) const = default;
};

struct LogRow {
    std::string key, date, decision, reason, cost, terms;
    bool operator==(const LogRow&) const = default;
};

std::string lines(const std::vector<std::string>& values) {
    std::string result;
    for (const auto& value : values) {
        if (!result.empty())
            result += '\n';
        result += value;
    }
    return result;
}

}  // namespace

struct AiWindow::Impl {
    detail::ReviewSheet sheet;
    AiAgentListView view;
    std::function<void()> close;
    std::function<void(std::uint32_t)> select;
    std::function<bool(const AiRequest&)> submit;
    std::vector<AgentRow> rows;
    std::vector<LogRow> journal;
    std::size_t house_first = 0, log_first = 0;
    std::uint64_t revision = 0;
    std::string status;
    bool enabled = false, details = false, can_select = false;
    bool tier1 = false, tier2 = false, tier3 = false, agent = false, background = false;
    bool house_previous = false, house_next = false, log_previous = false, log_next = false;

    ~Impl() { sheet.unload(); }

    std::string tr(std::string_view key, std::initializer_list<loc::Arg> args = {}) const {
        return sheet.loc->format("ui.ai.window." + std::string(key), args);
    }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<AgentRow>()) {
            row.RegisterMember("key", &AgentRow::key);
            row.RegisterMember("index", &AgentRow::index);
            row.RegisterMember("name", &AgentRow::name);
            row.RegisterMember("mode", &AgentRow::mode);
            row.RegisterMember("archetype", &AgentRow::archetype);
            row.RegisterMember("attention", &AgentRow::attention);
            row.RegisterMember("due", &AgentRow::due);
            row.RegisterMember("goals", &AgentRow::goals);
            row.RegisterMember("tier", &AgentRow::tier);
            row.RegisterMember("selected", &AgentRow::selected);
        }
        if (auto row = ctor.RegisterStruct<LogRow>()) {
            row.RegisterMember("key", &LogRow::key);
            row.RegisterMember("date", &LogRow::date);
            row.RegisterMember("decision", &LogRow::decision);
            row.RegisterMember("reason", &LogRow::reason);
            row.RegisterMember("cost", &LogRow::cost);
            row.RegisterMember("terms", &LogRow::terms);
        }
        ctor.RegisterArray<std::vector<AgentRow>>();
        ctor.RegisterArray<std::vector<LogRow>>();
        ctor.Bind("rows", &rows);
        ctor.Bind("journal", &journal);
        const std::pair<const char*, bool*> flags[]{{"enabled", &enabled},
                                                    {"details", &details},
                                                    {"can_select", &can_select},
                                                    {"tier1", &tier1},
                                                    {"tier2", &tier2},
                                                    {"tier3", &tier3},
                                                    {"agent", &agent},
                                                    {"background", &background},
                                                    {"house_previous", &house_previous},
                                                    {"house_next", &house_next},
                                                    {"log_previous", &log_previous},
                                                    {"log_next", &log_next}};
        for (auto [name, value] : flags)
            ctor.Bind(name, value);
    }

    template <class T>
    void set(const char* name, T& current, T next) {
        if (current != next) {
            current = std::move(next);
            sheet.model.DirtyVariable(name);
        }
    }

    void text(const char* name, std::string value) { set(name, sheet.fields[name], std::move(value)); }

    const AiAgentRow* selected() const {
        if (!view.enabled || !view.selected)
            return nullptr;
        const auto row = std::ranges::find(view.rows, view.selected->house, &AiAgentRow::house);
        return row == view.rows.end() ? nullptr : &*row;
    }

    std::string page(std::size_t first, std::size_t count, std::size_t total) const {
        return tr("page",
                  {loc::Arg("first", static_cast<std::int64_t>(count ? first + 1 : 0)),
                   loc::Arg("last", static_cast<std::int64_t>(first + count)),
                   loc::Arg("total", static_cast<std::int64_t>(total))});
    }

    void render() {
        const auto* chosen = selected();
        set("enabled", enabled, view.enabled);
        set("details", details, chosen != nullptr);
        set("can_select", can_select, bool(select) && !sheet.busy);
        text("date", view.date);
        text("status", status);
        text("budget_today", enabled ? view.budget.recorded_today : "");
        text("budget_peak", enabled ? view.budget.recorded_peak : "");
        text("budget_carry", enabled ? view.budget.carry : "");
        text("budget_partial", enabled ? view.budget.partial : "");

        const auto total = enabled ? view.rows.size() : 0;
        if (house_first >= total)
            house_first = 0;
        std::vector<AgentRow> projected;
        for (auto i = house_first; i < std::min(total, house_first + kHousePage); ++i) {
            const auto& row = view.rows[i];
            projected.push_back(
                {std::to_string(row.house),
                 std::to_string(i),
                 row.name,
                 row.mode,
                 row.archetype,
                 row.attention,
                 row.due,
                 row.goals,
                 tr("tier_value", {loc::Arg("tier", row.tier), loc::Arg("base", row.base_tier)}),
                 chosen && row.house == chosen->house});
        }
        text("house_page", page(house_first, projected.size(), total));
        set("house_previous", house_previous, house_first > 0);
        set("house_next", house_next, house_first + projected.size() < total);
        set("rows", rows, std::move(projected));

        text("name", chosen ? chosen->name : "");
        text("mode", chosen ? chosen->mode : "");
        text("archetype", chosen ? chosen->archetype : "");
        text("attention", chosen ? chosen->attention : "");
        text("due", chosen ? chosen->due : "");
        text("tier",
             chosen ? tr("tier_value", {loc::Arg("tier", chosen->tier), loc::Arg("base", chosen->base_tier)})
                    : "");
        const auto* card = chosen ? &*view.selected : nullptr;
        text("commitment", card ? card->commitment : "");
        text("frame", card ? card->frame : "");
        text("goals", card ? lines(card->goals) : "");
        text("cooldowns", card ? lines(card->cooldowns) : "");
        const bool editable = card && bool(submit) && !sheet.busy;
        set("tier1", tier1, editable && (card->tier_mask & 1U) != 0);
        set("tier2", tier2, editable && (card->tier_mask & 2U) != 0);
        set("tier3", tier3, editable && (card->tier_mask & 4U) != 0);
        set("agent", agent, editable && card->can_use_agent);
        set("background", background, editable && card->can_use_background);

        const auto count = card ? card->log.size() : 0;
        if (log_first >= count)
            log_first = 0;
        std::vector<LogRow> receipts;
        for (auto i = log_first; i < std::min(count, log_first + kLogPage); ++i) {
            const auto& row = card->log[i];
            receipts.push_back({std::to_string(row.sequence),
                                row.date,
                                row.decision,
                                row.reason,
                                row.cost,
                                lines(row.terms)});
        }
        text("log_page", page(log_first, receipts.size(), count));
        set("log_previous", log_previous, log_first > 0);
        set("log_next", log_next, log_first + receipts.size() < count);
        set("journal", journal, std::move(receipts));
    }

    void hide() {
        ++revision;
        sheet.busy = false;
        status.clear();
        house_first = log_first = 0;
        sheet.present("");
    }

    void act(std::string_view action) {
        if (sheet.page.empty())
            return;
        if (action == "close" || action == "escape") {
            hide();
            auto handler = close;
            if (handler)
                handler();
            return;
        }
        if (const auto index = detail::parse_row(action, "select:", view.rows.size());
            index && select && !sheet.busy && view.enabled && *index >= house_first &&
            *index < house_first + rows.size()) {
            ++revision;
            sheet.busy = false;
            status.clear();
            auto handler = select;
            const auto house = view.rows[*index].house;
            render();
            handler(house);
            return;
        }
        if ((action == "houses_previous" && house_previous) || (action == "houses_next" && house_next)) {
            house_first = action == "houses_previous" ? house_first - kHousePage : house_first + kHousePage;
            render();
            return;
        }
        if ((action == "log_previous" && log_previous) || (action == "log_next" && log_next)) {
            log_first = action == "log_previous" ? log_first - kLogPage : log_first + kLogPage;
            render();
            return;
        }
        if (!selected() || !submit || sheet.busy)
            return;
        AiRequest request;
        request.house = view.selected->house;
        if (const auto tier = detail::parse_row(action, "tier:", 4);
            tier && *tier >= 1 && (view.selected->tier_mask & (1U << (*tier - 1))) != 0) {
            request.tier = static_cast<std::uint8_t>(*tier);
        } else if (action == "agent" && view.selected->can_use_agent) {
            request.edit = AiEdit::UseAgent;
        } else if (action == "background" && view.selected->can_use_background) {
            request.edit = AiEdit::UseBackground;
        } else {
            return;
        }
        const auto current = revision;
        auto handler = submit;
        sheet.busy = true;
        status = tr("queued");
        render();
        const bool queued = handler(request);
        if (current == revision && !queued) {
            sheet.busy = false;
            status = tr("rejected");
            render();
        }
    }
};

AiWindow::AiWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AiWindow::~AiWindow() = default;

core::Result<std::unique_ptr<AiWindow>> AiWindow::create(engine::UiContext& ui,
                                                         const std::filesystem::path& document,
                                                         const loc::Localizer& loc,
                                                         bool developer_mode) {
    using Result = core::Result<std::unique_ptr<AiWindow>>;
    if (!developer_mode)
        return Result::err({120, loc.format("ui.ai.dev_only")});
    auto impl = std::make_unique<Impl>();
    if (!impl->sheet.load(ui,
                          document,
                          loc,
                          "ai_window",
                          {"title",         "dev_only",
                           "close",         "close_symbol",
                           "houses_label",  "disabled",
                           "choose",        "archetype_label",
                           "ap_label",      "tier_label",
                           "due_label",     "goals_label",
                           "log_label",     "commitment_label",
                           "frame_label",   "cooldowns_label",
                           "budget_label",  "today_label",
                           "peak_label",    "carry_label",
                           "partial_label", "previous",
                           "next",          "tier1_label",
                           "tier2_label",   "tier3_label",
                           "agent_label",   "background_label",
                           "date",          "status",
                           "name",          "mode",
                           "archetype",     "attention",
                           "due",           "tier",
                           "commitment",    "frame",
                           "goals",         "cooldowns",
                           "budget_today",  "budget_peak",
                           "budget_carry",  "budget_partial",
                           "house_page",    "log_page"},
                          *impl))
        return Result::err({121, loc.format("ui.ai.window.load_failed")});
    auto& fields = impl->sheet.fields;
    const std::pair<const char*, const char*> labels[]{{"title", "ui.ai.title"},
                                                       {"dev_only", "ui.ai.dev_only"},
                                                       {"archetype_label", "ui.ai.archetype"},
                                                       {"ap_label", "ui.ai.ap"},
                                                       {"tier_label", "ui.ai.tier"},
                                                       {"due_label", "ui.ai.due"},
                                                       {"goals_label", "ui.ai.goal"},
                                                       {"log_label", "ui.ai.log"},
                                                       {"commitment_label", "ui.ai.commitment"},
                                                       {"frame_label", "ui.ai.frame"},
                                                       {"cooldowns_label", "ui.ai.cooldown"},
                                                       {"budget_label", "ui.ai.wu"}};
    for (const auto [field, key] : labels)
        fields[field] = loc.format(key);
    for (const auto* key : {"close",
                            "close_symbol",
                            "houses_label",
                            "disabled",
                            "choose",
                            "today_label",
                            "peak_label",
                            "carry_label",
                            "partial_label",
                            "previous",
                            "next",
                            "tier1_label",
                            "tier2_label",
                            "tier3_label",
                            "agent_label",
                            "background_label"})
        fields[key] = impl->tr(key);
    return Result::ok(std::unique_ptr<AiWindow>(new AiWindow(std::move(impl))));
}

void AiWindow::update(const AiAgentListView& view) {
    const auto previous = impl_->view.selected ? std::optional{impl_->view.selected->house} : std::nullopt;
    impl_->view = view;
    ++impl_->revision;
    impl_->sheet.busy = false;
    impl_->status.clear();
    if (!view.selected || previous != view.selected->house) {
        impl_->log_first = 0;
        const auto chosen = view.selected
                                ? std::ranges::find(view.rows, view.selected->house, &AiAgentRow::house)
                                : view.rows.end();
        impl_->house_first =
            chosen == view.rows.end()
                ? 0
                : static_cast<std::size_t>(chosen - view.rows.begin()) / kHousePage * kHousePage;
    }
    if (visible())
        impl_->render();
}

void AiWindow::show(bool show_window) {
    if (!show_window)
        impl_->hide();
    else if (!visible()) {
        impl_->render();
        impl_->sheet.present("agents");
    }
}

bool AiWindow::visible() const {
    return !impl_->sheet.page.empty();
}
Rml::ElementDocument* AiWindow::document() const {
    return impl_->sheet.document();
}

void AiWindow::set_close_handler(std::function<void()> handler) {
    impl_->close = std::move(handler);
}
void AiWindow::set_select_handler(std::function<void(std::uint32_t)> handler) {
    impl_->select = std::move(handler);
    if (visible())
        impl_->render();
}
void AiWindow::set_submit_handler(std::function<bool(const AiRequest&)> handler) {
    impl_->submit = std::move(handler);
    if (visible())
        impl_->render();
}

}  // namespace pat::ui
