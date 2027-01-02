#include "pat/ui/army_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {
using loc::Arg;
constexpr std::array<const char*, 5> kOrders{"move", "siege", "merge", "split", "dismiss"};
}  // namespace

struct ArmyWindow::Impl : detail::ReviewSheet {
    ArmySnapshot snapshot;
    std::string art;
    OrderHandler order_handler;
    ReportHandler report_handler;
    std::function<void()> return_handler;
    std::function<void()> destination_handler;
    std::uint64_t serial = 0;
    std::optional<ArmyOrderRequest> pending;
    bool consumed = false;
    std::array<bool, 5> enabled{};
    bool has_commander = false;
    bool show_back = false;
    bool victories_only = false;
    bool has_top = false;
    bool has_bottom = false;
    bool can_top = false;
    bool can_bottom = false;
    bool has_prev = false;
    bool has_next = false;
    bool blocked = true;
    bool paired = false;
    bool split_buttons = false;
    bool large = false;
    std::size_t offset = 0;
    std::array<std::string, 2> report_ids;
    std::vector<std::size_t> options;
    std::size_t choice = 0;

    ~Impl() { unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        for (std::size_t i = 0; i < enabled.size(); ++i) {
            ctor.Bind(std::string("can_") + kOrders[i], &enabled[i]);
        }
        ctor.Bind("has_commander", &has_commander);
        ctor.Bind("show_back", &show_back);
        ctor.Bind("victories_only", &victories_only);
        ctor.Bind("has_top", &has_top);
        ctor.Bind("has_bottom", &has_bottom);
        ctor.Bind("can_top", &can_top);
        ctor.Bind("can_bottom", &can_bottom);
        ctor.Bind("has_prev", &has_prev);
        ctor.Bind("has_next", &has_next);
        ctor.Bind("blocked", &blocked);
        ctor.Bind("paired", &paired);
        ctor.Bind("split_buttons", &split_buttons);
        ctor.Bind("large", &large);
    }

    std::string text(const std::string& key, std::initializer_list<Arg> args = {}) const {
        return loc->format("ui.regiment." + key, args);
    }

    void go(const std::string& next) {
        show_back = next == "order" || next == "history" || next == "card";
        fields["back"] = text(next == "order" ? "cancel" : "back");
        if (next != "history" && next != "order") {
            has_prev = has_next = false;
        }
        present(next);
    }

    void regiment() {
        fields["heading"] = snapshot.title;
        fields["subtitle"] = pending ? text("queued") : consumed ? text("refresh") : snapshot.subtitle;
        fields["strength"] = format_number(*loc, snapshot.strength);
        fields["morale"] = text("score", {Arg("n", snapshot.morale)});
        fields["supply"] = text("score", {Arg("n", snapshot.supply)});
        fields["composition"] = snapshot.composition;
        fields["commander_summary"] = snapshot.commander_summary;
        has_commander = snapshot.commander.has_value();
        for (std::size_t i = 0; i < enabled.size(); ++i) {
            enabled[i] =
                !pending && !consumed &&
                std::any_of(snapshot.previews.begin(), snapshot.previews.end(), [i](const auto& item) {
                    return item.kind == static_cast<ArmyOrderKind>(i);
                });
        }
        go("regiment");
    }

    void card() {
        if (!snapshot.commander)
            return;
        const auto& c = *snapshot.commander;
        fields["heading"] = c.name;
        fields["subtitle"] = c.subtitle;
        fields["level"] = text("level", {Arg("n", c.military)});
        fields["other_skills"] = c.other_skills;
        fields["traits"] = c.traits;
        fields["honor"] = c.honor;
        fields["office"] = c.office;
        fields["eligibility"] = c.eligibility;
        fields["portrait"] = c.portrait.empty() ? "none" : "image(" + art + "/" + c.portrait + " cover)";
        fields["initials"] = c.portrait.empty() ? c.initials : "";
        go("card");
    }

    void history() {
        fields["heading"] = text("history");
        fields["subtitle"] = text("reports");
        report_ids = {};
        std::size_t count = 0;
        for (const auto& item : snapshot.reports) {
            if (victories_only && !item.victory)
                continue;
            const auto index = count++;
            if (index < offset)
                continue;
            if (index >= offset + 2)
                break;
            const std::string prefix = index == offset ? "top_" : "bottom_";
            fields[prefix + "title"] = item.title;
            fields[prefix + "summary"] = item.summary;
            report_ids[index - offset] = item.id;
        }
        has_top = count > offset;
        has_bottom = count > offset + 1;
        can_top = report_handler && !report_ids[0].empty();
        can_bottom = report_handler && !report_ids[1].empty();
        has_prev = offset > 0;
        has_next = count > offset + 2;
        go("history");
    }

    const ArmyOrderPreview& selected() const { return snapshot.previews[options[choice]]; }

    void preview() {
        const auto& item = selected();
        const auto kind = std::string(kOrders[static_cast<std::size_t>(item.kind)]);
        const bool split = item.kind == ArmyOrderKind::Split;
        const bool dismiss = item.kind == ArmyOrderKind::Dismiss;
        fields["kind"] = kind;
        fields["heading"] = text(kind + "_title");
        fields["subtitle"] = snapshot.order_subtitle;
        fields["question"] = split     ? text("split_amount", {Arg("n", item.infantry)})
                             : dismiss ? text("question")
                                       : "";
        paired = split || item.kind == ArmyOrderKind::Merge || item.kind == ArmyOrderKind::Move;
        split_buttons = split && options.size() == 2;
        large = choice == 1;
        if (split_buttons) {
            fields["small_amount"] = text("infantry", {Arg("n", snapshot.previews[options[0]].infantry)});
            fields["large_amount"] = text("infantry", {Arg("n", snapshot.previews[options[1]].infantry)});
        }
        fields["primary_title"] = item.primary_title;
        fields["primary"] = item.primary;
        fields["secondary_title"] = item.secondary_title;
        fields["secondary"] = item.secondary;
        fields["explanation"] = item.explanation;
        fields["warning"] = item.denial.empty() ? item.warning : item.denial;
        fields["confirm"] = text(dismiss ? "disband" : "confirm");
        has_prev = !split_buttons && choice > 0;
        has_next = !split_buttons && choice + 1 < options.size();
        blocked = busy || !order_handler || !item.denial.empty() || (split && item.infantry <= 0);
        go("order");
    }

    void submit() {
        if (blocked || busy || !order_handler)
            return;
        const auto& item = selected();
        pending = ArmyOrderRequest{
            snapshot.regiment, snapshot.revision, item.kind, item.target, item.infantry, ++serial};
        busy = true;
        blocked = true;
        model.DirtyAllVariables();
        order_handler(*pending);
    }

    void exit_sheet() {
        go("");
        if (return_handler)
            return_handler();
    }

    void act(const std::string& action) {
        if (page.empty())
            return;
        if (busy) {
            if (action == "escape") {
                busy = false;
                exit_sheet();
            }
            return;
        }
        if (action == "escape" || action == "back") {
            if (show_back)
                regiment();
            else
                exit_sheet();
            return;
        }
        if (page == "regiment") {
            if (action == "card")
                card();
            else if (action == "history") {
                victories_only = false;
                offset = 0;
                history();
            } else {
                for (std::size_t k = 0; k < kOrders.size(); ++k) {
                    if (action != kOrders[k] || !enabled[k])
                        continue;
                    options.clear();
                    for (std::size_t i = 0; i < snapshot.previews.size(); ++i) {
                        if (snapshot.previews[i].kind == static_cast<ArmyOrderKind>(k))
                            options.push_back(i);
                    }
                    if (k == static_cast<std::size_t>(ArmyOrderKind::Move) && destination_handler &&
                        std::ranges::all_of(
                            options, [&](std::size_t i) { return snapshot.previews[i].target.empty(); })) {
                        destination_handler();
                        return;
                    }
                    choice = 0;
                    preview();
                    return;
                }
            }
        } else if (page == "history") {
            if (action == "top" || action == "bottom") {
                const auto& id = report_ids[action == "top" ? 0 : 1];
                if (report_handler && !id.empty())
                    report_handler(id);
                return;
            }
            if (action == "all" || action == "victories") {
                victories_only = action == "victories";
                offset = 0;
            } else if (action == "prev" && has_prev)
                offset -= 2;
            else if (action == "next" && has_next)
                offset += 2;
            else
                return;
            history();
        } else if (page == "order") {
            if (action == "confirm") {
                submit();
                return;
            }
            if (split_buttons && (action == "small" || action == "large"))
                choice = action == "large" ? 1 : 0;
            else if (action == "prev" && has_prev)
                --choice;
            else if (action == "next" && has_next)
                ++choice;
            else
                return;
            preview();
        } else if (page == "receipt" && action == "confirm")
            exit_sheet();
    }
};

ArmyWindow::ArmyWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ArmyWindow::~ArmyWindow() = default;

core::Result<std::unique_ptr<ArmyWindow>> ArmyWindow::create(engine::UiContext& ui,
                                                             const std::filesystem::path& document,
                                                             const loc::Localizer& loc,
                                                             const std::filesystem::path& art) {
    using Result = core::Result<std::unique_ptr<ArmyWindow>>;
    auto m = std::make_unique<Impl>();
    m->art = detail::relative_dir(art, document);
    if (!m->load(ui,
                 document,
                 loc,
                 "army_window",
                 {"section",
                  "heading",
                  "subtitle",
                  "strength_caption",
                  "strength",
                  "morale_caption",
                  "morale",
                  "supply_caption",
                  "supply",
                  "composition_caption",
                  "composition",
                  "commander_caption",
                  "commander_summary",
                  "card",
                  "move",
                  "siege",
                  "merge",
                  "split",
                  "dismiss",
                  "history",
                  "initials",
                  "skill",
                  "level",
                  "other_skills",
                  "traits_caption",
                  "traits",
                  "honor_caption",
                  "honor",
                  "office_caption",
                  "office",
                  "eligibility",
                  "all_reports",
                  "victories",
                  "empty_message",
                  "top_title",
                  "top_summary",
                  "open_report",
                  "bottom_title",
                  "bottom_summary",
                  "journal",
                  "question",
                  "small_amount",
                  "large_amount",
                  "primary_title",
                  "primary",
                  "secondary_title",
                  "secondary",
                  "explanation",
                  "warning",
                  "confirm",
                  "back",
                  "prev",
                  "next",
                  "kind",
                  "roster_return",
                  "portrait"},
                 *m)) {
        return Result::err(core::Error{98, "cannot open the army window"});
    }
    m->fields["section"] = m->text("section");
    m->fields["strength_caption"] = m->text("strength");
    m->fields["morale_caption"] = m->text("morale");
    m->fields["supply_caption"] = m->text("supply");
    m->fields["composition_caption"] = m->text("composition");
    m->fields["commander_caption"] = m->text("commander");
    m->fields["card"] = m->text("card");
    m->fields["move"] = m->text("move");
    m->fields["siege"] = m->text("siege");
    m->fields["merge"] = m->text("merge");
    m->fields["split"] = m->text("split");
    m->fields["dismiss"] = m->text("dismiss");
    m->fields["history"] = m->text("history");
    m->fields["skill"] = m->text("skill");
    m->fields["traits_caption"] = m->text("traits");
    m->fields["honor_caption"] = m->text("honor");
    m->fields["office_caption"] = m->text("office");
    m->fields["all_reports"] = m->text("all");
    m->fields["victories"] = m->text("victories");
    m->fields["empty_message"] = m->text("empty");
    m->fields["open_report"] = m->text("open");
    m->fields["journal"] = m->text("journal");
    m->fields["roster_return"] = m->text("back");
    m->fields["prev"] = m->text("prev");
    m->fields["next"] = m->text("next");
    return Result::ok(std::unique_ptr<ArmyWindow>(new ArmyWindow(std::move(m))));
}

void ArmyWindow::set_handlers(OrderHandler order, ReportHandler report) {
    impl_->order_handler = std::move(order);
    impl_->report_handler = std::move(report);
    if (impl_->page == "history")
        impl_->history();
    if (impl_->page == "order")
        impl_->preview();
}

void ArmyWindow::set_return_handler(std::function<void()> handler) {
    impl_->return_handler = std::move(handler);
}

void ArmyWindow::set_destination_handler(std::function<void()> handler) {
    impl_->destination_handler = std::move(handler);
}

void ArmyWindow::show_destination(const ArmySnapshot& snapshot) {
    show(snapshot);
    if (impl_->page == "regiment" && std::ranges::any_of(snapshot.previews, [](const auto& item) {
            return item.kind == ArmyOrderKind::Move && !item.target.empty();
        }))
        impl_->act("move");
}

void ArmyWindow::show(const ArmySnapshot& snapshot) {
    auto& m = *impl_;
    if (snapshot.regiment.empty()) {
        close();
        return;
    }
    // The outer HUD may publish the same revision every frame.
    const bool same = m.snapshot.regiment == snapshot.regiment;
    const bool unchanged = same && m.snapshot.revision == snapshot.revision;
    if (unchanged && (m.page == "order" || m.page == "receipt"))
        return;
    if (!unchanged) {
        m.pending.reset();
        m.consumed = false;
        m.busy = false;
    }
    m.snapshot = snapshot;
    if (same && m.page == "history") {
        if (!unchanged)
            m.offset = 0;
        m.history();
    } else if (same && m.page == "card" && snapshot.commander)
        m.card();
    else
        m.regiment();
}

void ArmyWindow::close() {
    // Hiding the modal does not cancel a command already queued by the host.
    impl_->busy = false;
    impl_->go("");
}

bool ArmyWindow::accept(const ArmyOrderRequest& request, const ArmyOrderReceipt& result) {
    auto& m = *impl_;
    if (!m.pending || *m.pending != request)
        return false;
    m.pending.reset();
    m.busy = false;
    m.consumed = true;
    if (m.page != "order") {
        if (m.page == "regiment")
            m.regiment();
        return true;
    }
    m.blocked = false;
    m.split_buttons = false;
    m.fields["heading"] = m.text("accepted");
    m.fields["subtitle"] = result.subtitle;
    if (request.kind == ArmyOrderKind::Dismiss)
        m.fields["question"] = m.text("disbanded");
    m.fields["primary_title"] = result.primary_title;
    m.fields["primary"] = result.primary;
    m.fields["secondary"] = result.secondary;
    m.fields["explanation"] = result.explanation;
    m.fields["warning"] = "";
    m.fields["confirm"] = m.text("applied");
    m.go("receipt");
    return true;
}

bool ArmyWindow::reject(const ArmyOrderRequest& request, const std::string& reason) {
    auto& m = *impl_;
    if (!m.pending || *m.pending != request)
        return false;
    m.pending.reset();
    m.busy = false;
    if (m.page != "order") {
        if (m.page == "regiment")
            m.regiment();
        return true;
    }
    m.preview();
    m.fields["warning"] = reason.empty() ? m.text("failed") : reason;
    m.model.DirtyAllVariables();
    return true;
}

Rml::ElementDocument* ArmyWindow::document() const {
    return impl_->document();
}

}  // namespace pat::ui
