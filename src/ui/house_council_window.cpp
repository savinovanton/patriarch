#include "pat/ui/house_council_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {
using loc::Arg;

struct MemberRow {
    FamilyId id;
    std::string name, branch, age, loyalty, ambition, initials;
};

struct RecordRow {
    std::string date, kind, text;
};

// Entries retain the order of the immutable world snapshot. Only the displayed rows are rebuilt.
constexpr std::array kKinds{
    "kind_all", "kind_birth", "kind_death", "kind_head", "kind_extinction", "kind_marriage", "kind_note"};
static_assert(static_cast<std::size_t>(RecordKind::Note) + 2 == kKinds.size());
struct Period {
    int days;
    const char* key;
};
constexpr std::array kPeriods{Period{0, "period_all"},
                              Period{7, "period_week"},
                              Period{30, "period_month"},
                              Period{365, "period_year"}};
}  // namespace

struct HouseCouncilWindow::Impl {
    detail::ReviewSheet sheet;
    HouseCouncilSnapshot view;
    std::function<void(FamilyId)> open_handler;
    std::function<void()> close_handler;
    std::function<void()> review_handler;
    std::vector<MemberRow> members;
    std::vector<RecordRow> entries;
    std::optional<std::uint32_t> branch;
    std::string branch_name;
    std::size_t kind = 0;
    std::size_t period = 0;
    bool can_open_heir = false;
    bool can_review = false;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<MemberRow>()) {
            row.RegisterMember("name", &MemberRow::name);
            row.RegisterMember("branch", &MemberRow::branch);
            row.RegisterMember("age", &MemberRow::age);
            row.RegisterMember("loyalty", &MemberRow::loyalty);
            row.RegisterMember("ambition", &MemberRow::ambition);
            row.RegisterMember("initials", &MemberRow::initials);
        }
        if (auto row = ctor.RegisterStruct<RecordRow>()) {
            row.RegisterMember("date", &RecordRow::date);
            row.RegisterMember("kind", &RecordRow::kind);
            row.RegisterMember("text", &RecordRow::text);
        }
        ctor.RegisterArray<std::vector<MemberRow>>();
        ctor.RegisterArray<std::vector<RecordRow>>();
        ctor.Bind("members", &members);
        ctor.Bind("entries", &entries);
        ctor.Bind("can_open_heir", &can_open_heir);
        ctor.Bind("can_review", &can_review);
        ctor.BindEventCallback("open_member",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (sheet.page != "council" || args.empty())
                                       return;
                                   const auto index = static_cast<std::size_t>(args.front().Get<int>());
                                   if (index < members.size())
                                       show_member(members[index].id);
                               });
    }

    std::string text(std::string_view suffix, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.house_council." + std::string(suffix), args);
    }

    void show_member(FamilyId id) {
        if (!id.valid() || !open_handler)
            return;
        sheet.present("");
        open_handler(id);
    }

    // Only the explicit cycle changes the branch. A branch without living members can still
    // be selected after a tick. The next click in that case returns to the complete roster.
    void next_branch() {
        std::unordered_set<std::uint32_t> visited;
        bool use_next = !branch;
        for (const auto& person : view.members) {
            if (!person.branch_id || !visited.insert(*person.branch_id).second)
                continue;
            if (use_next) {
                branch = person.branch_id;
                branch_name = person.branch;
                return;
            }
            use_next = person.branch_id == branch;
        }
        branch.reset();
    }

    void count(std::string_view key, std::size_t shown, std::size_t total, const char* empty) {
        auto& fields = sheet.fields;
        fields["empty_label"] = shown == 0 ? text(empty) : std::string{};
        fields["footnote"] = text(key, {Arg("count", shown), Arg("total", total)});
    }

    void roster() {
        const auto& loc = *sheet.loc;
        auto& fields = sheet.fields;
        fields["house_name"] = upper_text(view.house);
        fields["honor_value"] =
            view.honor_rank.empty()
                ? view.honor_value
                : text("honor_rank", {Arg("value", view.honor_value), Arg("rank", view.honor_rank)});
        fields["unity_value"] = view.unity_value;
        fields["unity_width"] = std::to_string(std::clamp(view.unity_percent, 0, 100)) + "%";
        fields["law_label"] = view.law;
        can_review = review_handler && !view.extinct && view.head.valid() && view.orders_blocked.empty();
        fields["status_note"] = view.status.empty() ? text("review_label") : view.status;
        fields["review_hint"] = !view.orders_blocked.empty() ? view.orders_blocked
                                                             : text(can_review ? "review_hint" : "read_only");
        fields["first_heir"] = !view.succession_title.empty() ? view.succession_title
                               : view.first_heir.empty()      ? text("no_heir")
                                                         : text("first_heir", {Arg("name", view.first_heir)});
        auto& detail = fields["succession_detail"];
        detail = view.succession_detail;
        if (detail.empty()) {
            if (!view.next_heir.empty()) {
                detail = text("next_heir", {Arg("name", view.next_heir)}) + "\n";
            }
            detail += view.law_note;
        }
        can_open_heir = !view.extinct && view.heir.valid() && open_handler != nullptr;
        members.clear();
        members.reserve(view.members.size());
        for (const auto& person : view.members) {
            if (branch && person.branch_id != branch)
                continue;
            if (branch && members.empty())
                branch_name = person.branch;
            members.push_back({person.id,
                               person.name,
                               person.branch,
                               format_number(loc, person.age),
                               format_delta(loc, person.loyalty),
                               format_number(loc, person.ambition),
                               monogram(person.name)});
        }
        fields["branch_label"] = branch ? text("branch", {Arg("name", branch_name)}) : text("all_branches");
        count("members_count",
              members.size(),
              view.members.size(),
              branch ? "no_branch_members" : "no_members");
    }

    void history() {
        const auto days = kPeriods[period].days;
        auto& fields = sheet.fields;
        fields["kind_label"] = text(kKinds[kind]);
        fields["period_label"] = text(kPeriods[period].key);
        entries.clear();
        entries.reserve(view.records.size());
        for (const auto& record : view.records) {
            const auto code = static_cast<std::size_t>(record.kind) + 1;
            if ((kind && code != kind) || (days && (record.days_ago < 0 || record.days_ago >= days)))
                continue;
            entries.push_back({record.date, text(kKinds.at(code)), record.text});
        }
        count("records_count",
              entries.size(),
              view.records.size(),
              view.records.empty() ? "no_records" : "no_matches");
    }

    void display(Page page, bool reset_scroll) {
        const bool council = page == Page::Council;
        auto& fields = sheet.fields;
        fields["letter"] = house_initial(view.house);
        fields["heading"] = text(council ? "council_heading" : "chronicle_heading");
        fields["caption"] = text(council ? "council_caption" : "chronicle_caption");
        fields["subtitle"] =
            text(council ? "council_subtitle" : "chronicle_subtitle", {Arg("house", view.house)});
        if (council)
            roster();
        else
            history();
        sheet.present(council ? "council" : "chronicle");
        if (auto* doc = sheet.document(); doc && reset_scroll) {
            if (auto* list = doc->GetElementById(council ? "house-members" : "house-entries"))
                list->SetScrollTop(0.0f);
        }
    }

    void act(std::string_view action) {
        if (sheet.page.empty())
            return;
        if (action == "tree" || action == "escape" || action == "close") {
            sheet.present("");
            if (close_handler)
                close_handler();
        } else if (sheet.page == "council") {
            if (action == "heir" && can_open_heir)
                show_member(view.heir);
            else if (action == "reform" && can_review)
                review_handler();
            else if (action == "chronicle")
                display(Page::Chronicle, true);
            else if (action == "branch") {
                next_branch();
                display(Page::Council, true);
            }
        } else if (action == "council") {
            display(Page::Council, true);
        } else {
            if (action == "kind")
                kind = (kind + 1) % kKinds.size();
            else if (action == "period")
                period = (period + 1) % kPeriods.size();
            else if (action == "reset")
                kind = period = 0;
            else
                return;
            display(Page::Chronicle, true);
        }
    }
};

HouseCouncilWindow::HouseCouncilWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
HouseCouncilWindow::~HouseCouncilWindow() = default;

core::Result<std::unique_ptr<HouseCouncilWindow>>
HouseCouncilWindow::create(engine::UiContext& ui,
                           const std::filesystem::path& path,
                           const std::filesystem::path& icons,
                           const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<HouseCouncilWindow>>;
    auto impl = std::make_unique<Impl>();
    auto& fields = impl->sheet.fields;
    fields["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    fields["close_icon"] = detail::relative_dir(icons, path) + "/close@muted.svg";
    fields["unity_width"] = "0%";
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "house_council",
                          {"close_label",   "tree_label",     "member_label", "age_label",
                           "loyalty_label", "ambition_label", "law_caption",  "to_chronicle",
                           "heir_label",    "reset_label",    "to_council",   "art",
                           "decor",         "letter",         "caption",      "heading",
                           "subtitle",      "empty_label",    "footnote",     "house_name",
                           "honor_label",   "honor_value",    "unity_label",  "unity_value",
                           "unity_width",   "law_label",      "first_heir",   "succession_detail",
                           "review_label",  "review_hint",    "status_note",  "branch_label",
                           "kind_label",    "period_label",   "close_icon"},
                          *impl))
        return Result::err(core::Error{105, "cannot load the family council and chronicle"});
    fields["honor_label"] = loc.format("house.council.honor");
    fields["unity_label"] = loc.format("house.council.unity");
    for (const auto* key : {"close_label",
                            "tree_label",
                            "member_label",
                            "age_label",
                            "loyalty_label",
                            "ambition_label",
                            "law_caption",
                            "to_chronicle",
                            "review_label",
                            "heir_label",
                            "reset_label",
                            "to_council"})
        fields[key] = impl->text(key);
    return Result::ok(std::unique_ptr<HouseCouncilWindow>(new HouseCouncilWindow(std::move(impl))));
}

void HouseCouncilWindow::set_snapshot(const HouseCouncilSnapshot& snapshot) {
    impl_->view = snapshot;
    if (visible())
        impl_->display(page(), false);
}
void HouseCouncilWindow::open(Page page) {
    impl_->branch.reset();
    impl_->kind = impl_->period = 0;
    impl_->display(page, true);
}
void HouseCouncilWindow::resume_council() {
    impl_->display(Page::Council, false);
}
void HouseCouncilWindow::hide() {
    impl_->sheet.present("");
}
bool HouseCouncilWindow::visible() const {
    return !impl_->sheet.page.empty();
}
HouseCouncilWindow::Page HouseCouncilWindow::page() const {
    return impl_->sheet.page == "chronicle" ? Page::Chronicle : Page::Council;
}
void HouseCouncilWindow::set_open_handler(std::function<void(FamilyId)> handler) {
    impl_->open_handler = std::move(handler);
    if (visible() && page() == Page::Council)
        impl_->display(Page::Council, false);
}
void HouseCouncilWindow::set_review_handler(std::function<void()> handler) {
    impl_->review_handler = std::move(handler);
    if (visible() && page() == Page::Council)
        impl_->display(Page::Council, false);
}
void HouseCouncilWindow::set_close_handler(std::function<void()> handler) {
    impl_->close_handler = std::move(handler);
}
const Explanation* HouseCouncilWindow::tooltip(std::string_view key) const {
    if (!visible() || page() != Page::Council)
        return nullptr;
    if (key == "house.succession" && !impl_->view.succession_tip.label.empty())
        return &impl_->view.succession_tip;
    if (key == "house.honor")
        return &impl_->view.honor_tip;
    if (key == "house.unity")
        return &impl_->view.unity_tip;
    return nullptr;
}
Rml::ElementDocument* HouseCouncilWindow::document() const {
    return impl_->sheet.document();
}

}  // namespace pat::ui
