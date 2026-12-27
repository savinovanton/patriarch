#include "pat/ui/crisis_notice_window.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_sheet.hpp"

namespace pat::ui {

struct CrisisNoticeWindow::Impl {
    detail::ReviewSheet sheet;
    CrisisBulletin bulletin;
    std::function<void()> close;
    Submit resume;

    ~Impl() { sheet.unload(); }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<CrisisNotice>()) {
            row.RegisterMember("date", &CrisisNotice::date);
            row.RegisterMember("text", &CrisisNotice::text);
            row.RegisterMember("critical", &CrisisNotice::critical);
        }
        ctor.RegisterArray<std::vector<CrisisNotice>>();
        ctor.Bind("notices", &bulletin.rows);
        ctor.BindEventCallback(
            "scroll_rows", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) {
                using K = Rml::Input::KeyIdentifier;
                const auto key = static_cast<K>(event.GetParameter<int>("key_identifier", 0));
                if (key == K::KI_ESCAPE) {
                    event.StopPropagation();
                    act("escape");
                    return;
                }
                if (key != K::KI_DOWN && key != K::KI_UP && key != K::KI_NEXT && key != K::KI_PRIOR)
                    return;
                if (auto* list = sheet.document()->GetElementById("bulletin-list")) {
                    const auto amount =
                        key == K::KI_NEXT || key == K::KI_PRIOR ? list->GetClientHeight() * 0.8f : 64.f;
                    const auto sign = key == K::KI_DOWN || key == K::KI_NEXT ? 1.f : -1.f;
                    list->SetScrollTop(list->GetScrollTop() + sign * amount);
                    event.StopPropagation();
                }
            });
    }

    void rejected() {
        sheet.busy = false;
        sheet.fields["error"] = sheet.loc->format("ui.bulletin.failed");
        sheet.model.DirtyAllVariables();
    }

    void act(std::string_view action) {
        if (sheet.page.empty() || sheet.busy)
            return;
        if (action == "escape" || action == "close") {
            sheet.present({});
            if (close)
                close();
        } else if (action == "resume" && resume && !bulletin.rows.empty()) {
            CrisisRequest request;
            request.action = CrisisAction::Acknowledge;
            request.sequence = bulletin.through;
            sheet.busy = true;
            sheet.fields["error"].clear();
            if (!resume(request))
                rejected();
            else
                sheet.model.DirtyAllVariables();
        }
    }
};

CrisisNoticeWindow::CrisisNoticeWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
CrisisNoticeWindow::~CrisisNoticeWindow() = default;

core::Result<std::unique_ptr<CrisisNoticeWindow>>
CrisisNoticeWindow::create(engine::UiContext& ui,
                           const std::filesystem::path& document,
                           const std::filesystem::path& icons,
                           const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<CrisisNoticeWindow>>;
    auto impl = std::make_unique<Impl>();
    auto& fields = impl->sheet.fields;
    fields["art"] = detail::relative_dir(icons.parent_path() / "art", document);
    fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", document);
    if (!impl->sheet.load(ui,
                          document,
                          loc,
                          "crisis_notice_window",
                          {"art",      "decor",      "title",       "subtitle",     "clock",
                           "paused",   "inbox",      "state",       "sovereign",    "health",
                           "phase",    "phase_hint", "instruction", "resume_label", "close_label",
                           "read_all", "error",      "court",       "date",         "window_state"},
                          *impl))
        return Result::err({104, "cannot load the court bulletin"});
    for (const auto* key : {"title",
                            "subtitle",
                            "clock",
                            "paused",
                            "inbox",
                            "state",
                            "instruction",
                            "resume_label",
                            "close_label",
                            "read_all",
                            "court"})
        fields[key] = loc.format(std::string("ui.bulletin.") + key);
    return Result::ok(std::unique_ptr<CrisisNoticeWindow>(new CrisisNoticeWindow(std::move(impl))));
}

void CrisisNoticeWindow::update(CrisisBulletin bulletin, const RealmStateView& realm) {
    impl_->bulletin = std::move(bulletin);
    auto& sheet = impl_->sheet;
    auto& fields = sheet.fields;
    const auto& loc = *sheet.loc;
    fields["sovereign"] =
        realm.emperor.name.empty() ? loc.format("ui.crisis.realm.vacant") : realm.emperor.name;
    fields["health"] = realm.health;
    fields["phase"] = realm.phase_name;
    fields["phase_hint"] = realm.phase_hint;
    fields["window_state"] =
        loc.format(realm.window_open ? "ui.crisis.plots.window.open" : "ui.crisis.plots.window.closed");
    fields["date"] = impl_->bulletin.rows.empty() ? std::string{} : impl_->bulletin.rows.front().date;
    if (impl_->bulletin.rows.empty())
        show(false);
    else if (visible())
        sheet.model.DirtyAllVariables();
}

void CrisisNoticeWindow::show(bool visible) {
    auto& sheet = impl_->sheet;
    sheet.busy = false;
    sheet.fields["error"].clear();
    const bool present = visible && !impl_->bulletin.rows.empty();
    sheet.present(present ? "bulletin" : "");
    if (present) {
        if (auto* rows = sheet.document()->GetElementById("bulletin-list"))
            rows->SetScrollTop(0.f);
    }
}

bool CrisisNoticeWindow::visible() const {
    return !impl_->sheet.page.empty();
}
Rml::ElementDocument* CrisisNoticeWindow::document() const {
    return impl_->sheet.document();
}
void CrisisNoticeWindow::set_close_handler(std::function<void()> handler) {
    impl_->close = std::move(handler);
}
void CrisisNoticeWindow::set_resume_handler(Submit handler) {
    impl_->resume = std::move(handler);
}
void CrisisNoticeWindow::resume_rejected() {
    impl_->rejected();
}

}  // namespace pat::ui
