#include "pat/ui/hud_window.hpp"

#include "pat/ui/crisis_views.hpp"
#include "pat/ui/text.hpp"

#include <RmlUi/Core.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <system_error>

namespace pat::ui {

namespace {

constexpr const char* kModelName = "hud";
constexpr std::string_view kTipPrefix = "hud.";

using loc::Arg;

const Explanation* resource_explanation(const HudResource& resource) {
    return resource.ready && !resource.tip.label.empty() ? &resource.tip : nullptr;
}

// Entries of the left navigation: the key (ui.nav.<key>) and the icon file (assets/ui/patriarch/icons).
struct NavEntry {
    const char* key;
    const char* icon;
};

constexpr std::array<NavEntry, HudWindow::kNavCount + 1> kNav{{
    {"dynasty", "dynasty"},
    {"holdings", "castle"},
    {"court", "crown"},
    {"treasury", "coin"},
    {"church", "church"},
    {"army", "sword"},
    {"diplomacy", "globe"},
    {"intrigue", "quill"},
    {"chronicle", "scroll"},
    {"agenda", "bell"},
    {"system", "gear"},
}};

constexpr std::array<const char*, HudWindow::kModeCount> kModes{"political", "relief", "income", "faith"};
constexpr std::string_view kStabilityMode = "stability";

// Resource icons of the top bar by key.
const char* resource_icon(std::string_view key) {
    if (key == "treasury") {
        return "coin";
    }
    if (key == "prestige") {
        return "crown";
    }
    if (key == "influence") {
        return "people";
    }
    if (key == "piety") {
        return "church";
    }
    if (key == "militia") {
        return "sword";
    }
    if (key == "suspicion") {
        return "bell";
    }
    return "diamond";
}

/// Captions of the frame (one struct so the document reads them as `t.name`).
struct HudTexts {
    Rml::String logo;
    Rml::String house;
    Rml::String map_title;
    Rml::String map_hint;
    Rml::String hints;
    Rml::String goals;
    Rml::String history_title;
    Rml::String balance;
    Rml::String history_empty;
    Rml::String notice;
    Rml::String notice_note;
};

struct AlertRow {
    Rml::String caption;
    bool danger = false;
};

struct FounderRiskRow {
    bool visible = false;
    bool enabled = false;
    Rml::String caption;
    Rml::String action;
    Rml::String hint;
};

struct HistoryRow {
    Rml::String date;
    Rml::String reason;
    Rml::String delta;
    bool negative = false;
};

struct ResourceRow {
    bool ready = true;
    Rml::String piety_hint;
    Rml::String key;
    Rml::String label;
    Rml::String value;
    Rml::String note;
    Rml::String tone;     // "pos", "neg" or "zero": the colour of the note
    Rml::String icon;     // path of the icon relative to the document
    Rml::String tooltip;  // One-line fallback: "Казна: 1 248 ₽ (+42 / мес.)"
    Rml::String tip;      // TooltipManager key for a ready explanation
};

struct NavRow {
    Rml::String key;
    Rml::String name;
    Rml::String icon;
    Rml::String hint;  // "Скоро" for an entry without a screen, empty otherwise
    bool available = false;
};

struct ModeRow {
    Rml::String key;
    Rml::String name;
    Rml::String hint;
    bool available = false;
};

struct StabilityMapStatus {
    bool available = false;
    std::int32_t score_x100 = 0;
    std::string title;
    std::string legend;
    std::string band;

    [[nodiscard]] bool operator==(const StabilityMapStatus&) const = default;
};

}  // namespace

HudSnapshot make_test_hud() {
    HudSnapshot hud;
    hud.house = "Голицыных";
    hud.resources = {
        {"treasury", 1248, 42, 0, HudNote::Delta},
        {"prestige", 68, 3, 0, HudNote::Delta},
        {"influence", 64, 4, 0, HudNote::Delta},
        {"piety", 0, 0, 0, HudNote::Caption, false},
        {"militia", 1240, 0, 1600, HudNote::Capacity},
        {"suspicion", 12, 0, 100, HudNote::Capacity},
    };
    return hud;
}

struct HudWindow::Impl {
    engine::UiContext* ui = nullptr;
    const loc::Localizer* loc = nullptr;
    Rml::DataModelHandle handle;
    std::string source_url;
    std::string icons_rel;  // icon directory relative to the document, '/' separators
    HudSnapshot snapshot;
    std::function<void(const std::string&)> on_nav;
    std::function<void(const std::string&)> on_mode;
    std::function<void()> on_treasury;
    std::function<void()> on_goals;
    std::function<void(std::uint32_t)> on_founder_search;

    HudTexts t;
    Rml::String icons;
    Rml::String logo_icon;
    Rml::String active = "";
    Rml::String mode = "political";
    std::vector<ResourceRow> resources;
    std::vector<AlertRow> alerts;
    FounderRiskRow founder_risk;
    std::vector<HistoryRow> history;
    bool history_open = false;
    bool has_influence = false;
    bool has_goals = false;
    std::vector<NavRow> nav;  // the nine entries
    NavRow system;            // settings
    std::vector<ModeRow> modes;
    StabilityMapStatus stability;
    Explanation stability_tip;

    [[nodiscard]] std::string icon_path(const std::string& name, const char* colour) const {
        return icons_rel + "/" + name + "@" + colour + ".svg";
    }

    [[nodiscard]] Rml::ElementDocument* find_document() const {
        Rml::Context* ctx = ui->context();
        for (int i = 0; i < ctx->GetNumDocuments(); ++i) {
            Rml::ElementDocument* doc = ctx->GetDocument(i);
            if (doc != nullptr && doc->GetSourceURL() == source_url) {
                return doc;
            }
        }
        return nullptr;
    }

    [[nodiscard]] std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return loc->format(key, args);
    }

    NavRow* find_nav(std::string_view key) {
        if (key == "system") {
            return &system;
        }
        for (NavRow& row : nav) {
            if (row.key == key) {
                return &row;
            }
        }
        return nullptr;
    }

    ModeRow* find_mode(std::string_view key) {
        for (ModeRow& row : modes) {
            if (row.key == key) {
                return &row;
            }
        }
        return nullptr;
    }

    void press_mode(std::string_view key) {
        if (const auto* row = find_mode(key); row != nullptr && row->available && on_mode) {
            const auto selected = row->key;
            auto handler = on_mode;
            handler(selected);
        }
    }

    // Names, icons (gold for the active entry, quiet for the others) and the "soon" hints.
    void refresh_nav() {
        const std::string soon = text("ui.nav.soon");
        const auto fill = [&](NavRow& row, const NavEntry& entry) {
            row.name =
                row.key == "agenda" ? text("ui.agenda.title") : text(std::string("ui.nav.") + entry.key);
            row.icon = icon_path(entry.icon, row.key == active ? "gold" : "quiet");
            row.hint = row.available ? std::string() : soon;
        };
        for (std::size_t i = 0; i < nav.size(); ++i) {
            fill(nav[i], kNav[i]);
        }
        fill(system, kNav[kNav.size() - 1]);
        handle.DirtyVariable("nav");
        handle.DirtyVariable("system");
    }

    std::string stability_hint() const {
        if (stability.band.empty() || stability.legend.empty()) {
            return stability.band.empty() ? stability.legend : stability.band;
        }
        return text("ui.hud.stability.hint", {Arg("band", stability.band), Arg("legend", stability.legend)});
    }

    void refresh_modes() {
        const std::string soon = text("ui.hud.mode.soon");
        for (ModeRow& row : modes) {
            row.name = text("ui.hud.mode." + row.key);
            row.hint = row.key == kStabilityMode ? stability_hint() : row.available ? std::string{} : soon;
        }
        handle.DirtyVariable("modes");
    }

    void refresh_map_title() {
        t.map_title = text("ui.hud.map_title");
        t.map_hint.clear();
        stability_tip = {};
        if (stability.available) {
            const auto title = stability.title.empty() ? text("ui.hud.mode.stability") : stability.title;
            const auto score = format_hundredths(*loc, stability.score_x100);
            const auto caption = text("ui.hud.stability.title", {Arg("title", title), Arg("value", score)});
            stability_tip.label = caption;
            stability_tip.note = stability.band;
            if (!stability.legend.empty()) {
                stability_tip.lines = {stability.legend};
            }
            if (mode == kStabilityMode) {
                t.map_title = caption;
                t.map_hint = stability_hint();
            }
        }
        handle.DirtyVariable("t");
    }

    void refresh_overlays() {
        alerts.clear();
        for (const HudAlert& alert : snapshot.alerts) {
            if (alerts.size() == 3) {
                break;
            }
            alerts.push_back(
                {text(alert.key, {Arg("a", alert.a), Arg("b", alert.b)}), alert.tone == AlertTone::Danger});
        }
        handle.DirtyVariable("alerts");
        founder_risk.visible = snapshot.founder_risk.visible;
        founder_risk.enabled = snapshot.founder_risk.can_search && bool(on_founder_search);
        founder_risk.caption = text("ui.hud.founder_risk.text");
        founder_risk.action = text("ui.hud.founder_risk.search");
        founder_risk.hint = founder_risk.enabled ? std::string{} : text("ui.hud.founder_risk.unavailable");
        handle.DirtyVariable("founder_risk");

        const auto influence = std::ranges::find(snapshot.resources, "influence", &HudResource::key);
        has_influence = influence != snapshot.resources.end() && influence->ready;
        if (!has_influence) {
            history_open = false;
            handle.DirtyVariable("history_open");
        }
        history.clear();
        t.history_title.clear();
        t.balance.clear();
        t.history_empty.clear();
        t.notice.clear();
        t.notice_note.clear();
        if (has_influence && history_open) {
            t.history_title = text("ui.hud.influence.title");
            const auto balance = snapshot.influence_balance.empty() ? format_number(*loc, influence->value)
                                                                    : snapshot.influence_balance;
            t.balance = text("ui.hud.influence.balance", {Arg("n", balance)});
            if (snapshot.influence_history.empty()) {
                t.history_empty = text("ui.hud.influence.history_empty");
            }
            for (const InfluenceEntry& entry : snapshot.influence_history) {
                if (history.size() == InfluenceEntry::kHistoryLimit) {
                    break;
                }
                history.push_back({text("ui.hud.influence.date",
                                        {Arg("day", entry.day), Arg("month", text(entry.month_key))}),
                                   text(entry.reason_key),
                                   entry.amount.empty() ? format_delta(*loc, entry.delta) : entry.amount,
                                   entry.delta < 0 || (entry.delta == 0 && entry.expense)});
            }
        } else if (has_influence && snapshot.influence_notice != InfluenceNotice::None) {
            const bool empty = snapshot.influence_notice == InfluenceNotice::Empty;
            t.notice = text(empty ? "ui.hud.influence.empty" : "ui.hud.influence.limit");
            t.notice_note = text(empty ? "ui.hud.influence.empty_note" : "ui.hud.influence.limit_note");
        }
        handle.DirtyVariable("history");
        handle.DirtyVariable("t");
    }

    void refresh() {
        t.logo = text("ui.hud.logo");
        t.house = text("ui.hud.house", {Arg("name", upper_text(snapshot.house))});
        refresh_map_title();
        t.hints = text("ui.hud.hints");
        t.goals = text("ui.campaign.goal.title");
        refresh_overlays();
        refresh_nav();
        refresh_modes();

        resources.clear();
        for (const HudResource& r : snapshot.resources) {
            ResourceRow row;
            row.key = r.key;
            row.label = text("ui.res." + r.key);
            row.value = r.key == "treasury" ? text("ui.fmt.rouble", {Arg("n", r.value)})
                                            : format_number(*loc, r.value);
            row.tone = "zero";
            switch (r.note) {
                case HudNote::Delta:
                    row.note = text(r.key == "prestige" ? "ui.hud.res.prestige.delta" : "ui.hud.res.delta",
                                    {Arg("delta", format_delta(*loc, r.delta))});
                    row.tone = r.delta == 0 ? "zero" : (r.delta < 0 ? "neg" : "pos");
                    break;
                case HudNote::Capacity:
                    row.note = text("ui.hud.res.capacity", {Arg("n", r.capacity)});
                    break;
                case HudNote::Caption:
                    row.note = text("ui.hud.res." + r.key + ".note");
                    break;
            }
            row.icon = icon_path(resource_icon(r.key), "gold");
            row.ready = r.ready;
            if (!r.ready) {
                row.value = text("ui.hud.unavailable");
                row.tone = "zero";
                if (r.note != HudNote::Caption) {
                    row.note.clear();
                }
                if (r.key == "piety") {
                    row.piety_hint = text("ui.hud.piety_hint");
                    row.note = row.piety_hint;
                }
            } else if (resource_explanation(r) != nullptr) {
                row.tip = std::string(kTipPrefix) + r.key;
            } else {
                row.tooltip = text("ui.res.tooltip",
                                   {Arg("label", row.label), Arg("value", row.value), Arg("note", row.note)});
            }
            resources.push_back(std::move(row));
        }
        handle.DirtyVariable("resources");
    }
};

HudWindow::HudWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

HudWindow::~HudWindow() {
    if (impl_ != nullptr && impl_->ui != nullptr) {
        Rml::Context* ctx = impl_->ui->context();
        if (Rml::ElementDocument* doc = impl_->find_document()) {
            doc->Close();
        }
        ctx->Update();
        ctx->RemoveDataModel(kModelName);
    }
}

core::Result<std::unique_ptr<HudWindow>> HudWindow::create(engine::UiContext& ui,
                                                           const std::filesystem::path& document,
                                                           const std::filesystem::path& icons,
                                                           const loc::Localizer& loc) {
    using R = core::Result<std::unique_ptr<HudWindow>>;
    auto impl = std::make_unique<Impl>();
    impl->ui = &ui;
    impl->loc = &loc;

    std::error_code ec;
    const std::filesystem::path rel = std::filesystem::relative(
        std::filesystem::absolute(icons), std::filesystem::absolute(document).parent_path(), ec);
    impl->icons_rel = ec ? icons.generic_string() : rel.generic_string();

    Rml::DataModelConstructor ctor = ui.context()->CreateDataModel(kModelName);
    if (!ctor) {
        return R::err(core::Error{94, "cannot create the HUD data model"});
    }
    if (auto res = ctor.RegisterStruct<ResourceRow>()) {
        res.RegisterMember("ready", &ResourceRow::ready);
        res.RegisterMember("piety_hint", &ResourceRow::piety_hint);
        res.RegisterMember("key", &ResourceRow::key);
        res.RegisterMember("label", &ResourceRow::label);
        res.RegisterMember("value", &ResourceRow::value);
        res.RegisterMember("note", &ResourceRow::note);
        res.RegisterMember("tone", &ResourceRow::tone);
        res.RegisterMember("icon", &ResourceRow::icon);
        res.RegisterMember("tooltip", &ResourceRow::tooltip);
        res.RegisterMember("tip", &ResourceRow::tip);
    }
    ctor.RegisterArray<std::vector<ResourceRow>>();
    if (auto texts = ctor.RegisterStruct<HudTexts>()) {
        texts.RegisterMember("logo", &HudTexts::logo);
        texts.RegisterMember("house", &HudTexts::house);
        texts.RegisterMember("map_title", &HudTexts::map_title);
        texts.RegisterMember("map_hint", &HudTexts::map_hint);
        texts.RegisterMember("hints", &HudTexts::hints);
        texts.RegisterMember("goals", &HudTexts::goals);
        texts.RegisterMember("history_title", &HudTexts::history_title);
        texts.RegisterMember("balance", &HudTexts::balance);
        texts.RegisterMember("history_empty", &HudTexts::history_empty);
        texts.RegisterMember("notice", &HudTexts::notice);
        texts.RegisterMember("notice_note", &HudTexts::notice_note);
    }
    if (auto alert = ctor.RegisterStruct<AlertRow>()) {
        alert.RegisterMember("caption", &AlertRow::caption);
        alert.RegisterMember("danger", &AlertRow::danger);
    }
    ctor.RegisterArray<std::vector<AlertRow>>();
    if (auto risk = ctor.RegisterStruct<FounderRiskRow>()) {
        risk.RegisterMember("visible", &FounderRiskRow::visible);
        risk.RegisterMember("enabled", &FounderRiskRow::enabled);
        risk.RegisterMember("caption", &FounderRiskRow::caption);
        risk.RegisterMember("action", &FounderRiskRow::action);
        risk.RegisterMember("hint", &FounderRiskRow::hint);
    }
    if (auto entry = ctor.RegisterStruct<HistoryRow>()) {
        entry.RegisterMember("date", &HistoryRow::date);
        entry.RegisterMember("reason", &HistoryRow::reason);
        entry.RegisterMember("delta", &HistoryRow::delta);
        entry.RegisterMember("negative", &HistoryRow::negative);
    }
    ctor.RegisterArray<std::vector<HistoryRow>>();
    if (auto item = ctor.RegisterStruct<NavRow>()) {
        item.RegisterMember("key", &NavRow::key);
        item.RegisterMember("name", &NavRow::name);
        item.RegisterMember("icon", &NavRow::icon);
        item.RegisterMember("hint", &NavRow::hint);
        item.RegisterMember("available", &NavRow::available);
    }
    ctor.RegisterArray<std::vector<NavRow>>();
    if (auto item = ctor.RegisterStruct<ModeRow>()) {
        item.RegisterMember("key", &ModeRow::key);
        item.RegisterMember("name", &ModeRow::name);
        item.RegisterMember("hint", &ModeRow::hint);
        item.RegisterMember("available", &ModeRow::available);
    }
    ctor.RegisterArray<std::vector<ModeRow>>();

    Impl* m = impl.get();
    for (int i = 0; i < kNavCount; ++i) {
        NavRow row;
        row.key = kNav[static_cast<std::size_t>(i)].key;
        m->nav.push_back(std::move(row));
    }
    m->system.key = "system";
    for (const char* key : kModes) {
        ModeRow row;
        row.key = key;
        row.available = std::string_view(key) == "political";
        m->modes.push_back(std::move(row));
    }
    m->icons = m->icons_rel;
    m->logo_icon = m->icon_path("shield", "gold");

    ctor.Bind("t", &m->t);
    ctor.Bind("logo_icon", &m->logo_icon);
    ctor.Bind("resources", &m->resources);
    ctor.Bind("alerts", &m->alerts);
    ctor.Bind("founder_risk", &m->founder_risk);
    ctor.BindEventCallback("founder_search", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        if (m->snapshot.founder_risk.visible && m->snapshot.founder_risk.can_search && m->on_founder_search)
            m->on_founder_search(m->snapshot.founder_risk.member);
    });
    ctor.Bind("history", &m->history);
    ctor.Bind("history_open", &m->history_open);
    ctor.Bind("has_goals", &m->has_goals);
    ctor.BindEventCallback("toggle_history",
                           [m](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& args) {
                               if (args.empty()) {
                                   return;
                               }
                               const auto key = args[0].Get<Rml::String>();
                               if (key == "treasury") {
                                   const auto& resources = m->snapshot.resources;
                                   const auto resource = std::ranges::find(resources, key, &HudResource::key);
                                   if (resource != resources.end() && resource->ready && m->on_treasury) {
                                       event.StopPropagation();
                                       auto handler = m->on_treasury;
                                       handler();
                                   }
                               } else if (key == "influence" && m->has_influence) {
                                   m->history_open = !m->history_open;
                                   m->handle.DirtyVariable("history_open");
                                   m->refresh_overlays();
                               }
                           });
    ctor.Bind("nav", &m->nav);
    ctor.Bind("system", &m->system);
    ctor.Bind("active", &m->active);
    ctor.Bind("modes", &m->modes);
    ctor.Bind("mode", &m->mode);
    ctor.Bind("has_stability", &m->stability.available);
    m->handle = ctor.GetModelHandle();
    ctor.BindEventCallback("nav", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty() && m->on_nav) {
            if (NavRow* row = m->find_nav(args[0].Get<Rml::String>()); row != nullptr && row->available) {
                m->on_nav(row->key);
            }
        }
    });
    ctor.BindEventCallback("mode", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->press_mode(args[0].Get<Rml::String>());
        }
    });
    ctor.BindEventCallback("goals", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        if (m->on_goals) {
            m->on_goals();
        }
    });

    Rml::ElementDocument* loaded = ui.load_document(document);
    if (loaded == nullptr) {
        ui.context()->RemoveDataModel(kModelName);
        m->ui = nullptr;
        return R::err(core::Error{95, "cannot load the HUD document " + document.generic_string()});
    }
    m->source_url = loaded->GetSourceURL();
    auto window = std::unique_ptr<HudWindow>(new HudWindow(std::move(impl)));
    window->set_snapshot(HudSnapshot{});
    return R::ok(std::move(window));
}

void HudWindow::set_snapshot(const HudSnapshot& snapshot) {
    impl_->snapshot = snapshot;
    impl_->refresh();
}

void HudWindow::relocalize() {
    impl_->refresh();
}

const HudSnapshot& HudWindow::snapshot() const {
    return impl_->snapshot;
}

const Explanation* HudWindow::explanation(std::string_view key) const {
    if (!key.starts_with(kTipPrefix)) {
        return nullptr;
    }
    key.remove_prefix(kTipPrefix.size());
    if (key == kStabilityMode) {
        return impl_->stability.available ? &impl_->stability_tip : nullptr;
    }
    const auto& resources = impl_->snapshot.resources;
    const auto resource = std::ranges::find(resources, key, &HudResource::key);
    return resource == resources.end() ? nullptr : resource_explanation(*resource);
}

std::string_view HudWindow::nav_key(int index) {
    return index >= 0 && index <= kNavCount ? kNav[static_cast<std::size_t>(index)].key : std::string_view{};
}

std::string HudWindow::nav_name(int index) const {
    if (index < 0 || index > kNavCount) {
        return {};
    }
    return index == kNavCount ? impl_->system.name : impl_->nav[static_cast<std::size_t>(index)].name;
}

void HudWindow::set_active_nav(std::string_view key) {
    if (impl_->active != key) {
        impl_->active = std::string(key);
        impl_->handle.DirtyVariable("active");
        impl_->refresh_nav();
    }
}

std::string_view HudWindow::active_nav() const {
    return impl_->active;
}

void HudWindow::set_nav_available(std::string_view key, bool available) {
    if (NavRow* row = impl_->find_nav(key); row != nullptr && row->available != available) {
        row->available = available;
        impl_->refresh_nav();
    }
}

bool HudWindow::nav_available(std::string_view key) const {
    const NavRow* row = impl_->find_nav(key);
    return row != nullptr && row->available;
}

void HudWindow::set_nav_handler(std::function<void(const std::string&)> handler) {
    impl_->on_nav = std::move(handler);
}

void HudWindow::press_nav(std::string_view key) {
    if (const NavRow* row = impl_->find_nav(key); row != nullptr && row->available && impl_->on_nav) {
        impl_->on_nav(row->key);
    }
}

std::string_view HudWindow::mode_key(int index) {
    return index >= 0 && index < kModeCount ? kModes[static_cast<std::size_t>(index)] : std::string_view{};
}

void HudWindow::set_map_mode(std::string_view key) {
    if (impl_->mode != key && impl_->find_mode(key) != nullptr) {
        impl_->mode = std::string(key);
        impl_->handle.DirtyVariable("mode");
        impl_->refresh_map_title();
    }
}

void HudWindow::set_stability_map(const StabilityMapView& view) {
    auto& current = impl_->stability;
    StabilityMapStatus next;
    if (view.available) {
        next = {true, view.stability_x100, view.title, view.legend, view.band_name};
    }
    if (next == current) {
        return;
    }
    if (next.available != current.available) {
        if (next.available) {
            impl_->modes.push_back({std::string(kStabilityMode), {}, {}, true});
        } else {
            impl_->modes.pop_back();
        }
        impl_->handle.DirtyVariable("has_stability");
    }
    current = std::move(next);
    impl_->refresh_modes();
    if (!current.available && impl_->mode == kStabilityMode) {
        set_map_mode("political");
    } else {
        impl_->refresh_map_title();
    }
}

std::string_view HudWindow::map_mode() const {
    return impl_->mode;
}

void HudWindow::set_mode_available(std::string_view key, bool available) {
    if (key == kStabilityMode) {
        return;
    }
    if (ModeRow* row = impl_->find_mode(key); row != nullptr && row->available != available) {
        row->available = available;
        impl_->refresh_modes();
    }
}

bool HudWindow::mode_available(std::string_view key) const {
    for (const ModeRow& row : impl_->modes) {
        if (row.key == key) {
            return row.available;
        }
    }
    return false;
}

std::string_view HudWindow::next_mode() const {
    std::size_t current = 0;
    for (std::size_t i = 0; i < impl_->modes.size(); ++i) {
        if (impl_->modes[i].key == impl_->mode) {
            current = i;
        }
    }
    for (std::size_t step = 1; step <= impl_->modes.size(); ++step) {
        const auto next = (current + step) % impl_->modes.size();
        const ModeRow& row = impl_->modes[next];
        if (row.available) {
            return row.key == kStabilityMode ? kStabilityMode : mode_key(static_cast<int>(next));
        }
    }
    return impl_->mode;
}

void HudWindow::set_mode_handler(std::function<void(const std::string&)> handler) {
    impl_->on_mode = std::move(handler);
}

void HudWindow::press_mode(std::string_view key) {
    impl_->press_mode(key);
}

void HudWindow::set_treasury_handler(std::function<void()> handler) {
    impl_->on_treasury = std::move(handler);
}

void HudWindow::set_goals_handler(std::function<void()> handler) {
    impl_->on_goals = std::move(handler);
    const bool available = static_cast<bool>(impl_->on_goals);
    if (impl_->has_goals != available) {
        impl_->has_goals = available;
        impl_->handle.DirtyVariable("has_goals");
    }
}

void HudWindow::set_founder_search_handler(std::function<void(std::uint32_t)> handler) {
    impl_->on_founder_search = std::move(handler);
    impl_->refresh_overlays();
}

Rml::ElementDocument* HudWindow::document() const {
    return impl_->find_document();
}

void HudWindow::show(bool visible) {
    if (Rml::ElementDocument* doc = impl_->find_document()) {
        if (visible) {
            doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        } else {
            if (impl_->history_open) {
                impl_->history_open = false;
                impl_->handle.DirtyVariable("history_open");
                impl_->refresh_overlays();
            }
            doc->Hide();
        }
    }
}

}  // namespace pat::ui
