#include "pat/ui/army_muster_window.hpp"

#include <algorithm>
#include <charconv>
#include <utility>

#include "review_sheet.hpp"

namespace pat::ui {
namespace {
using Mode = ArmyMusterMode;
constexpr std::array<const char*, 4> kCounts{"infantry", "cavalry", "artillery", "irregular"};
}  // namespace

struct ArmyMusterWindow::Impl : detail::ReviewSheet {
    ArmyMusterView snapshot;
    ArmyMusterRequest request;
    CloseHandler close_handler;
    ChangeHandler change_handler;
    CommitHandler commit_handler;
    bool regular = true;
    bool levy = false;
    bool commander = false;
    bool confirming = false;
    bool blocked = true;
    bool initialized = false;
    bool awaiting_preview = false;
    std::array<bool, 4> invalid{};

    ~Impl() { unload(); }

    std::string text(const std::string& key) const { return loc->format("ui.muster." + key); }

    void bind(Rml::DataModelConstructor& ctor) {
        ctor.Bind("regular", &regular);
        ctor.Bind("levy", &levy);
        ctor.Bind("commander", &commander);
        ctor.Bind("confirming", &confirming);
        ctor.Bind("blocked", &blocked);
        ctor.BindEventCallback(
            "count", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& args) {
                if (busy || confirming || !regular || args.empty())
                    return;
                const auto index = args.front().Get<int>();
                if (index < 0 || index >= static_cast<int>(kCounts.size()))
                    return;
                const auto slot = static_cast<std::size_t>(index);
                auto value = event.GetParameter<Rml::String>("value", "");
                fields[kCounts[slot]] = value;
                std::uint32_t count = 0;
                const auto parsed = std::from_chars(value.data(), value.data() + value.size(), count);
                invalid[slot] =
                    value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size();
                if (invalid[slot]) {
                    refresh();
                    return;
                }
                request.composition[slot] = count;
                changed();
            });
    }

    void refresh() {
        regular = request.mode == Mode::Regular;
        levy = request.mode == Mode::Levy;
        commander = request.mode == Mode::Commander;
        const bool bad_count = regular && std::ranges::any_of(invalid, [](bool v) { return v; });
        blocked =
            busy || bad_count || !snapshot.denial.empty() || !commit_handler || request != snapshot.request;
        fields["denial"] = bad_count ? text("invalid_count") : snapshot.denial;
        fields["heading"] = snapshot.title;
        fields["subtitle"] = busy ? text("queued") : confirming ? text("confirm_terms") : snapshot.subtitle;
        fields["price"] = commander || levy ? snapshot.strength : snapshot.price;
        fields["price_caption"] = text(commander || levy ? "strength_caption" : "price_caption");
        fields["type"] = text(levy ? "levy_type" : "regular_type");
        fields["location"] = snapshot.location;
        fields["summary"] = snapshot.composition;
        fields["resources"] = snapshot.resources;
        fields["training"] = snapshot.training;
        fields["limits"] = snapshot.limits;
        fields["consequences"] = snapshot.consequences;
        fields["current"] = snapshot.current_commander;
        fields["selected"] = snapshot.selected_commander;
        fields["candidate_detail"].clear();
        if (request.commander_selected) {
            const auto it = std::ranges::find(snapshot.commanders, request.commander, &ArmyMusterOption::id);
            if (it != snapshot.commanders.end()) {
                fields["selected"] = it->name;
                fields["candidate_detail"] = it->detail;
                if (!it->denial.empty()) {
                    fields["candidate_detail"] += text("separator") + it->denial;
                }
            }
        }
        present("form");
    }

    void changed() {
        confirming = false;
        if (change_handler) {
            busy = true;
            awaiting_preview = true;
            refresh();
            change_handler(request);
        } else {
            refresh();
        }
    }

    void cycle(bool people, int direction) {
        const auto& options = people ? snapshot.commanders : snapshot.provinces;
        if (options.empty())
            return;
        const auto id = people ? request.commander : request.province;
        const auto found = std::ranges::find(options, id, &ArmyMusterOption::id);
        auto index = found == options.end() || (people && !request.commander_selected)
                         ? (direction > 0 ? -1 : 0)
                         : static_cast<int>(found - options.begin());
        const auto count = static_cast<int>(options.size());
        index = (index + direction + count) % count;
        if (people) {
            request.commander = options[static_cast<std::size_t>(index)].id;
            request.commander_selected = true;
        } else {
            request.province = options[static_cast<std::size_t>(index)].id;
        }
        changed();
    }

    void act(const std::string& action) {
        if (action == "escape" || action == "close") {
            if (confirming && action == "escape") {
                confirming = false;
                refresh();
                return;
            }
            present("");
            if (close_handler)
                close_handler();
            return;
        }
        if (busy)
            return;
        if (action == "edit") {
            confirming = false;
            refresh();
        } else if (action == "review" && !blocked) {
            confirming = true;
            refresh();
        } else if (action == "submit" && confirming && !blocked && commit_handler) {
            busy = true;
            refresh();
            commit_handler(snapshot);
        } else if (!confirming) {
            if (action == "province_prev")
                cycle(false, -1);
            else if (action == "province_next")
                cycle(false, 1);
            else if (action == "person_prev")
                cycle(true, -1);
            else if (action == "person_next")
                cycle(true, 1);
            else if (action == "detach") {
                request.commander_selected = true;
                request.commander = kArmyMusterNoSelection;
                changed();
            } else if (action == "type" && !commander) {
                request.mode = levy ? Mode::Regular : Mode::Levy;
                changed();
            }
        }
    }
};

ArmyMusterWindow::ArmyMusterWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ArmyMusterWindow::~ArmyMusterWindow() = default;

core::Result<std::unique_ptr<ArmyMusterWindow>> ArmyMusterWindow::create(engine::UiContext& ui,
                                                                         const std::filesystem::path& path,
                                                                         const loc::Localizer& strings) {
    using Result = core::Result<std::unique_ptr<ArmyMusterWindow>>;
    auto m = std::make_unique<Impl>();
    if (!m->load(ui,
                 path,
                 strings,
                 "army_muster",
                 {"heading",
                  "subtitle",
                  "price",
                  "price_caption",
                  "type",
                  "location",
                  "summary",
                  "resources",
                  "training",
                  "limits",
                  "consequences",
                  "current",
                  "selected",
                  "candidate_detail",
                  "denial",
                  "infantry",
                  "cavalry",
                  "artillery",
                  "irregular",
                  "parameters_caption",
                  "confirmation_caption",
                  "type_caption",
                  "province_caption",
                  "infantry_caption",
                  "cavalry_caption",
                  "artillery_caption",
                  "irregular_caption",
                  "commander_caption",
                  "current_caption",
                  "review",
                  "submit",
                  "edit",
                  "close",
                  "previous",
                  "next",
                  "detach",
                  "scroll_hint",
                  "cancel_note"},
                 *m))
        return Result::err(core::Error{98, "cannot open the army muster window"});
    for (const auto* key : {"parameters_caption",
                            "confirmation_caption",
                            "type_caption",
                            "province_caption",
                            "infantry_caption",
                            "cavalry_caption",
                            "artillery_caption",
                            "irregular_caption",
                            "commander_caption",
                            "current_caption",
                            "review",
                            "submit",
                            "edit",
                            "close",
                            "previous",
                            "next",
                            "detach",
                            "scroll_hint",
                            "cancel_note"})
        m->fields[key] = m->text(key);
    return Result::ok(std::unique_ptr<ArmyMusterWindow>(new ArmyMusterWindow(std::move(m))));
}

void ArmyMusterWindow::set_handlers(CloseHandler close, ChangeHandler change, CommitHandler commit) {
    impl_->close_handler = std::move(close);
    impl_->change_handler = std::move(change);
    impl_->commit_handler = std::move(commit);
}

void ArmyMusterWindow::show(const ArmyMusterView& view) {
    auto& m = *impl_;
    if (m.initialized && m.snapshot == view && !m.page.empty() && !m.awaiting_preview)
        return;
    const bool own_edit = m.initialized && view.request == m.request;
    if (!own_edit) {
        m.request = view.request;
        m.invalid = {};
        for (std::size_t k = 0; k < kCounts.size(); ++k)
            m.fields[kCounts[k]] = std::to_string(view.request.composition[k]);
    }
    m.snapshot = view;
    m.initialized = true;
    m.busy = false;
    m.awaiting_preview = false;
    m.confirming = false;
    m.refresh();
}

void ArmyMusterWindow::close() {
    impl_->present("");
    impl_->initialized = false;
    impl_->busy = false;
    impl_->awaiting_preview = false;
    impl_->confirming = false;
}

Rml::ElementDocument* ArmyMusterWindow::document() const {
    return impl_->document();
}
}  // namespace pat::ui
