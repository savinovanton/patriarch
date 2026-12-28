#include "pat/ui/journal_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_row.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {
using loc::Arg;

struct JournalRow {
    std::string title, summary, meta;
    bool selected = false;
    bool urgent = false;
};

constexpr std::array kKinds{"kind_decision", "kind_notice", "kind_rumour", "kind_official", "kind_demoted"};
constexpr std::array kPriorities{"priority_critical", "priority_important", "priority_info"};
constexpr std::array kTopics{"topic_other", "topic_crisis", "topic_court", "topic_economy"};
constexpr std::array kPeriods{"period_all", "period_week", "period_month", "period_year"};
constexpr std::array kDays{0, 7, 30, 365};
constexpr std::array kChannels{"channel_log", "channel_window", "channel_pause"};
constexpr std::array kHints{"hints_off", "hints_context", "hints_full"};

template <class T>
void cycle(std::optional<T>& selected, std::size_t count) {
    const auto index = selected ? static_cast<std::size_t>(*selected) + 1 : 0;
    if (index >= count)
        selected.reset();
    else
        selected = static_cast<T>(index);
}

struct Selection {
    JournalKind kind;
    std::uint32_t id;
};
}  // namespace

struct JournalWindow::Impl {
    detail::ReviewSheet sheet;
    JournalSnapshot snapshot;
    JournalFilter filter;
    std::size_t period = 0;
    std::optional<Selection> selected;
    std::vector<std::size_t> matches;
    std::vector<JournalRow> rows;
    JournalPreferences current, edit;
    OpenEvent open;
    Apply apply;
    std::function<void()> close;
    OpenEvent mark_read, open_notice;
    std::uint32_t notice_id = 0;
    bool marking = false;
    bool can_mark = false;
    bool populated = false;
    bool actionable = false;
    bool has_rates = false;
    bool dev = false;
    bool details = false;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<JournalRow>()) {
            row.RegisterMember("title", &JournalRow::title);
            row.RegisterMember("summary", &JournalRow::summary);
            row.RegisterMember("meta", &JournalRow::meta);
            row.RegisterMember("selected", &JournalRow::selected);
            row.RegisterMember("urgent", &JournalRow::urgent);
        }
        ctor.RegisterArray<std::vector<JournalRow>>();
        ctor.Bind("rows", &rows);
        ctor.Bind("populated", &populated);
        ctor.Bind("can_mark", &can_mark);
        ctor.Bind("actionable", &actionable);
        ctor.Bind("has_rates", &has_rates);
        ctor.Bind("dev", &dev);
        ctor.Bind("details", &details);
#ifndef NDEBUG
        dev = true;
#endif
        ctor.BindEventCallback(
            "move", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) {
                const int key = event.GetParameter<int>("key_identifier", 0);
                if (sheet.busy || rows.empty() || (key != Rml::Input::KI_UP && key != Rml::Input::KI_DOWN))
                    return;
                event.StopPropagation();
                const auto pos = std::ranges::find(rows, true, &JournalRow::selected);
                if (pos == rows.end())
                    return;
                auto next = static_cast<std::size_t>(pos - rows.begin());
                if (key == Rml::Input::KI_UP && next > 0)
                    --next;
                if (key == Rml::Input::KI_DOWN && next + 1 < rows.size())
                    ++next;
                select(next);
                if (auto* element =
                        sheet.document()->GetElementById("journal-entry-" + std::to_string(next))) {
                    element->Focus();
                    element->ScrollIntoView(Rml::ScrollIntoViewOptions{Rml::ScrollAlignment::Nearest});
                }
            });
    }

    std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.journal." + std::string(key), args);
    }

    std::string frequency() const {
        switch (edit.rules.frequency_permille) {
            case 500:
                return text("frequency_low");
            case 1000:
                return text("frequency_normal");
            case 2000:
                return text("frequency_high");
            default:
                return text("frequency_value",
                            {Arg("value", static_cast<int>(edit.rules.frequency_permille))});
        }
    }

    void settings() {
        auto& f = sheet.fields;
        f["heading"] = text("settings");
        f["subtitle"] = text("settings_subtitle");
        f["rate"] = frequency();
        f["pause_label"] = text(edit.pause ? "pause_on" : "pause_off");
        f["hint_label"] = text(kHints[static_cast<std::size_t>(std::clamp(edit.hints, 0, 2))]);
        const auto channel = [&](int mode) {
            return text(kChannels[static_cast<std::size_t>(std::clamp(mode, 0, 2))]);
        };
        f["crisis_value"] = channel(edit.channels.crisis);
        f["court_value"] = channel(edit.channels.court);
        f["economy_value"] = channel(edit.channels.economy);
        f["anchors_value"] = text(edit.rules.anchors ? "anchors_on" : "anchors_off");
        has_rates = snapshot.frequencies.size() > 1;
        f["apply_label"] = text(sheet.busy ? "waiting" : "apply");
        sheet.present("settings");
    }

    void select(std::size_t index) {
        if (index >= rows.size())
            return;
        auto& f = sheet.fields;
        const auto& item = snapshot.items[matches[index]];
        selected = Selection{item.kind, item.id};
        for (auto& row : rows)
            row.selected = false;
        rows[index].selected = true;
        f["detail_kind"] = upper_text(text(kKinds[static_cast<std::size_t>(item.kind)]));
        f["detail_title"] = rows[index].title;
        f["detail_body"] = item.body;
        actionable = item.kind == JournalKind::Decision && static_cast<bool>(open);
        f["help"].clear();
        if (!actionable && current.hints > 0) {
            if (current.hints == 2)
                f["help"] = text("help_detail");
            else if (item.unread)
                f["help"] = text("help_unread");
        }
        sheet.model.DirtyAllVariables();
    }

    void list(bool reset_scroll) {
        auto& f = sheet.fields;
        f["heading"] = text("heading");
        f["subtitle"] = text("subtitle");
        f["type_label"] = text(filter.kind ? kKinds[static_cast<std::size_t>(*filter.kind)] : "kind_all");
        f["priority_label"] =
            text(filter.priority ? kPriorities[static_cast<std::size_t>(*filter.priority)] : "priority_all");
        f["topic_label"] =
            text(filter.topic ? kTopics[static_cast<std::size_t>(*filter.topic)] : "topic_all");
        f["period_label"] = text(kPeriods[period]);
        f["search"] = filter.search;
        filter.days = kDays[period];
        matches = filter_journal(snapshot, filter);
        rows.clear();
        rows.reserve(matches.size());
        std::size_t focus = 0;
        for (const auto i : matches) {
            const auto& item = snapshot.items[i];
            if (selected && item.kind == selected->kind && item.id == selected->id)
                focus = rows.size();
            const auto kind = text(kKinds[static_cast<std::size_t>(item.kind)]);
            const auto priority = text(kPriorities[static_cast<std::size_t>(item.priority)]);
            auto meta = text("meta", {Arg("date", item.date), Arg("kind", kind), Arg("priority", priority)});
            if (item.unread)
                meta = text("new_meta", {Arg("meta", meta)});
            auto title = item.title;
            if (title.empty())
                title = item.topic == JournalTopic::Other
                            ? kind
                            : text(kTopics[static_cast<std::size_t>(item.topic)]);
            rows.push_back({std::move(title),
                            item.body,
                            std::move(meta),
                            false,
                            item.priority == JournalPriority::Critical});
        }
        populated = !rows.empty();
        // AcknowledgeJournal consumes a prefix. Never let a filtered-out message be marked by accident.
        can_mark = mark_read && snapshot.unread > 0 && !filter.kind && !filter.priority && !filter.topic &&
                   !filter.days && filter.search.empty();
        if (populated)
            select(focus);
        else {
            selected.reset();
            actionable = false;
            f["empty_title"] = text(snapshot.items.empty() ? "quiet" : "empty");
            f["empty_help"] = text(snapshot.items.empty() ? "quiet_hint" : "empty_hint");
        }
        f["count_label"] = text("count",
                                {Arg("found", static_cast<int>(rows.size())),
                                 Arg("total", static_cast<int>(snapshot.items.size()))});
#ifndef NDEBUG
        f["dev_text"] = text("dev_details",
                             {Arg("pending", static_cast<int>(snapshot.pending)),
                              Arg("deferred", static_cast<int>(snapshot.deferred)),
                              Arg("chosen", static_cast<int>(snapshot.chosen)),
                              Arg("unread", static_cast<int>(snapshot.unread)),
                              Arg("used", static_cast<int>(snapshot.month_used)),
                              Arg("limit", static_cast<int>(snapshot.month_limit))});
#endif
        sheet.present("journal");
        if (reset_scroll)
            if (auto* box = sheet.document()->GetElementById("journal-entries"))
                box->SetScrollTop(0);
    }

    void finish(bool accepted) {
        if (!sheet.busy || marking)
            return;
        sheet.busy = false;
        if (!accepted) {
            sheet.fields["error"] = text("failed");
            settings();
            return;
        }
        current = edit;
        snapshot.rules = current.rules;
        list(false);
    }

    void act(std::string_view key) {
        if (sheet.busy || sheet.page.empty())
            return;
        if (sheet.page == "notice") {
            if (key == "notice" && open_notice)
                (void)open_notice(notice_id);
            return;
        }
        sheet.fields["error"].clear();
        if (key == "close" || key == "map" || (key == "escape" && sheet.page == "journal")) {
            sheet.present("");
            if (close)
                close();
            return;
        }
        if (sheet.page == "settings") {
            if (key == "back" || key == "escape") {
                current.rules = snapshot.rules;
                list(false);
                return;
            }
            if (key == "apply") {
                if (edit == current) {
                    list(false);
                    return;
                }
                sheet.busy = true;
                settings();
                if (!apply || !apply(current, edit))
                    finish(false);
                return;
            }
            const auto rotate = [](int& value) { value = (value + 1) % 3; };
            if (key == "frequency" && has_rates) {
                auto pos = std::ranges::find(snapshot.frequencies, edit.rules.frequency_permille);
                if (pos == snapshot.frequencies.end() || ++pos == snapshot.frequencies.end())
                    pos = snapshot.frequencies.begin();
                edit.rules.frequency_permille = *pos;
            } else if (key == "crisis")
                rotate(edit.channels.crisis);
            else if (key == "court")
                rotate(edit.channels.court);
            else if (key == "economy")
                rotate(edit.channels.economy);
            else if (key == "anchors")
                edit.rules.anchors = !edit.rules.anchors;
            else if (key == "pause")
                edit.pause = !edit.pause;
            else if (key == "hints")
                rotate(edit.hints);
            settings();
            return;
        }
        if (key == "settings") {
            edit = current;
            settings();
            return;
        }
        if (key == "mark" && can_mark && mark_read) {
            std::optional<std::uint32_t> through;
            for (const auto& item : snapshot.items)
                if (item.kind != JournalKind::Decision && item.unread && (!through || item.id > *through))
                    through = item.id;
            if (through) {
                sheet.busy = true;
                marking = true;
                sheet.model.DirtyAllVariables();
                if (!mark_read(*through)) {
                    marking = sheet.busy = false;
                    sheet.fields["error"] = text("unavailable");
                }
            }
            return;
        }
        if (key == "open") {
            if (actionable && selected && open && !open(selected->id)) {
                sheet.fields["error"] = text("unavailable");
                sheet.model.DirtyAllVariables();
            }
            return;
        }
        if (const auto index = detail::parse_row(key, "entry-", rows.size())) {
            select(*index);
            return;
        }
        if (key == "dev" && dev) {
            details = !details;
            sheet.model.DirtyAllVariables();
            return;
        }
        if (key == "kind")
            cycle(filter.kind, kKinds.size());
        else if (key == "priority")
            cycle(filter.priority, kPriorities.size());
        else if (key == "topic")
            cycle(filter.topic, kTopics.size());
        else if (key == "period")
            period = (period + 1) % kDays.size();
        else if (key == "reset") {
            filter = {};
            period = 0;
        } else if (key == "search") {
            // The input's change event can precede the model's write-back, including a paste.
            const auto* input = sheet.document()->GetElementById("journal-search");
            const auto next = input->GetAttribute<Rml::String>("value", "");
            if (filter.search == next)
                return;
            filter.search = next;
        } else
            return;
        selected.reset();
        list(true);
    }
};

JournalWindow::JournalWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
JournalWindow::~JournalWindow() = default;

core::Result<std::unique_ptr<JournalWindow>> JournalWindow::create(engine::UiContext& ui,
                                                                   const std::filesystem::path& path,
                                                                   const std::filesystem::path& icons,
                                                                   const loc::Localizer& strings) {
    using Result = core::Result<std::unique_ptr<JournalWindow>>;
    auto impl = std::make_unique<Impl>();
    auto& f = impl->sheet.fields;
    f["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    f["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    f["close_icon"] = detail::relative_dir(icons, path) + "/close@muted.svg";
    if (!impl->sheet.load(ui,
                          path,
                          strings,
                          "journal",
                          {"art",          "decor",        "letter",        "caption",       "heading",
                           "subtitle",     "close_label",  "close_icon",    "type_label",    "priority_label",
                           "topic_label",  "period_label", "reset",         "search_label",  "detail_kind",
                           "detail_title", "detail_body",  "open_event",    "empty_title",   "empty_help",
                           "settings",     "map",          "count_label",   "error",         "back",
                           "apply_label",  "crisis",       "court",         "economy",       "anchors",
                           "crisis_value", "court_value",  "economy_value", "anchors_value", "rate",
                           "pause_label",  "hint_label",   "privacy",       "dev_label",     "dev_text",
                           "mark_label",   "notice_text",  "notice_label",  "help",          "search"},
                          *impl))
        return Result::err(core::Error{105, "cannot load the notification journal"});
    for (const auto* key : {"letter",
                            "caption",
                            "close_label",
                            "reset",
                            "search_label",
                            "open_event",
                            "settings",
                            "map",
                            "back",
                            "crisis",
                            "court",
                            "economy",
                            "anchors",
                            "privacy",
                            "dev_label",
                            "mark_label",
                            "notice_label"})
        f[key] = impl->text(key);
    return Result::ok(std::unique_ptr<JournalWindow>(new JournalWindow(std::move(impl))));
}

void JournalWindow::set_close_handler(std::function<void()> handler) {
    impl_->close = std::move(handler);
}
void JournalWindow::set_event_handler(OpenEvent handler) {
    impl_->open = std::move(handler);
}
void JournalWindow::set_apply_handler(Apply handler) {
    impl_->apply = std::move(handler);
}

void JournalWindow::set_read_handler(OpenEvent handler) {
    impl_->mark_read = std::move(handler);
}
void JournalWindow::set_notice_handler(OpenEvent handler) {
    impl_->open_notice = std::move(handler);
}
void JournalWindow::show_notice(const JournalItem& item) {
    if (visible() || item.kind == JournalKind::Decision || !item.unread)
        return;
    auto& sheet = impl_->sheet;
    impl_->notice_id = item.id;
    sheet.fields["notice_text"] = item.body;
    sheet.page = "notice";
    sheet.model.DirtyAllVariables();
    sheet.document()->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
}
bool JournalWindow::notice_visible() const {
    return impl_->sheet.page == "notice";
}

void JournalWindow::show(JournalSnapshot snapshot,
                         const JournalPreferences& local,
                         std::optional<std::uint32_t> notification) {
    if (impl_->sheet.busy)
        return;
    impl_->filter = {};
    impl_->period = 0;
    impl_->details = false;
    impl_->current = local;
    impl_->current.rules = snapshot.rules;
    impl_->selected.reset();
    impl_->sheet.fields["error"].clear();
    if (notification) {
        const auto match = std::ranges::find_if(snapshot.items, [&](const JournalItem& row) {
            return row.kind != JournalKind::Decision && row.id == *notification;
        });
        if (match != snapshot.items.end())
            impl_->selected = Selection{match->kind, match->id};
    }
    impl_->snapshot = std::move(snapshot);
    impl_->list(true);
}
void JournalWindow::update(JournalSnapshot snapshot) {
    impl_->snapshot = std::move(snapshot);
    if (impl_->sheet.page == "journal") {
        impl_->current.rules = impl_->snapshot.rules;
        impl_->list(false);
    }
}
void JournalWindow::finish_apply(bool accepted) {
    impl_->finish(accepted);
}
void JournalWindow::finish_read(bool accepted, JournalSnapshot snapshot) {
    if (!impl_->marking)
        return;
    impl_->marking = impl_->sheet.busy = false;
    impl_->sheet.fields["error"] = accepted ? "" : impl_->text("unavailable");
    update(std::move(snapshot));
}
void JournalWindow::hide() {
    impl_->marking = impl_->sheet.busy = false;
    impl_->sheet.present("");
}
bool JournalWindow::visible() const {
    return !impl_->sheet.page.empty() && !notice_visible();
}
Rml::ElementDocument* JournalWindow::document() const {
    return impl_->sheet.document();
}

}  // namespace pat::ui
