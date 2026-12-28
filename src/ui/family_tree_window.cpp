#include "pat/ui/family_tree_window.hpp"

#include "pat/ui/family_tree_layout.hpp"
#include "pat/ui/text.hpp"

#include <algorithm>
#include <initializer_list>
#include <limits>
#include <optional>
#include <unordered_map>
#include <utility>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {
constexpr int kViewportWidth = 974;
constexpr int kViewportHeight = 578;
// Buffer cards and lines outside the fixed clip so short pans can move the layer as a whole.
constexpr int kLayerPaddingX = 300;
constexpr int kLayerPaddingY = 180;
constexpr int kLayerWidth = kViewportWidth + 2 * kLayerPaddingX;
constexpr int kLayerHeight = kViewportHeight + 2 * kLayerPaddingY;
constexpr float kDragThreshold = 4;

bool intersects_card(const FamilyNode& node, int x, int y, int width, int height) {
    return node.x + kFamilyCardWidth > x && node.y + kFamilyCardHeight > y && node.x < x + width &&
           node.y < y + height;
}

std::string dp(int value) {
    return std::to_string(value) + "dp";
}
struct CardRow {
    int index = 0;
    std::string id, key, left, top, name, initials, years, badge;
    bool selected = false, archived = false, head = false, heir = false, children = false;
    std::size_t node = 0;
    bool in_view = false;
};
struct LineRect {
    int x, y, width, height;
    bool spouses;
};

struct Connections {
    std::vector<LineRect> rects;
    std::size_t revision = 0;
};

// One mesh in layer coordinates. Panning within the buffer only changes the draw offset.
class ConnectionLayer final : public Rml::Element {
public:
    explicit ConnectionLayer(std::shared_ptr<const Connections> lines)
        : Element("div"), lines_(std::move(lines)) {
        SetClass("family-connections", true);
    }

private:
    // The document owns this programmatic child through ElementPtr, without a global tag instancer.
    void Release() override { delete this; }

    void OnRender() override {
        const auto scale = GetContext()->GetDensityIndependentPixelRatio();
        const auto& style = GetComputedValues();
        const auto descent = GetParentNode()->GetComputedValues().color().ToPremultiplied(style.opacity());
        const auto marriage = style.color().ToPremultiplied(style.opacity());
        if (revision_ != lines_->revision || scale_ != scale || descent_ != descent ||
            marriage_ != marriage) {
            revision_ = lines_->revision;
            scale_ = scale;
            descent_ = descent;
            marriage_ = marriage;
            Rml::Mesh mesh;
            mesh.vertices.reserve(4 * lines_->rects.size());
            mesh.indices.reserve(6 * lines_->rects.size());
            for (const auto& r : lines_->rects) {
                Rml::MeshUtilities::GenerateQuad(mesh,
                                                 {r.x * scale, r.y * scale},
                                                 {r.width * scale, r.height * scale},
                                                 r.spouses ? marriage : descent);
            }
            geometry_ =
                mesh.indices.empty() ? Rml::Geometry{} : GetRenderManager()->MakeGeometry(std::move(mesh));
        }
        if (geometry_)
            geometry_.Render(GetAbsoluteOffset());
    }

    std::shared_ptr<const Connections> lines_;
    std::size_t revision_ = 0;
    float scale_ = 0;
    Rml::ColourbPremultiplied descent_{}, marriage_{};
    Rml::Geometry geometry_;
};
struct RelativeRow {
    int index = 0;
    std::string name, role;
};
struct TreeDrag {
    Rml::Vector2f anchor;
    bool moved = false;
};
}  // namespace

struct FamilyTreeWindow::Impl {
    detail::ReviewSheet sheet;
    FamilyTreeSnapshot tree;
    FamilyTreeFilter filter;
    FamilyLayout layout;
    std::unordered_map<FamilyId, std::size_t> people;
    std::vector<CardRow> cards;
    std::shared_ptr<Connections> lines = std::make_shared<Connections>();
    std::vector<RelativeRow> relatives;
    FamilyId selection;
    int pan_x = 0, pan_y = 0;
    std::optional<TreeDrag> drag;
    int layer_x = 0, layer_y = 0;
    int shown = -1;
    bool living = false, branch = false, can_open = false, has_selection = false;
    bool has_children = false, has_head = false, has_heir = false;
    bool show_match = false, match_available = false, can_arrange_match = false;
    std::function<void(FamilyId)> open_handler;
    bool include_archived = false;
    std::function<void(FamilyId)> marriage_handler;
    std::function<void(bool)> book_handler;
    bool has_book = false;
    bool has_standing = false;
    std::function<void()> close_handler;

    std::string text(const std::string& key, std::initializer_list<loc::Arg> args = {}) const {
        return sheet.loc->format("ui.family_tree." + key, args);
    }
    const FamilyPerson* person(FamilyId id) const {
        const auto it = people.find(id);
        return it == people.end() ? nullptr : &tree.people[it->second];
    }
    bool may_open(const FamilyPerson* p) const {
        return open_handler && p && (!p->archived || include_archived);
    }
    const std::string& full_name(const FamilyPerson& p) const {
        return p.full_name.empty() ? p.name : p.full_name;
    }
    std::string years(const FamilyPerson& p) const {
        if (p.archived)
            return sheet.loc->format("ui.family_tree.years",
                                     {loc::Arg("birth", p.birth_year), loc::Arg("death", p.death_year)});
        return sheet.loc->format("ui.family_tree.age", {loc::Arg("age", p.age)});
    }
    std::string badge(const FamilyPerson& p) const {
        if (p.id == tree.head)
            return text("head");
        if (p.id == tree.heir)
            return text("heir");
        if (p.archived)
            return text("archive");
        return text(p.member ? "member" : "relative");
    }
    FamilyMatchState heir_match_state() const {
        const auto* heir = person(tree.heir);
        return tree.heir.valid() && heir && !heir->archived ? tree.heir_match.state
                                                            : FamilyMatchState::Hidden;
    }
    bool can_arrange_marriage() const {
        return marriage_handler && heir_match_state() == FamilyMatchState::Available;
    }
    void update_marriage_notice() {
        const auto state = heir_match_state();
        show_match = state != FamilyMatchState::Hidden;
        match_available = state == FamilyMatchState::Available;
        can_arrange_match = can_arrange_marriage();
        if (!show_match)
            return;

        auto& f = sheet.fields;
        f["match_caption"] = text(match_available ? "match_attention" : "match_progress");
        if (match_available) {
            f["match_title"] = text("match_available_title");
            f["match_body"] = text("match_available_body");
            f["match_action"] = text("match_find");
            f["match_help"] = text("match_unavailable_help");
            return;
        }

        const bool outgoing = state == FamilyMatchState::Outgoing;
        const auto& house = tree.heir_match.other_house;
        f["match_title"] = text(outgoing ? "match_outgoing_title" : "match_incoming_title");
        f["match_body"] = house.empty() ? text(outgoing ? "match_outgoing_body" : "match_incoming_body")
                                        : text(outgoing ? "match_outgoing_house" : "match_incoming_house",
                                               {loc::Arg("house", house)});
        f["match_action"] = text(outgoing ? "match_outgoing_action" : "match_incoming_action");
        f["match_help"] = text(outgoing ? "match_outgoing_help" : "match_incoming_help");
    }
    void details() {
        auto& f = sheet.fields;
        relatives.clear();
        const auto* p = person(selection);
        has_selection = p != nullptr;
        can_open = may_open(p);
        f["selected_name"] = p ? full_name(*p) : text("no_selection");
        f["selected_initials"] = p ? monogram(full_name(*p)) : "";
        f["selected_years"] = p ? years(*p) : "";
        f["selected_badge"] = p ? badge(*p) : "";
        f["selected_note"] = p && p->archived ? text("archive_note") : text("selection_note");
        f["collapse_label"] = text(std::find(filter.collapsed.begin(), filter.collapsed.end(), selection) ==
                                           filter.collapsed.end()
                                       ? "collapse"
                                       : "unfold");
        const auto add = [&](FamilyId id, const char* role) {
            if (const auto* relative = person(id))
                relatives.push_back({static_cast<int>(people.at(id)), full_name(*relative), text(role)});
        };
        if (p) {
            add(p->father, "father");
            add(p->mother, "mother");
            add(p->spouse, "spouse");
            for (const auto former : p->former_spouses)
                add(former, "former_spouse");
            for (const auto& child : tree.people)
                if (child.father == selection || child.mother == selection)
                    add(child.id, "child");
        }
        f["relations_empty"] = relatives.empty() ? text("no_relations") : "";
        const auto* head = person(tree.head);
        const auto* heir = person(tree.heir);
        f["head_name"] = head ? full_name(*head) : text("unknown");
        f["heir_name"] = heir ? full_name(*heir) : text("no_heir");
        f["heir_note"] = heir ? years(*heir) : text("no_heir_note");
        has_head = head != nullptr;
        has_heir = heir != nullptr;
        has_children = p && std::any_of(tree.people.begin(), tree.people.end(), [&](const auto& child) {
                           return child.father == selection || child.mother == selection;
                       });
        sheet.model.DirtyAllVariables();
    }
    void populate_layer() {
        layer_x = pan_x - kLayerPaddingX;
        layer_y = pan_y - kLayerPaddingY;
        shown = -1;
        cards.clear();
        lines->rects.clear();
        ++lines->revision;
        for (std::size_t i = 0; i < layout.nodes.size(); ++i) {
            const auto& n = layout.nodes[i];
            if (!intersects_card(n, layer_x, layer_y, kLayerWidth, kLayerHeight))
                continue;
            const auto* p = person(n.id);
            if (!p)
                continue;
            cards.push_back({static_cast<int>(people.at(n.id)),
                             "family-person-" + std::to_string(n.id.value()),
                             std::to_string(n.id.value()),
                             dp(n.x - layer_x),
                             dp(n.y - layer_y),
                             p->name,
                             monogram(full_name(*p)),
                             years(*p),
                             badge(*p),
                             n.id == selection,
                             p->archived,
                             n.id == tree.head,
                             n.id == tree.heir,
                             n.has_children,
                             i});
        }
        for (const auto& l : layout.lines) {
            const int left = std::min(l.x1, l.x2) - layer_x, top = std::min(l.y1, l.y2) - layer_y;
            const int right = std::max(l.x1, l.x2) - layer_x, bottom = std::max(l.y1, l.y2) - layer_y;
            if (right < 0 || bottom < 0 || left >= kLayerWidth || top >= kLayerHeight)
                continue;
            // Clip before converting the layer to device pixels.
            const int x = std::max(0, left), y = std::max(0, top);
            lines->rects.push_back({x,
                                    y,
                                    std::max(2, std::min(kLayerWidth, right) - x),
                                    std::max(2, std::min(kLayerHeight, bottom) - y),
                                    l.spouses});
        }
        sheet.fields["empty"] = layout.nodes.empty() ? text("empty") : "";
        living = filter.living_only;
        branch = filter.branch.valid();
    }
    void update_position() {
        auto& caption = sheet.fields["position"];
        auto previous = std::move(caption);
        caption = sheet.loc->format(
            "ui.family_tree.position",
            {loc::Arg("shown", shown), loc::Arg("total", static_cast<int>(layout.nodes.size()))});
        sheet.model.DirtyVariable("position");

        // This absolute label cannot affect its siblings. Reformat just its text when a card
        // crosses the viewport, retaining the normal binding for first layout and hot reload.
        auto* doc = sheet.document();
        auto* label = doc ? doc->GetElementById("family-position") : nullptr;
        if (!label || label->GetNumChildren() != 1 || !label->GetOffsetParent())
            return;
        auto* text_node = dynamic_cast<Rml::ElementText*>(label->GetChild(0));
        auto* parent = label->GetOffsetParent();
        const auto size = parent->GetBox().GetSize(Rml::BoxArea::Padding);
        if (!text_node || label->GetPosition() != Rml::Style::Position::Absolute ||
            text_node->GetText() != previous || size.x <= 0 || size.y <= 0)
            return;
        text_node->SuppressAutoLayout();
        text_node->SetText(caption);
        Rml::ElementUtilities::FormatElement(label, size);
        label->SetOffset(label->GetRelativeOffset(Rml::BoxArea::Border), parent);
    }
    void render(bool refresh = true) {
        pan_x = std::clamp(pan_x, 0, std::max(0, layout.width - kViewportWidth));
        pan_y = std::clamp(pan_y, 0, std::max(0, layout.height - kViewportHeight));
        if (refresh || pan_x < layer_x || pan_y < layer_y || pan_x + kViewportWidth > layer_x + kLayerWidth ||
            pan_y + kViewportHeight > layer_y + kLayerHeight)
            populate_layer();
        const auto move_layer = [&](const char* key, int offset) {
            auto& field = sheet.fields[key];
            const auto next = dp(offset);
            if (field != next) {
                field = next;
                sheet.model.DirtyVariable(key);
            }
        };
        move_layer("layer_left", layer_x - pan_x);
        move_layer("layer_top", layer_y - pan_y);
        // Keep layout and input identities in the buffer, but omit fully clipped subtrees from rendering.
        int count = 0;
        bool rebind_cards = shown < 0 || sheet.model.IsVariableDirty("cards");
        for (auto& card : cards) {
            const bool visible =
                intersects_card(layout.nodes[card.node], pan_x, pan_y, kViewportWidth, kViewportHeight);
            if (visible)
                ++count;
            if (card.in_view == visible)
                continue;
            card.in_view = visible;
            // Keep the model authoritative for rebuilds and reloads. A pan only needs to update the
            // few cards crossing the clip, without reevaluating every binding in the repeated list.
            if (!rebind_cards) {
                auto* doc = sheet.document();
                if (auto* element = doc ? doc->GetElementById(card.id) : nullptr)
                    element->SetClass("culled", !visible);
                else
                    rebind_cards = true;
            }
        }
        if (rebind_cards)
            sheet.model.DirtyVariable("cards");
        if (count != shown) {
            shown = count;
            update_position();
        }
    }
    void pan(int dx, int dy) {
        pan_x += dx;
        pan_y += dy;
        render(false);
    }
    void drag_tree(Rml::Event& e) {
        const Rml::Vector2f pointer{e.GetParameter<float>("mouse_x", 0.0f),
                                    e.GetParameter<float>("mouse_y", 0.0f)};
        switch (e.GetId()) {
            case Rml::EventId::Dragstart:
                if (e.GetCurrentElement()->IsVisible(true))
                    drag = TreeDrag{pointer};
                break;
            case Rml::EventId::Drag: {
                if (!drag)
                    break;
                const float scale = sheet.context->GetDensityIndependentPixelRatio();
                const auto delta = (drag->anchor - pointer) / scale;
                if (!drag->moved && delta.SquaredMagnitude() < kDragThreshold * kDragThreshold)
                    break;
                drag->moved = true;
                const auto step = delta.Round();
                // Preserve subpixel motion without accumulating overshoot at the pan bounds.
                drag->anchor -= step * scale;
                if (step.x != 0 || step.y != 0)
                    pan(static_cast<int>(step.x), static_cast<int>(step.y));
                break;
            }
            default:
                drag.reset();
                break;
        }
    }
    void center() {
        const auto it = std::find_if(
            layout.nodes.begin(), layout.nodes.end(), [&](const auto& n) { return n.id == selection; });
        if (it != layout.nodes.end()) {
            pan_x = it->x + kFamilyCardWidth / 2 - kViewportWidth / 2;
            pan_y = it->y + kFamilyCardHeight / 2 - kViewportHeight / 2;
        }
        render();
    }
    void rebuild(bool recenter = true) {
        layout = layout_family_tree(tree, filter);
        const auto visible = [&](FamilyId id) {
            return std::any_of(
                layout.nodes.begin(), layout.nodes.end(), [&](const auto& n) { return n.id == id; });
        };
        if (!visible(selection)) {
            selection = visible(tree.head)     ? tree.head
                        : layout.nodes.empty() ? FamilyId{}
                                               : layout.nodes.front().id;
            recenter = true;
        }
        if (recenter)
            center();
        else
            render();
        details();
    }
    void select(FamilyId id, bool open_again = false) {
        const auto* p = person(id);
        if (!p)
            return;
        if (selection == id && open_again && may_open(p)) {
            open_handler(id);
            return;
        }
        selection = id;
        details();
        center();
    }
    void reveal(FamilyId id) {
        if (!person(id))
            return;
        if (std::none_of(
                layout.nodes.begin(), layout.nodes.end(), [&](const auto& n) { return n.id == id; })) {
            filter = {};
            rebuild();
        }
        select(id);
    }
    void close() {
        sheet.present("");
        if (close_handler)
            close_handler();
    }
    void act(const std::string& command) {
        if (command == "members" || command == "history") {
            if (book_handler)
                book_handler(command == "history");
        } else if (command == "close" || command == "escape")
            close();
        else if (command == "head")
            reveal(tree.head);
        else if (command == "heir")
            reveal(tree.heir);
        else if (command == "marriage") {
            if (can_arrange_marriage())
                marriage_handler(tree.heir);
        } else if (command == "open") {
            if (can_open)
                open_handler(selection);
        } else if (command == "all" || command == "living") {
            filter.living_only = command == "living";
            if (!filter.living_only)
                filter.branch = {};
            rebuild();
        } else if (command == "branch") {
            filter.branch = filter.branch.valid() ? FamilyId{} : selection;
            rebuild();
        } else if (command == "collapse" && selection.valid()) {
            auto it = std::find(filter.collapsed.begin(), filter.collapsed.end(), selection);
            if (it == filter.collapsed.end())
                filter.collapsed.push_back(selection);
            else
                filter.collapsed.erase(it);
            rebuild();
        } else if (command == "expand") {
            filter.collapsed.clear();
            rebuild();
        } else if (command == "center")
            center();
    }
    void navigate(int key) {
        const auto origin = std::find_if(
            layout.nodes.begin(), layout.nodes.end(), [&](const auto& n) { return n.id == selection; });
        if (origin == layout.nodes.end()) {
            if (!layout.nodes.empty())
                select(layout.nodes.front().id);
            return;
        }
        const FamilyNode* best = nullptr;
        long long score = std::numeric_limits<long long>::max();
        for (const auto& n : layout.nodes) {
            const long long dx = static_cast<long long>(n.x) - origin->x,
                            dy = static_cast<long long>(n.y) - origin->y;
            if ((key == Rml::Input::KI_LEFT && dx >= 0) || (key == Rml::Input::KI_RIGHT && dx <= 0) ||
                (key == Rml::Input::KI_UP && dy >= 0) || (key == Rml::Input::KI_DOWN && dy <= 0))
                continue;
            const long long candidate = dx * dx + dy * dy;
            if (candidate < score) {
                best = &n;
                score = candidate;
            }
        }
        if (best)
            select(best->id);
    }
    void bind(Rml::DataModelConstructor& ctor) {
        if (auto c = ctor.RegisterStruct<CardRow>()) {
            c.RegisterMember("index", &CardRow::index);
            c.RegisterMember("id", &CardRow::id);
            c.RegisterMember("key", &CardRow::key);
            c.RegisterMember("left", &CardRow::left);
            c.RegisterMember("top", &CardRow::top);
            c.RegisterMember("name", &CardRow::name);
            c.RegisterMember("initials", &CardRow::initials);
            c.RegisterMember("years", &CardRow::years);
            c.RegisterMember("badge", &CardRow::badge);
            c.RegisterMember("selected", &CardRow::selected);
            c.RegisterMember("archived", &CardRow::archived);
            c.RegisterMember("head", &CardRow::head);
            c.RegisterMember("heir", &CardRow::heir);
            c.RegisterMember("children", &CardRow::children);
            c.RegisterMember("in_view", &CardRow::in_view);
        }
        if (auto r = ctor.RegisterStruct<RelativeRow>()) {
            r.RegisterMember("index", &RelativeRow::index);
            r.RegisterMember("name", &RelativeRow::name);
            r.RegisterMember("role", &RelativeRow::role);
        }
        ctor.RegisterArray<std::vector<CardRow>>();
        ctor.RegisterArray<std::vector<RelativeRow>>();
        ctor.Bind("cards", &cards);
        // Recreate the child on stylesheet/document hot reload with the current set of lines.
        ctor.BindEventCallback("mount_lines",
                               [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) {
                                   drag.reset();
                                   if (auto* host = event.GetTargetElement()->GetElementById("family-lines"))
                                       host->AppendChild(Rml::ElementPtr(new ConnectionLayer(lines)));
                               });
        ctor.Bind("relatives", &relatives);
        ctor.Bind("living", &living);
        ctor.Bind("has_book", &has_book);
        ctor.Bind("branch", &branch);
        ctor.Bind("can_open", &can_open);
        ctor.Bind("has_selection", &has_selection);
        ctor.Bind("has_children", &has_children);
        ctor.Bind("has_head", &has_head);
        ctor.Bind("has_heir", &has_heir);
        ctor.Bind("has_standing", &has_standing);
        ctor.Bind("show_match", &show_match);
        ctor.Bind("match_available", &match_available);
        ctor.Bind("can_arrange_match", &can_arrange_match);
        ctor.BindEventCallback(
            "select", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& args) {
                // RmlUi can send a click before dragend when the release is on the pressed card.
                if (args.empty() || (drag && drag->moved && e.GetParameter<int>("button", -1) == 0))
                    return;
                const int i = args.front().Get<int>();
                if (i >= 0 && static_cast<std::size_t>(i) < tree.people.size()) {
                    const auto id = tree.people[static_cast<std::size_t>(i)].id;
                    if (std::none_of(layout.nodes.begin(), layout.nodes.end(), [&](const auto& n) {
                            return n.id == id;
                        }))
                        reveal(id);
                    else
                        select(id, true);
                }
            });
        ctor.BindEventCallback(
            "navigate", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&) {
                const int key = e.GetParameter<int>("key_identifier", 0);
                if (key == Rml::Input::KI_ESCAPE) {
                    e.StopPropagation();
                    close();
                } else if (key == Rml::Input::KI_RETURN || key == Rml::Input::KI_NUMPADENTER) {
                    auto* target = e.GetTargetElement();
                    if (target && target->GetTagName() == "button" && !target->IsClassSet("family-card"))
                        return;
                    e.StopPropagation();
                    act("open");
                } else if (key == Rml::Input::KI_LEFT || key == Rml::Input::KI_RIGHT ||
                           key == Rml::Input::KI_UP || key == Rml::Input::KI_DOWN) {
                    e.StopPropagation();
                    navigate(key);
                }
            });
        ctor.BindEventCallback("pan", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&) {
            // UiContext negates both SDL axes. Positive SDL x means right, positive SDL y means up.
            const float dx = -e.GetParameter<float>("wheel_delta_x", 0.0f);
            const float dy = e.GetParameter<float>("wheel_delta_y", 0.0f);
            const bool shift = e.GetParameter<bool>("shift_key", false);
            const int step = static_cast<int>(dy * 120);
            pan(static_cast<int>(dx * 120) + (shift ? step : 0), shift ? 0 : step);
            e.StopPropagation();
        });
        ctor.BindEventCallback(
            "drag_tree",
            [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&) { drag_tree(e); });
    }
};

FamilyTreeWindow::FamilyTreeWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
FamilyTreeWindow::~FamilyTreeWindow() {
    impl_->sheet.unload();
}
core::Result<std::unique_ptr<FamilyTreeWindow>> FamilyTreeWindow::create(engine::UiContext& ui,
                                                                         const std::filesystem::path& path,
                                                                         const std::filesystem::path& icons,
                                                                         const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<FamilyTreeWindow>>;
    auto m = std::make_unique<Impl>();
    m->sheet.fields["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    m->sheet.fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    m->sheet.fields["layer_left"] = dp(0);
    m->sheet.fields["layer_top"] = dp(0);
    if (!m->sheet.load(ui,
                       path,
                       loc,
                       "family_tree_window",
                       {"art",
                        "decor",
                        "title",
                        "subtitle",
                        "house",
                        "house_initial",
                        "count",
                        "section",
                        "selected_name",
                        "selected_initials",
                        "selected_years",
                        "selected_badge",
                        "selected_note",
                        "relations_title",
                        "relations_empty",
                        "standing_title",
                        "standing_values",
                        "succession",
                        "head",
                        "head_name",
                        "heir",
                        "heir_name",
                        "heir_note",
                        "match_caption",
                        "match_title",
                        "match_body",
                        "match_action",
                        "match_help",
                        "actions",
                        "open",
                        "branch_label",
                        "collapse_label",
                        "expand",
                        "center",
                        "all",
                        "living_label",
                        "close",
                        "hint",
                        "position",
                        "layer_left",
                        "layer_top",
                        "empty",
                        "legend",
                        "selection_note",
                        "tree_label",
                        "members_tab",
                        "history_tab"},
                       *m)) {
        m->sheet.unload();
        return Result::err(core::Error{94, "cannot load the family tree window"});
    }
    for (const auto* key : {"title",
                            "subtitle",
                            "section",
                            "relations_title",
                            "standing_title",
                            "succession",
                            "head",
                            "heir",
                            "actions",
                            "open",
                            "branch_label",
                            "expand",
                            "center",
                            "all",
                            "close",
                            "hint",
                            "legend",
                            "selection_note",
                            "tree_label"})
        m->sheet.fields[key] = m->text(key);
    m->sheet.fields["living_label"] = m->text("living");
    m->sheet.fields["history_tab"] = loc.format("ui.house_tabs.history");
    m->sheet.fields["members_tab"] = loc.format("ui.house_tabs.members", {loc::Arg("count", 0)});
    m->sheet.model.DirtyAllVariables();
    return Result::ok(std::unique_ptr<FamilyTreeWindow>(new FamilyTreeWindow(std::move(m))));
}
void FamilyTreeWindow::set_snapshot(const FamilyTreeSnapshot& snapshot) {
    auto& m = *impl_;
    if (m.tree == snapshot)
        return;
    m.tree = snapshot;
    m.people.clear();
    int alive = 0;
    for (std::size_t i = 0; i < m.tree.people.size(); ++i) {
        m.people.emplace(m.tree.people[i].id, i);
        if (!m.tree.people[i].archived && m.tree.people[i].member)
            ++alive;
    }
    if (!m.person(m.selection))
        m.selection = m.person(snapshot.focus) ? snapshot.focus : snapshot.head;
    if (!m.person(m.selection) && !snapshot.people.empty())
        m.selection = snapshot.people.front().id;
    std::erase_if(m.filter.collapsed, [&](FamilyId id) { return !m.person(id); });
    if (!m.person(m.filter.branch))
        m.filter.branch = {};
    m.sheet.fields["house"] = snapshot.house;
    m.sheet.fields["house_initial"] = house_initial(snapshot.house);
    m.sheet.fields["count"] = m.sheet.loc->format(
        "ui.family_tree.count",
        {loc::Arg("alive", alive), loc::Arg("total", static_cast<int>(snapshot.people.size()))});
    m.sheet.fields["members_tab"] = m.sheet.loc->format("ui.house_tabs.members", {loc::Arg("count", alive)});
    m.has_standing = !snapshot.standing.empty();
    m.sheet.fields["standing_values"] = snapshot.standing;
    m.update_marriage_notice();
    m.rebuild(false);
}
void FamilyTreeWindow::show(bool visible) {
    impl_->sheet.present(visible ? "tree" : "");
    if (visible)
        impl_->center();
}
bool FamilyTreeWindow::visible() const {
    return document() && document()->IsVisible();
}
void FamilyTreeWindow::focus(FamilyId id) {
    impl_->reveal(id);
}
FamilyId FamilyTreeWindow::selected() const {
    return impl_->selection;
}
void FamilyTreeWindow::set_open_handler(std::function<void(FamilyId)> handler, bool include_archived) {
    impl_->include_archived = include_archived;
    impl_->open_handler = std::move(handler);
    impl_->details();
}
void FamilyTreeWindow::set_marriage_handler(std::function<void(FamilyId)> handler) {
    impl_->marriage_handler = std::move(handler);
    impl_->can_arrange_match = impl_->can_arrange_marriage();
    impl_->sheet.model.DirtyVariable("can_arrange_match");
}
void FamilyTreeWindow::set_book_handler(std::function<void(bool)> handler) {
    impl_->book_handler = std::move(handler);
    impl_->has_book = static_cast<bool>(impl_->book_handler);
    impl_->sheet.model.DirtyVariable("has_book");
}
void FamilyTreeWindow::set_close_handler(std::function<void()> handler) {
    impl_->close_handler = std::move(handler);
}
Rml::ElementDocument* FamilyTreeWindow::document() const {
    return impl_->sheet.document();
}
}  // namespace pat::ui
