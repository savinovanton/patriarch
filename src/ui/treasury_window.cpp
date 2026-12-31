#include "pat/ui/treasury_window.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_row.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {
struct Row {
    std::string id, key, text, denial;
    bool linked = false;
    bool enabled = false;
    bool primary = false;
};
using Rows = std::vector<Row>;
}  // namespace

struct TreasuryWindow::Impl : detail::ReviewSheet {
    TreasuryView view;
    Handler handler;
    std::array<Rows, 3> sections;
    Rows actions;
    std::vector<TreasuryRow> links;
    std::uint64_t revision = 0;
    bool initialized = false;
    bool pending = false;

    ~Impl() { unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<Row>()) {
            row.RegisterMember("id", &Row::id);
            row.RegisterMember("key", &Row::key);
            row.RegisterMember("text", &Row::text);
            row.RegisterMember("denial", &Row::denial);
            row.RegisterMember("linked", &Row::linked);
            row.RegisterMember("enabled", &Row::enabled);
            row.RegisterMember("primary", &Row::primary);
        }
        ctor.RegisterArray<Rows>();
        for (std::size_t i = 0; i < sections.size(); ++i)
            ctor.Bind("rows_" + std::to_string(i), &sections[i]);
        ctor.Bind("actions", &actions);
        ctor.BindEventCallback("choose",
                               [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) {
                                   if (const auto* button = event.GetCurrentElement())
                                       act(button->GetAttribute<Rml::String>("data-treasury-key", ""));
                               });
    }

    void draw() {
        fields["heading"] = view.title;
        fields["subtitle"] = view.subtitle;
        fields["balance_label"] = view.balance_label;
        fields["balance"] = view.balance;
        fields["notice"] = view.notice;
        links.clear();
        const auto append = [this](Rows& target, const TreasuryRow& item, std::string id) {
            const bool linked = item.link.action != TreasuryAction::None;
            const bool enabled = linked && item.denial.empty() && handler && !pending &&
                                 (!busy || item.link.action == TreasuryAction::Close);
            target.push_back({std::move(id),
                              std::to_string(revision) + ":" + std::to_string(links.size()),
                              item.text,
                              item.denial,
                              linked,
                              enabled,
                              item.link.action == TreasuryAction::Confirm});
            links.push_back(item);
        };
        for (std::size_t i = 0; i < sections.size(); ++i) {
            fields["title_" + std::to_string(i)] = view.sections[i].title;
            sections[i].clear();
            for (std::size_t j = 0; j < view.sections[i].rows.size(); ++j)
                append(sections[i],
                       view.sections[i].rows[j],
                       "treasury-row-" + std::to_string(i) + "-" + std::to_string(j));
        }
        actions.clear();
        for (std::size_t i = 0; i < std::min<std::size_t>(4, view.actions.size()); ++i) {
            const auto& item = view.actions[i];
            append(actions, item, "treasury-action-" + std::to_string(i));
            // Footer reasons share the scrollable notice; no reason is hidden behind a tooltip.
            if (!item.denial.empty()) {
                if (!fields["notice"].empty())
                    fields["notice"] += "\n";
                fields["notice"] += item.text + ": " + item.denial;
            }
        }
        model.DirtyAllVariables();
    }

    void reset_scroll() {
        if (auto* doc = document()) {
            for (const char* id :
                 {"treasury-rows-0", "treasury-rows-1", "treasury-rows-2", "treasury-notice"})
                if (auto* element = doc->GetElementById(id))
                    element->SetScrollTop(0);
        }
    }

    void close() {
        present("");
        ++revision;
        if (handler)
            handler({TreasuryAction::Close, {}});
    }

    void act(const std::string& command) {
        auto* doc = document();
        if (pending || !doc || !doc->IsVisible())
            return;
        if (command == "close" || command == "escape") {
            close();
            return;
        }
        const auto index = detail::parse_row(command, std::to_string(revision) + ":", links.size());
        if (!index || !handler)
            return;
        const auto item = links[*index];
        if (item.link.action == TreasuryAction::None || !item.denial.empty() ||
            (busy && item.link.action != TreasuryAction::Close))
            return;
        if (item.link.action == TreasuryAction::Close) {
            close();
            return;
        }
        // Lock before invoking a host which may synchronously replace this view.
        busy = true;
        draw();
        handler(item.link);
    }
};

TreasuryWindow::TreasuryWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
TreasuryWindow::~TreasuryWindow() = default;

core::Result<std::unique_ptr<TreasuryWindow>> TreasuryWindow::create(engine::UiContext& ui,
                                                                     const std::filesystem::path& document,
                                                                     const std::filesystem::path& icons,
                                                                     const loc::Localizer& strings) {
    using Result = core::Result<std::unique_ptr<TreasuryWindow>>;
    auto impl = std::make_unique<Impl>();
    if (!impl->load(ui,
                    document,
                    strings,
                    "treasury",
                    {"heading",
                     "subtitle",
                     "balance_label",
                     "balance",
                     "notice",
                     "title_0",
                     "title_1",
                     "title_2",
                     "art",
                     "decor",
                     "icons",
                     "close",
                     "close_symbol"},
                    *impl))
        return Result::err({110, "cannot load treasury window"});
    impl->fields["icons"] = detail::relative_dir(icons, document);
    impl->fields["art"] = detail::relative_dir(icons.parent_path() / "art", document);
    impl->fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", document);
    impl->fields["close"] = strings.format("ui.court_window.close");
    impl->fields["close_symbol"] = strings.format("ui.court_window.close_symbol");
    return Result::ok(std::unique_ptr<TreasuryWindow>(new TreasuryWindow(std::move(impl))));
}

void TreasuryWindow::set_handler(Handler handler) {
    impl_->handler = std::move(handler);
    if (impl_->initialized)
        impl_->draw();
}

void TreasuryWindow::update(const TreasuryView& view, bool pending) {
    auto& impl = *impl_;
    // Repainting the same quote must not unlock an order already sent to the simulation.
    if (impl.initialized && impl.pending == pending && impl.view == view)
        return;
    const bool reset = !impl.initialized || impl.view.selection != view.selection;
    impl.view = view;
    impl.pending = pending;
    impl.initialized = true;
    impl.busy = false;
    ++impl.revision;
    impl.draw();
    if (reset)
        impl.reset_scroll();
}

void TreasuryWindow::show(bool visible) {
    auto& impl = *impl_;
    if (visible && impl.initialized) {
        if (impl.page.empty()) {
            impl.busy = false;
            ++impl.revision;
            impl.draw();
            impl.reset_scroll();
        }
        impl.present("treasury");
    } else {
        ++impl.revision;
        impl.present("");
    }
}

bool TreasuryWindow::visible() const {
    auto* doc = impl_->document();
    return doc && doc->IsVisible();
}

Rml::ElementDocument* TreasuryWindow::document() const {
    return impl_->document();
}
}  // namespace pat::ui
