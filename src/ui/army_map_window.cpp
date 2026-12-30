#include "pat/ui/army_map_window.hpp"

#include "pat/ui/text.hpp"

#include <RmlUi/Core.h>

#include <array>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace pat::ui {
namespace {
constexpr const char* kModel = "army_map";
using loc::Arg;

struct Marker {
    std::string key, tip, label, left = "0px", top = "0px", open_label;
    std::uint32_t province = 0;
    int lane = 0, side = 0;
    bool visible = false, own = false, marching = false, deficit = false, rebel = false;
};
struct Segment {
    std::uint32_t from = 0, to = 0;
    std::string left = "0px", top = "0px", width = "0px", rotation = "rotate(0rad)";
    bool visible = false, marching = false;
};
enum class Destination { Province, Siege, Regiment, Roster };
struct Target {
    Destination kind = Destination::Province;
    std::uint32_t id = 0;
};
struct Point {
    float x = 0, y = 0;
    bool valid = false;
};
std::string pixels(float value) {
    return std::to_string(value) + "px";
}
}  // namespace

struct ArmyMapWindow::Impl {
    Rml::DataTypeRegister types;
    engine::UiContext* ui = nullptr;
    const loc::Localizer* loc = nullptr;
    Rml::DataModelHandle model;
    Handlers handlers;
    MapMarkersView view;
    std::vector<Marker> stacks, supplies, forts, unrest;
    std::vector<Segment> routes;
    std::map<std::string, Target> targets;
    std::map<std::string, Explanation> tips;
    std::set<std::string> active;
    std::string title, supply_label, fort_label, unrest_label, roster_label, close_label;
    std::string house_label, crown_label, rebels_label, route_label;
    bool opened = false, supply_on = false, fort_on = true, unrest_on = false;

    ~Impl() {
        if (!ui)
            return;
        if (auto* doc = document()) {
            doc->Close();
            ui->context()->Update();
        }
        ui->context()->RemoveDataModel(kModel);
    }
    Rml::ElementDocument* document() const { return ui->context()->GetDocument(kModel); }
    std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return loc->format("ui.army_map." + std::string(key), args);
    }
    std::string number(std::int64_t n) const { return format_number(*loc, n); }
    std::string percent(std::int64_t pm) const {
        return loc->format("ui.fmt.percent", {Arg("value", format_hundredths(*loc, pm * 10))});
    }
    std::string province_name(std::uint32_t id) const {
        for (const auto& province : view.provinces)
            if (province.map_province == id)
                return province.name;
        return text("province");
    }
    void add_term(Explanation& tip, std::string label, std::string value) const {
        tip.terms.emplace_back(std::move(label), std::move(value), "", std::vector<Explanation>{});
    }
    Marker marker(std::uint32_t province,
                  std::string key,
                  std::string label,
                  int lane,
                  Target target,
                  Explanation tip) {
        Marker m;
        m.province = province;
        m.key = std::move(key);
        m.tip = "military:" + m.key;
        m.label = std::move(label);
        m.lane = lane;
        targets.emplace(m.key, target);
        tips.emplace(m.key, std::move(tip));
        return m;
    }
    void refresh() {
        stacks.clear();
        supplies.clear();
        forts.clear();
        unrest.clear();
        routes.clear();
        targets.clear();
        tips.clear();
        active.clear();
        title = view.title.empty() ? text("title") : view.title;
        supply_label = view.supply_label.empty() ? text("supply") : view.supply_label;
        fort_label = view.fortification_label.empty() ? text("fortifications") : view.fortification_label;
        unrest_label = view.unrest_label.empty() ? text("unrest") : view.unrest_label;
        roster_label = text("roster");
        close_label = text("close");
        house_label = text("house");
        crown_label = text("crown");
        rebels_label = text("rebels");
        route_label = text("route");
        std::map<std::uint32_t, int> lanes;
        for (const auto& stack : view.stacks) {
            const auto key = "stack:" + std::to_string(stack.map_province) + ":" +
                             std::to_string(static_cast<unsigned>(stack.side)) + ":" +
                             std::to_string(stack.owner_id);
            Explanation tip;
            tip.label = stack.owner;
            tip.note = province_name(stack.map_province);
            tip.headline = text("people", {Arg("n", number(static_cast<std::int64_t>(stack.people)))});
            add_term(tip, text("regiments"), number(static_cast<std::int64_t>(stack.armies.size())));
            constexpr std::array<const char*, 4> branches{"army.branch.infantry",
                                                          "army.branch.cavalry",
                                                          "army.branch.artillery",
                                                          "army.branch.irregular"};
            for (std::size_t i = 0; i < branches.size(); ++i)
                add_term(
                    tip, loc->format(branches[i]), number(static_cast<std::int64_t>(stack.composition[i])));
            tip.lines.push_back(text(stack.marching ? "marching" : "stationary"));
            if (stack.own) {
                for (const auto& route : view.routes)
                    for (auto army : stack.armies)
                        if (route.army == army && !route.arrival.empty())
                            tip.lines.push_back(text("arrival", {Arg("date", route.arrival)}));
            }
            tip.footer = text("pick_hint");
            const auto side = stack.side == MilitaryMapSide::House   ? text("house_short")
                              : stack.side == MilitaryMapSide::Crown ? text("crown_short")
                                                                     : text("rebels_short");
            auto m = marker(stack.map_province,
                            key,
                            side + " · " + number(static_cast<std::int64_t>(stack.people)),
                            lanes[stack.map_province]++,
                            {Destination::Province, stack.map_province},
                            std::move(tip));
            m.side = static_cast<int>(stack.side);
            m.own = stack.own && !stack.armies.empty();
            m.marching = stack.marching;
            m.open_label = text(stack.armies.size() == 1 ? "open_regiment" : "open_roster");
            if (m.own) {
                const auto open_key = key + ":open";
                targets.emplace(open_key,
                                stack.armies.size() == 1 ? Target{Destination::Regiment, stack.armies.front()}
                                                         : Target{Destination::Roster, 0});
                Explanation open_tip;
                open_tip.label = m.open_label;
                open_tip.note = stack.owner;
                tips.emplace(open_key, std::move(open_tip));
            }
            stacks.push_back(std::move(m));
        }
        for (const auto& province : view.provinces) {
            const auto suffix = std::to_string(province.map_province);
            // Separate badges preserve the distinction between capacity, fortification and unrest.
            // Their lanes continue below all visible stacks in the same province.
            const auto lane = lanes[province.map_province];
            if (province.supply) {
                const auto& s = *province.supply;
                auto tip = s.breakdown;
                if (tip.label.empty())
                    tip.label = supply_label;
                tip.note = province.name + (s.scope.empty() ? "" : " · " + s.scope);
                tip.headline = percent(s.cover_pm);
                add_term(tip, text("supply_limit"), number(s.limit));
                add_term(tip, text("visible_need"), number(s.visible_need));
                tip.footer = text("visible_only");
                auto m = marker(province.map_province,
                                "supply:" + suffix,
                                text("supply_badge", {Arg("n", number(s.limit))}),
                                lane,
                                {Destination::Province, province.map_province},
                                std::move(tip));
                m.deficit = s.cover_pm < 1000;
                supplies.push_back(std::move(m));
            }
            if (province.fortress || province.siege) {
                Explanation tip;
                tip.label = province.name;
                tip.note = fort_label;
                std::string label;
                Target target{Destination::Province, province.map_province};
                if (province.fortress) {
                    const auto& f = *province.fortress;
                    add_term(tip, text("fort_level"), number(f.level));
                    add_term(tip, text("walls"), percent(f.wall_pm));
                    add_term(tip, text("garrison"), number(f.garrison));
                    if (f.rebel_held)
                        tip.lines.push_back(text("rebel_held"));
                    label = text("fort_badge", {Arg("n", number(f.level))});
                }
                if (province.siege) {
                    const auto& s = *province.siege;
                    label = text("siege_badge", {Arg("n", percent(s.progress_pm))});
                    add_term(tip, text("siege_progress"), percent(s.progress_pm));
                    tip.lines.push_back(s.besieger);
                    if (s.breached)
                        tip.lines.push_back(text("breached"));
                    if (s.starving)
                        tip.lines.push_back(text("starving"));
                    tip.footer = text("open_siege");
                    target = {Destination::Siege, s.siege};
                }
                auto m = marker(province.map_province, "fort:" + suffix, label, lane, target, std::move(tip));
                m.rebel = province.fortress && province.fortress->rebel_held;
                forts.push_back(std::move(m));
            }
            if (province.unrest_x100) {
                const auto value = format_hundredths(*loc, *province.unrest_x100);
                Explanation tip;
                tip.label = unrest_label;
                tip.note = province.name;
                tip.headline = text("score", {Arg("n", value)});
                auto m = marker(province.map_province,
                                "unrest:" + suffix,
                                text("unrest_badge", {Arg("n", value)}),
                                lane,
                                {Destination::Province, province.map_province},
                                std::move(tip));
                unrest.push_back(std::move(m));
            }
        }
        for (const auto& route : view.routes)
            for (std::size_t i = 1; i < route.map_provinces.size(); ++i) {
                Segment s;
                s.from = route.map_provinces[i - 1];
                s.to = route.map_provinces[i];
                s.marching = route.marching;
                routes.push_back(std::move(s));
            }
        model.DirtyAllVariables();
    }
    void hide() {
        opened = false;
        active.clear();
        if (auto* doc = document())
            doc->Hide();
    }
    void toggle(const std::string& kind) {
        if (!opened)
            return;
        if (kind == "supply")
            supply_on = !supply_on;
        else if (kind == "fort")
            fort_on = !fort_on;
        else if (kind == "unrest")
            unrest_on = !unrest_on;
        model.DirtyVariable("supply_on");
        model.DirtyVariable("fort_on");
        model.DirtyVariable("unrest_on");
        // Off badges stop accepting stale clicks immediately, before the next projection frame.
        for (const auto& m : supplies)
            if (!supply_on)
                active.erase(m.key);
        for (const auto& m : forts)
            if (!fort_on)
                active.erase(m.key);
        for (const auto& m : unrest)
            if (!unrest_on)
                active.erase(m.key);
    }
    void act(const std::string& key) {
        if (!opened)
            return;
        if (key == "close") {
            hide();
            if (handlers.close)
                handlers.close();
            return;
        }
        if (key == "roster") {
            if (handlers.roster)
                handlers.roster();
            return;
        }
        if (!active.contains(key))
            return;
        const auto it = targets.find(key);
        if (it == targets.end())
            return;
        const auto target = it->second;
        switch (target.kind) {
            case Destination::Province:
                if (handlers.pick)
                    handlers.pick(target.id);
                break;
            case Destination::Siege:
                if (handlers.siege)
                    handlers.siege(target.id);
                break;
            case Destination::Regiment:
                if (handlers.regiment)
                    handlers.regiment(target.id);
                break;
            case Destination::Roster:
                if (handlers.roster)
                    handlers.roster();
                break;
        }
    }
    void project(const Projection& projection) {
        if (!opened)
            return;
        active.clear();
        std::map<std::uint32_t, Point> points;
        const auto point = [&](std::uint32_t id) -> const Point& {
            auto [it, inserted] = points.try_emplace(id);
            if (inserted && projection && id != 0) {
                auto& p = it->second;
                p.valid = projection(id, p.x, p.y) && std::isfinite(p.x) && std::isfinite(p.y);
            }
            return it->second;
        };
        const float scale = ui->context()->GetDensityIndependentPixelRatio();
        const auto size = ui->context()->GetDimensions();
        const auto place = [&](Marker& m, int offset, bool enabled) {
            const auto& p = point(m.province);
            const float x = p.x - 61.0f * scale;
            const float y = p.y - 17.0f * scale + static_cast<float>(m.lane + offset) * 40.0f * scale;
            const bool in_row = enabled && p.valid && y < static_cast<float>(size.y) && y + 34.0f * scale > 0;
            const bool marker_visible = in_row && x < static_cast<float>(size.x) && x + 122.0f * scale > 0;
            const bool open_visible =
                in_row && m.own && x + 126.0f * scale < static_cast<float>(size.x) && x + 156.0f * scale > 0;
            m.visible = marker_visible || open_visible;
            m.left = pixels(x);
            m.top = pixels(y);
            if (marker_visible)
                active.insert(m.key);
            if (open_visible)
                active.insert(m.key + ":open");
        };
        for (auto& m : stacks)
            place(m, 0, true);
        for (auto& m : supplies)
            place(m, 0, supply_on);
        for (auto& m : forts)
            place(m, supply_on ? 1 : 0, fort_on);
        for (auto& m : unrest)
            place(m, (supply_on ? 1 : 0) + (fort_on ? 1 : 0), unrest_on);
        for (auto& s : routes) {
            const auto& a = point(s.from);
            const auto& b = point(s.to);
            const float dx = b.x - a.x, dy = b.y - a.y;
            const float length = std::hypot(dx, dy);
            s.visible = a.valid && b.valid && length > 1.0f;
            s.left = pixels(a.x);
            s.top = pixels(a.y);
            s.width = pixels(length);
            s.rotation = "rotate(" + std::to_string(std::atan2(dy, dx)) + "rad)";
        }
        model.DirtyVariable("stacks");
        model.DirtyVariable("supplies");
        model.DirtyVariable("forts");
        model.DirtyVariable("unrest");
        model.DirtyVariable("routes");
    }
};

ArmyMapWindow::ArmyMapWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ArmyMapWindow::~ArmyMapWindow() = default;

core::Result<std::unique_ptr<ArmyMapWindow>> ArmyMapWindow::create(engine::UiContext& ui,
                                                                   const std::filesystem::path& document,
                                                                   const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<ArmyMapWindow>>;
    auto m = std::make_unique<Impl>();
    auto ctor = ui.context()->CreateDataModel(kModel, &m->types);
    if (!ctor)
        return Result::err(core::Error{100, "cannot create the army map data model"});
    m->ui = &ui;
    m->loc = &loc;
    if (auto row = ctor.RegisterStruct<Marker>()) {
        row.RegisterMember("key", &Marker::key);
        row.RegisterMember("tip", &Marker::tip);
        row.RegisterMember("label", &Marker::label);
        row.RegisterMember("left", &Marker::left);
        row.RegisterMember("top", &Marker::top);
        row.RegisterMember("open_label", &Marker::open_label);
        row.RegisterMember("side", &Marker::side);
        row.RegisterMember("visible", &Marker::visible);
        row.RegisterMember("own", &Marker::own);
        row.RegisterMember("marching", &Marker::marching);
        row.RegisterMember("deficit", &Marker::deficit);
        row.RegisterMember("rebel", &Marker::rebel);
    }
    if (auto row = ctor.RegisterStruct<Segment>()) {
        row.RegisterMember("left", &Segment::left);
        row.RegisterMember("top", &Segment::top);
        row.RegisterMember("width", &Segment::width);
        row.RegisterMember("rotation", &Segment::rotation);
        row.RegisterMember("visible", &Segment::visible);
        row.RegisterMember("marching", &Segment::marching);
    }
    ctor.RegisterArray<std::vector<Marker>>();
    ctor.RegisterArray<std::vector<Segment>>();
    ctor.Bind("stacks", &m->stacks);
    ctor.Bind("supplies", &m->supplies);
    ctor.Bind("forts", &m->forts);
    ctor.Bind("unrest", &m->unrest);
    ctor.Bind("routes", &m->routes);
    ctor.Bind("title", &m->title);
    ctor.Bind("supply_label", &m->supply_label);
    ctor.Bind("fort_label", &m->fort_label);
    ctor.Bind("unrest_label", &m->unrest_label);
    ctor.Bind("roster_label", &m->roster_label);
    ctor.Bind("close_label", &m->close_label);
    ctor.Bind("house_label", &m->house_label);
    ctor.Bind("crown_label", &m->crown_label);
    ctor.Bind("rebels_label", &m->rebels_label);
    ctor.Bind("route_label", &m->route_label);
    ctor.Bind("supply_on", &m->supply_on);
    ctor.Bind("fort_on", &m->fort_on);
    ctor.Bind("unrest_on", &m->unrest_on);
    m->model = ctor.GetModelHandle();
    auto* impl = m.get();
    ctor.BindEventCallback("act", [impl](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty())
            impl->act(args.front().Get<Rml::String>());
    });
    ctor.BindEventCallback("toggle", [impl](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty())
            impl->toggle(args.front().Get<Rml::String>());
    });
    ctor.BindEventCallback("key", [impl](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&) {
        if (e.GetParameter<int>("key_identifier", 0) == Rml::Input::KI_ESCAPE) {
            e.StopPropagation();
            impl->act("close");
        }
    });
    auto* doc = ui.load_document(document);
    if (!doc || doc->GetId() != kModel) {
        if (doc)
            doc->Close();
        return Result::err(core::Error{98, "cannot open the army map document"});
    }
    doc->Hide();
    return Result::ok(std::unique_ptr<ArmyMapWindow>(new ArmyMapWindow(std::move(m))));
}

void ArmyMapWindow::set_handlers(Handlers handlers) {
    impl_->handlers = std::move(handlers);
}
void ArmyMapWindow::show(const MapMarkersView& view) {
    auto& m = *impl_;
    if (m.opened && m.view == view)
        return;
    m.view = view;
    m.opened = view.available;
    m.refresh();
    if (m.opened)
        m.document()->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
    else
        m.hide();
}
void ArmyMapWindow::update(const Projection& projection) {
    impl_->project(projection);
}
void ArmyMapWindow::close() {
    impl_->hide();
}
Rml::ElementDocument* ArmyMapWindow::document() const {
    return impl_->document();
}
std::optional<Explanation> ArmyMapWindow::tooltip(std::string_view key) const {
    constexpr std::string_view prefix = "military:";
    if (!impl_->opened || !key.starts_with(prefix))
        return std::nullopt;
    const auto path = split_tooltip_path(key.substr(prefix.size()));
    if (!impl_->active.contains(std::string(path.key)))
        return std::nullopt;
    const auto it = impl_->tips.find(std::string(path.key));
    if (it == impl_->tips.end())
        return std::nullopt;
    const auto* node = find_term(it->second, path.terms);
    return node ? std::optional<Explanation>(*node) : std::nullopt;
}

}  // namespace pat::ui
