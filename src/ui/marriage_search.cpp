#include "pat/ui/marriage_search.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {

using loc::Arg;

struct MatchRow {
    std::string name, initials, info, note, badge, tip;
    bool selected = false;
    bool unavailable = false;
};

bool available(const CandidateRowView& row) {
    return row.person.id.valid() && row.availability == MatchAvailability::Free && row.denials.empty();
}

}  // namespace

struct MarriageSearch::Impl {
    detail::ReviewSheet sheet;
    Query query;
    Handler handler;
    MarriageFilters filters;
    CandidateListView view;
    std::vector<std::string> faiths;
    std::vector<MatchRow> rows;
    FamilyId member, chosen;
    bool has_selection = false;
    bool can_discuss = false;
    Explanation blocked;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<MatchRow>()) {
            row.RegisterMember("name", &MatchRow::name);
            row.RegisterMember("initials", &MatchRow::initials);
            row.RegisterMember("info", &MatchRow::info);
            row.RegisterMember("note", &MatchRow::note);
            row.RegisterMember("badge", &MatchRow::badge);
            row.RegisterMember("tip", &MatchRow::tip);
            row.RegisterMember("selected", &MatchRow::selected);
            row.RegisterMember("unavailable", &MatchRow::unavailable);
        }
        ctor.RegisterArray<std::vector<MatchRow>>();
        ctor.Bind("rows", &rows);
        ctor.Bind("has_selection", &has_selection);
        ctor.Bind("can_discuss", &can_discuss);
        ctor.BindEventCallback("select_row",
                               [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                                   if (sheet.page.empty() || args.empty())
                                       return;
                                   const auto index = static_cast<std::size_t>(args.front().Get<int>());
                                   if (index < view.rows.size())
                                       select(view.rows[index].person.id);
                               });
    }

    std::string text(std::string_view suffix, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.marriage.search." + std::string(suffix), args);
    }

    std::string faith_name(const std::string& id) const {
        if (!id.empty()) {
            for (const auto* prefix : {"ui.faith.", "rel.faith."}) {
                const auto key = prefix + id;
                if (sheet.loc->resolves(key))
                    return sheet.loc->format(key);
            }
        }
        return text("unknown");
    }

    std::string age(const MarriageMemberView& person) const {
        return sheet.loc->format("ui.age.years", {Arg("n", person.age)});
    }

    std::string status(const CandidateRowView& row) const {
        if (available(row))
            return text("available");
        if (!row.denials.empty())
            return row.denials.front().text;
        return row.availability_label.empty() ? text("unavailable") : row.availability_label;
    }

    void select(FamilyId id) {
        auto& f = sheet.fields;
        auto found = std::ranges::find_if(view.rows, [id](const auto& row) { return row.person.id == id; });
        if (found == view.rows.end())
            found = std::ranges::find_if(view.rows, available);
        if (found == view.rows.end())
            found = view.rows.begin();
        has_selection = found != view.rows.end();
        chosen = has_selection ? found->person.id : FamilyId{};
        can_discuss = has_selection && available(*found) && bool(handler);
        blocked = {};
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto& row = rows[i];
            const auto& candidate = view.rows[i];
            row.selected = candidate.person.id == chosen;
            if (row.unavailable) {
                row.badge = text("unavailable");
            } else if (row.selected) {
                row.badge = text("selected");
            } else {
                row.badge =
                    text("relation_badge", {Arg("value", format_delta(*sheet.loc, candidate.relation))});
            }
        }
        if (has_selection) {
            const auto& party = *found;
            f["selected_initials"] = party.person.initials;
            f["selected_name"] = party.person.name;
            f["selected_age"] = age(party.person);
            f["selected_relation"] = party.relation_label;
            f["selected_faith"] = faith_name(party.faith_key);
            f["selected_status"] = status(party);
            f["selected_kin"] = text(party.kinship_clear ? "clear" : "related");
            f["selected_dowry"] = party.dowry;
            f["forecast"] = text(
                "forecast_note",
                {Arg("forecast", party.forecast), Arg("note", sheet.loc->format("ui.marriage.dowry_note"))});
            if (!can_discuss) {
                blocked.tone = TipTone::Warning;
                blocked.label = available(party) ? text("unavailable") : status(party);
                for (const auto& denial : party.denials) {
                    if (denial.text != blocked.label)
                        blocked.lines.push_back(denial.text);
                }
            }
        }
        f["problem"] = blocked.label;
        sheet.model.DirtyAllVariables();
    }

    bool reload(bool reset_scroll) {
        if (!query || !member.valid()) {
            sheet.present("");
            return false;
        }
        view = query(member, filters);
        if (view.member.id != member) {
            chosen = member = {};
            sheet.present("");
            return false;
        }
        const auto& loc = *sheet.loc;
        auto& f = sheet.fields;
        f["search"] = filters.search;
        f["letter"] = house_initial(view.member.house);
        f["caption"] = text("caption", {Arg("name", view.member.name)});
        f["availability"] = view.availability_filter;
        f["sort"] = view.sort_by;
        f["faith"] = filters.faith.empty() ? text("all_faiths") : faith_name(filters.faith);
        f["count_label"] = view.count_label;
        f["empty_message"] = view.rows.empty() ? text("empty") : "";
        f["to_tree"] = loc.format("ui.character.to_tree");
        rows.clear();
        rows.reserve(view.rows.size());
        const bool full_pool = filters.search.empty() && filters.faith.empty() &&
                               filters.availability == MarriageAvailability::All;
        if (full_pool)
            faiths.clear();
        for (const auto& candidate : view.rows) {
            const auto& person = candidate.person;
            if (full_pool && !candidate.faith_key.empty() &&
                std::ranges::find(faiths, candidate.faith_key) == faiths.end()) {
                faiths.push_back(candidate.faith_key);
            }
            auto& row = rows.emplace_back();
            row.name = person.name;
            row.initials = person.initials;
            row.unavailable = !available(candidate);
            row.note = row.unavailable ? status(candidate) : person.house;
            row.info = text("info",
                            {Arg("age", age(person)),
                             Arg("faith", faith_name(candidate.faith_key)),
                             Arg("status", row.unavailable ? text("unavailable") : text("available"))});
            row.tip = "marriage.match." + std::to_string(person.id.value());
        }
        if (full_pool)
            std::ranges::sort(faiths);
        select(chosen);
        sheet.present("search");
        if (reset_scroll) {
            if (auto* list = sheet.document()->GetElementById("match-list"))
                list->SetScrollTop(0.0f);
        }
        return true;
    }

    void act(const std::string& action) {
        if (sheet.page.empty())
            return;
        if (action == "tree" || action == "escape" || action == "discuss") {
            if (action == "discuss" && !can_discuss)
                return;
            const auto type = action == "tree"      ? MarriageSearchAction::Tree
                              : action == "discuss" ? MarriageSearchAction::Discuss
                                                    : MarriageSearchAction::Back;
            sheet.present("");
            if (handler)
                handler(type, member, chosen);
            return;
        }
        if (action == "search") {
            auto* input = sheet.document()->GetElementById("match-search");
            const auto needle = input->GetAttribute<Rml::String>("value", "");
            if (filters.search == needle)
                return;
            filters.search = needle;
        } else if (action == "availability") {
            using A = MarriageAvailability;
            auto& mode = filters.availability;
            mode = mode == A::All ? A::Available : mode == A::Available ? A::Unavailable : A::All;
        } else if (action == "faith") {
            auto it = std::ranges::find(faiths, filters.faith);
            if (it == faiths.end())
                it = faiths.begin();
            else
                ++it;
            filters.faith = it == faiths.end() ? std::string{} : *it;
        } else if (action == "sort") {
            using O = MarriageOrder;
            auto& order = filters.order;
            order = order == O::Benefit ? O::Relations : order == O::Relations ? O::Age : O::Benefit;
        } else if (action == "reset") {
            filters = {};
        } else {
            return;
        }
        reload(true);
    }
};

MarriageSearch::MarriageSearch(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
MarriageSearch::~MarriageSearch() = default;

core::Result<std::unique_ptr<MarriageSearch>> MarriageSearch::create(engine::UiContext& ui,
                                                                     const std::filesystem::path& path,
                                                                     const std::filesystem::path& icons,
                                                                     const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<MarriageSearch>>;
    auto impl = std::make_unique<Impl>();
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "marriage_search",
                          {"heading",
                           "step1",
                           "step2",
                           "step3",
                           "search_title",
                           "name_label",
                           "availability_label",
                           "faith_label",
                           "sort_label",
                           "guidance",
                           "status_label",
                           "kin_label",
                           "dowry_label",
                           "discuss_label",
                           "cost_note",
                           "reset_label",
                           "art",
                           "decor",
                           "icons",
                           "letter",
                           "caption",
                           "to_tree",
                           "search",
                           "availability",
                           "faith",
                           "sort",
                           "count_label",
                           "empty_message",
                           "selected_name",
                           "selected_initials",
                           "selected_age",
                           "selected_relation",
                           "selected_faith",
                           "selected_status",
                           "selected_kin",
                           "selected_dowry",
                           "forecast",
                           "problem"},
                          *impl)) {
        return Result::err(core::Error{105, "cannot load marriage search"});
    }
    auto& fields = impl->sheet.fields;
    fields["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    fields["icons"] = detail::relative_dir(icons, path);
    for (const auto* key : {"heading",
                            "step1",
                            "step2",
                            "step3",
                            "search_title",
                            "name_label",
                            "availability_label",
                            "faith_label",
                            "sort_label",
                            "guidance",
                            "status_label",
                            "kin_label",
                            "dowry_label",
                            "discuss_label",
                            "cost_note",
                            "reset_label"})
        fields[key] = impl->text(key);
    return Result::ok(std::unique_ptr<MarriageSearch>(new MarriageSearch(std::move(impl))));
}

void MarriageSearch::set_query(Query query) {
    impl_->query = std::move(query);
}

void MarriageSearch::set_handler(Handler handler) {
    impl_->handler = std::move(handler);
    if (visible())
        impl_->select(impl_->chosen);
}

bool MarriageSearch::open(FamilyId member) {
    impl_->chosen = {};
    impl_->filters = {};
    impl_->member = member;
    return impl_->reload(true);
}

bool MarriageSearch::refresh() {
    return impl_->reload(false);
}
void MarriageSearch::hide() {
    impl_->sheet.present("");
}
bool MarriageSearch::visible() const {
    return !impl_->sheet.page.empty();
}
FamilyId MarriageSearch::member() const {
    return impl_->member;
}
FamilyId MarriageSearch::selected() const {
    return impl_->chosen;
}
const MarriageFilters& MarriageSearch::filters() const {
    return impl_->filters;
}

const Explanation* MarriageSearch::tooltip(std::string_view key) const {
    if (!visible())
        return nullptr;
    if (key == "marriage.discuss")
        return impl_->blocked.label.empty() ? nullptr : &impl_->blocked;
    if (!key.starts_with("marriage.match."))
        return nullptr;
    const auto& rows = impl_->rows;
    const auto row = std::ranges::find(rows, key, &MatchRow::tip);
    if (row == rows.end())
        return nullptr;
    const auto& tip = impl_->view.rows[static_cast<std::size_t>(row - rows.begin())].match;
    return tip.label.empty() ? nullptr : &tip;
}

Rml::ElementDocument* MarriageSearch::document() const {
    return impl_->sheet.document();
}

}  // namespace pat::ui
