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

struct ConflictRow {
    std::string name_a, name_b, level, opinions, dates, reasons, denial;
    bool can_mediate = false;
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
    std::optional<HouseConflictsView> conflicts;
    std::function<void(FamilyId, FamilyId)> mediation_handler;
    std::function<MediationPreview(FamilyId, FamilyId)> mediation_preview;
    std::vector<ConflictRow> conflict_rows;
    std::optional<std::size_t> focused_conflict;
    std::string conflict_focus_action = "a";
    float conflict_scroll = 0.0f;
    bool has_conflicts = false;
    std::function<void(FamilyId)> open_handler;
    std::function<void()> close_handler;
    std::function<void()> journal_handler;
    bool can_open_journal = false;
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
        if (auto row = ctor.RegisterStruct<ConflictRow>()) {
            row.RegisterMember("name_a", &ConflictRow::name_a);
            row.RegisterMember("name_b", &ConflictRow::name_b);
            row.RegisterMember("level", &ConflictRow::level);
            row.RegisterMember("opinions", &ConflictRow::opinions);
            row.RegisterMember("dates", &ConflictRow::dates);
            row.RegisterMember("reasons", &ConflictRow::reasons);
            row.RegisterMember("denial", &ConflictRow::denial);
            row.RegisterMember("can_mediate", &ConflictRow::can_mediate);
        }
        ctor.RegisterArray<std::vector<MemberRow>>();
        ctor.RegisterArray<std::vector<RecordRow>>();
        ctor.RegisterArray<std::vector<ConflictRow>>();
        ctor.Bind("conflict_rows", &conflict_rows);
        ctor.Bind("has_conflicts", &has_conflicts);
        ctor.BindEventCallback("conflict_action",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (sheet.page != "conflicts" || !conflicts || args.size() < 2)
                                       return;
                                   const auto index = static_cast<std::size_t>(args[0].Get<int>());
                                   if (index >= conflicts->pairs.size())
                                       return;
                                   const auto pair = conflicts->pairs[index];
                                   focused_conflict = index;
                                   if (auto* doc = sheet.document()) {
                                       if (auto* list = doc->GetElementById("house-conflict-list"))
                                           conflict_scroll = list->GetScrollTop();
                                   }
                                   const auto action = args[1].Get<Rml::String>();
                                   conflict_focus_action = action;
                                   if (action == "a")
                                       show_member(pair.a);
                                   else if (action == "b")
                                       show_member(pair.b);
                                   else if (action == "mediate" && mediation_handler && mediation_preview &&
                                            mediation_preview(pair.a, pair.b).allowed) {
                                       sheet.present("");
                                       mediation_handler(pair.a, pair.b);
                                   }
                               });
        ctor.Bind("members", &members);
        ctor.Bind("entries", &entries);
        ctor.Bind("can_open_heir", &can_open_heir);
        ctor.Bind("can_review", &can_review);
        ctor.Bind("can_open_journal", &can_open_journal);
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

    std::string conflict_text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.house_conflicts." + std::string(key), args);
    }

    std::string level_label(RelationLevel level) const {
        constexpr std::array keys{"none", "cooling", "rivalry", "feud"};
        const auto i = static_cast<std::size_t>(level);
        return conflict_text(i < keys.size() ? keys[i] : "none");
    }

    void conflict_page() {
        auto& fields = sheet.fields;
        conflict_rows.clear();
        fields["empty_label"] = conflicts && !conflicts->pairs.empty() ? "" : conflict_text("empty");
        fields["conflict_unity"] = conflicts ? format_number(*sheet.loc, conflicts->unity.to_int()) : "";
        if (!conflicts)
            return;
        for (const auto& pair : conflicts->pairs) {
            ConflictRow row;
            row.name_a = pair.name_a;
            row.name_b = pair.name_b;
            row.level = level_label(pair.effective_level);
            row.opinions = conflict_text("opinions",
                                         {Arg("a", format_delta(*sheet.loc, pair.opinion_ab.to_int())),
                                          Arg("b", format_delta(*sheet.loc, pair.opinion_ba.to_int()))});
            if (!pair.since.label.empty())
                row.dates = conflict_text("since", {Arg("date", pair.since.label)});
            if (!pair.truce_until.label.empty()) {
                if (!row.dates.empty())
                    row.dates += " · ";
                row.dates += conflict_text("truce", {Arg("date", pair.truce_until.label)});
            }
            if (!pair.mediation_ready.label.empty()) {
                if (!row.dates.empty())
                    row.dates += " · ";
                row.dates += conflict_text("ready", {Arg("date", pair.mediation_ready.label)});
            }
            // The same cause can affect both opinions. List it once in the pair summary.
            std::unordered_set<std::string> displayed;
            auto append_sources = [&](const auto& sources) {
                for (const auto& source : sources) {
                    if (source.label.empty() || !displayed.insert(source.label).second)
                        continue;
                    if (!row.reasons.empty())
                        row.reasons += " · ";
                    row.reasons += source.label;
                }
            };
            append_sources(pair.sources_ab);
            append_sources(pair.sources_ba);
            if (mediation_preview) {
                const auto preview = mediation_preview(pair.a, pair.b);
                row.can_mediate = preview.allowed && bool(mediation_handler);
                for (const auto& denial : preview.denials) {
                    if (!row.denial.empty())
                        row.denial += " · ";
                    row.denial += denial.label;
                }
            }
            if (!row.can_mediate && row.denial.empty())
                row.denial = conflict_text("unavailable");
            conflict_rows.push_back(std::move(row));
        }
    }

    void display(Page page, bool reset_scroll) {
        const bool council = page == Page::Council;
        const bool conflicts_page = page == Page::Conflicts;
        auto& fields = sheet.fields;
        fields["letter"] = house_initial(view.house);
        fields["heading"] = conflicts_page ? conflict_text("heading")
                                           : text(council ? "council_heading" : "chronicle_heading");
        fields["caption"] = conflicts_page ? conflict_text("caption")
                                           : text(council ? "council_caption" : "chronicle_caption");
        fields["subtitle"] = conflicts_page ? conflict_text("subtitle", {Arg("house", view.house)})
                                            : text(council ? "council_subtitle" : "chronicle_subtitle",
                                                   {Arg("house", view.house)});
        if (council)
            roster();
        else if (conflicts_page)
            conflict_page();
        else
            history();
        sheet.present(council ? "council" : conflicts_page ? "conflicts" : "chronicle");
        if (auto* doc = sheet.document(); doc && reset_scroll) {
            if (auto* list = doc->GetElementById(council          ? "house-members"
                                                 : conflicts_page ? "house-conflict-list"
                                                                  : "house-entries"))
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
        } else if (action == "journal" && sheet.page == "chronicle" && journal_handler) {
            journal_handler();
        } else if (action == "conflicts" && has_conflicts) {
            focused_conflict.reset();
            conflict_scroll = 0.0f;
            display(Page::Conflicts, true);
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
        } else if (sheet.page == "conflicts") {
            if (action == "chronicle")
                display(Page::Chronicle, true);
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
                          {"close_label",
                           "journal_label",
                           "tree_label",
                           "member_label",
                           "age_label",
                           "loyalty_label",
                           "ambition_label",
                           "law_caption",
                           "to_chronicle",
                           "heir_label",
                           "reset_label",
                           "to_council",
                           "art",
                           "decor",
                           "letter",
                           "caption",
                           "heading",
                           "subtitle",
                           "empty_label",
                           "footnote",
                           "house_name",
                           "honor_label",
                           "honor_value",
                           "unity_label",
                           "unity_value",
                           "unity_width",
                           "law_label",
                           "first_heir",
                           "succession_detail",
                           "review_label",
                           "review_hint",
                           "status_note",
                           "branch_label",
                           "kind_label",
                           "period_label",
                           "close_icon",
                           "conflict_unity",
                           "conflict_heading",
                           "conflict_unity_label",
                           "conflict_mediate",
                           "conflict_council",
                           "conflict_chronicle",
                           "conflict_reason"},
                          *impl))
        return Result::err(core::Error{105, "cannot load the family council and chronicle"});
    fields["journal_label"] = loc.format("ui.journal.heading");
    fields["honor_label"] = loc.format("house.council.honor");
    fields["unity_label"] = loc.format("house.council.unity");
    fields["conflict_heading"] = impl->conflict_text("heading");
    fields["conflict_unity_label"] = impl->conflict_text("unity");
    fields["conflict_mediate"] = impl->conflict_text("mediate");
    fields["conflict_council"] = impl->text("to_council");
    fields["conflict_chronicle"] = impl->text("to_chronicle");
    fields["conflict_reason"] = impl->conflict_text("reasons");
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
    impl_->display(page == Page::Conflicts && !impl_->has_conflicts ? Page::Council : page, true);
}
void HouseCouncilWindow::resume_council() {
    impl_->display(Page::Council, false);
}
void HouseCouncilWindow::resume_conflicts() {
    if (!impl_->has_conflicts) {
        resume_council();
        return;
    }
    impl_->display(Page::Conflicts, false);
    if (auto* doc = impl_->sheet.document()) {
        if (impl_->focused_conflict) {
            const auto id = "house-conflict-" + impl_->conflict_focus_action + "-" +
                            std::to_string(*impl_->focused_conflict);
            if (auto* element = doc->GetElementById(id))
                element->Focus();
        }
        if (auto* list = doc->GetElementById("house-conflict-list"))
            list->SetScrollTop(impl_->conflict_scroll);
    }
}
void HouseCouncilWindow::set_conflicts(HouseConflictsView conflicts) {
    if (impl_->conflicts && impl_->focused_conflict &&
        *impl_->focused_conflict < impl_->conflicts->pairs.size()) {
        const auto& previous = impl_->conflicts->pairs[*impl_->focused_conflict];
        impl_->focused_conflict.reset();
        for (std::size_t i = 0; i < conflicts.pairs.size(); ++i) {
            if (conflicts.pairs[i].a == previous.a && conflicts.pairs[i].b == previous.b) {
                impl_->focused_conflict = i;
                break;
            }
        }
    }
    impl_->conflicts = std::move(conflicts);
    impl_->has_conflicts = true;
    if (visible())
        impl_->display(page(), false);
}
void HouseCouncilWindow::clear_conflicts() {
    impl_->conflicts.reset();
    impl_->has_conflicts = false;
    impl_->conflict_rows.clear();
    impl_->focused_conflict.reset();
    impl_->conflict_scroll = 0.0f;
    if (visible())
        impl_->display(page() == Page::Conflicts ? Page::Council : page(), false);
}
void HouseCouncilWindow::set_mediation_handler(std::function<void(FamilyId, FamilyId)> handler) {
    impl_->mediation_handler = std::move(handler);
    if (visible() && page() == Page::Conflicts)
        impl_->display(Page::Conflicts, false);
}
void HouseCouncilWindow::set_mediation_preview_handler(
    std::function<MediationPreview(FamilyId, FamilyId)> handler) {
    impl_->mediation_preview = std::move(handler);
    if (visible() && page() == Page::Conflicts)
        impl_->display(Page::Conflicts, false);
}
void HouseCouncilWindow::hide() {
    impl_->sheet.present("");
}
bool HouseCouncilWindow::visible() const {
    return !impl_->sheet.page.empty();
}
HouseCouncilWindow::Page HouseCouncilWindow::page() const {
    return impl_->sheet.page == "chronicle"   ? Page::Chronicle
           : impl_->sheet.page == "conflicts" ? Page::Conflicts
                                              : Page::Council;
}
void HouseCouncilWindow::set_open_handler(std::function<void(FamilyId)> handler) {
    impl_->open_handler = std::move(handler);
    if (visible() && page() == Page::Council)
        impl_->display(Page::Council, false);
}
void HouseCouncilWindow::set_journal_handler(std::function<void()> handler) {
    impl_->journal_handler = std::move(handler);
    impl_->can_open_journal = static_cast<bool>(impl_->journal_handler);
    impl_->sheet.model.DirtyVariable("can_open_journal");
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
