#include "pat/ui/army_roster_window.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "review_sheet.hpp"

namespace pat::ui {
namespace {
using Action = ArmyRosterAction;
constexpr std::size_t kRows = 3;
constexpr std::size_t kSlots = 2 * kRows;
constexpr std::array<const char*, 13> kLabels{"",
                                              "close",
                                              "list",
                                              "inspect",
                                              "orders",
                                              "muster",
                                              "levy",
                                              "commander",
                                              "map",
                                              "reports",
                                              "report",
                                              "siege",
                                              "front"};
}  // namespace

struct ArmyRosterWindow::Impl : detail::ReviewSheet {
    Handler handler;
    ArmyRosterView source;
    std::size_t first = 0;
    std::array<ArmyRosterRequest, kSlots> buttons{};
    std::array<const ArmyRosterLine*, kSlots> rows{};
    std::array<bool, kSlots> filled{}, linked{}, available{};
    bool previous_page = false, next_page = false, empty = false;

    ~Impl() { unload(); }
    void bind(Rml::DataModelConstructor& ctor) {
        for (std::size_t i = 0; i < kSlots; ++i) {
            const auto key = std::to_string(i);
            ctor.Bind("filled_" + key, &filled[i]);
            ctor.Bind("linked_" + key, &linked[i]);
            ctor.Bind("available_" + key, &available[i]);
        }
        ctor.Bind("has_previous", &previous_page);
        ctor.Bind("has_next", &next_page);
        ctor.Bind("is_empty", &empty);
    }

    std::string label(Action action) const {
        return action == Action::None ? std::string{}
                                      : loc->format(std::string("ui.army.roster.action.") +
                                                    kLabels[static_cast<std::size_t>(action)]);
    }
    void draw() {
        const auto count = std::max(source.entries.size(), source.secondary_entries.size());
        const auto pages = std::max<std::size_t>(1, (count + kRows - 1) / kRows);
        first = std::min(first, (pages - 1) * kRows);
        previous_page = first != 0;
        next_page = first + kRows < count;
        empty = source.entries.empty();
        buttons = source.actions;
        fields["side_caption"] = loc->format("ui.army.roster.help.side");
        fields["side_value"] = source.title;
        fields["side_note"] = source.subtitle;
        std::string help = "inspect";
        if (source.page == ArmyRosterPage::List) {
            help = empty ? "empty" : "list";
            if (!empty) {
                auto selected = first;
                for (auto i = first; i < std::min(first + kRows, source.entries.size()); ++i)
                    if (source.entries[i].link.target == source.selection)
                        selected = i;
                const auto& focus = source.entries[selected];
                fields["side_value"] = focus.title;
                fields["side_note"] = focus.detail;
                for (auto& action : buttons)
                    if (action.action == Action::Inspect || action.action == Action::Front)
                        action.target = focus.link.target;
            } else {
                fields["side_value"] = source.info[0].title;
                fields["side_note"] = source.info[0].detail;
            }
        } else if (source.page == ArmyRosterPage::Reports) {
            help = "reports";
            fields["side_note"] = loc->format("ui.army.roster.help.siege_count",
                                              {loc::Arg("n", source.secondary_entries.size())});
        } else {
            fields["side_value"] = source.info[0].title;
            fields["side_note"] = source.info[0].detail;
        }
        fields["side_body"] = loc->format("ui.army.roster.help." + help);
        fields["heading"] = source.title;
        fields["subtitle"] = source.subtitle;
        fields["stat_label"] = source.stat_label;
        fields["stat"] = source.stat;
        fields["primary"] = source.primary;
        fields["secondary"] = source.secondary;
        fields["notice"] =
            source.page == ArmyRosterPage::List && buttons[0].target != source.selection ? "" : source.status;
        fields["empty_text"] = source.empty;
        fields["close_caption"] = label(Action::Close);
        fields["previous"] = loc->format("ui.army.roster.previous");
        fields["next_caption"] = loc->format("ui.army.roster.next");
        fields["pages"] = pages > 1
                              ? loc->format("ui.army.roster.limit",
                                            {loc::Arg("n", first / kRows + 1), loc::Arg("limit", pages)})
                              : "";
        for (std::size_t i = 0; i < kSlots; ++i) {
            const auto index = first + i % kRows;
            const auto& group = i < kRows ? source.entries : source.secondary_entries;
            const auto* row = index < group.size() ? &group[index] : nullptr;
            if (i >= kRows && group.empty())
                row = &source.info[i - kRows];
            const auto key = std::to_string(i);
            rows[i] = row;
            filled[i] = row && (!row->title.empty() || !row->detail.empty());
            linked[i] = filled[i] && row->link.action != Action::None;
            fields["title_" + key] = row ? row->title : "";
            fields["detail_" + key] = row ? row->detail : "";
            fields["tip_" + key] = row && !row->explanation.label.empty() ? "army.roster." + key : "";
            fields["caption_" + key] = label(buttons[i].action);
            available[i] = buttons[i].action != Action::None;
        }
        present("roster");
    }
    void act(const std::string& action) {
        if (page.empty() || busy)
            return;
        if (action == "prev" || action == "next") {
            if (action == "prev" && previous_page)
                first -= kRows;
            else if (action == "next" && next_page)
                first += kRows;
            else
                return;
            draw();
            return;
        }
        ArmyRosterRequest result;
        if (action == "close" || action == "escape")
            result.action =
                action == "escape" && source.page != ArmyRosterPage::List ? Action::List : Action::Close;
        else {
            for (std::size_t i = 0; i < kSlots; ++i) {
                if (action == "row" + std::to_string(i) && linked[i])
                    result = rows[i]->link;
                if (action == "action" + std::to_string(i))
                    result = buttons[i];
            }
        }
        if (result.action != Action::None && handler)
            handler(result);
    }
};

ArmyRosterWindow::ArmyRosterWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ArmyRosterWindow::~ArmyRosterWindow() = default;
core::Result<std::unique_ptr<ArmyRosterWindow>> ArmyRosterWindow::create(
    engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& strings) {
    using Result = core::Result<std::unique_ptr<ArmyRosterWindow>>;
    auto impl = std::make_unique<Impl>();
    if (!impl->load(ui,
                    document,
                    strings,
                    "army_roster",
                    {"side_caption",  "side_value", "side_note",    "side_body", "heading",    "subtitle",
                     "stat_label",    "stat",       "primary",      "secondary", "empty_text", "notice",
                     "close_caption", "previous",   "next_caption", "pages",     "title_0",    "detail_0",
                     "caption_0",     "tip_0",      "title_1",      "detail_1",  "caption_1",  "tip_1",
                     "title_2",       "detail_2",   "caption_2",    "tip_2",     "title_3",    "detail_3",
                     "caption_3",     "tip_3",      "title_4",      "detail_4",  "caption_4",  "tip_4",
                     "title_5",       "detail_5",   "caption_5",    "tip_5"},
                    *impl))
        return Result::err(core::Error{98, "cannot open the army roster"});
    return Result::ok(std::unique_ptr<ArmyRosterWindow>(new ArmyRosterWindow(std::move(impl))));
}
void ArmyRosterWindow::set_handler(Handler handler) {
    impl_->handler = std::move(handler);
}
void ArmyRosterWindow::show(const ArmyRosterView& view) {
    if (impl_->page.empty() || view.page != impl_->source.page || view.selection != impl_->source.selection) {
        impl_->first = 0;
        if (view.page == ArmyRosterPage::List && view.selection != 0) {
            for (std::size_t i = 0; i < view.entries.size(); ++i)
                if (view.entries[i].link.target == view.selection)
                    impl_->first = i / kRows * kRows;
        }
    }
    impl_->source = view;
    impl_->draw();
}
void ArmyRosterWindow::close() {
    impl_->present("");
    impl_->rows.fill(nullptr);
    impl_->source = {};
}
const Explanation* ArmyRosterWindow::tooltip(std::string_view key) const {
    if (!impl_->page.empty() && !key.empty()) {
        for (std::size_t i = 0; i < kSlots; ++i)
            if (impl_->rows[i] && impl_->fields.at("tip_" + std::to_string(i)) == key)
                return &impl_->rows[i]->explanation;
    }
    return nullptr;
}
Rml::ElementDocument* ArmyRosterWindow::document() const {
    return impl_->document();
}
}  // namespace pat::ui
