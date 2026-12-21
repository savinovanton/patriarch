#include "pat/ui/feud_window.hpp"

#include "pat/ui/text.hpp"

#include <RmlUi/Core.h>

#include <optional>
#include <utility>
#include <vector>

namespace pat::ui {
namespace {
constexpr const char* kModel = "feud_window";
constexpr std::array<const char*, 3> kLevels{"cooling", "rivalry", "feud"};
constexpr std::array<const char*, 4> kChoices{"talk", "open", "postpone", "restrain"};

// The document indexes three visible rows starting at Cooling.
std::optional<int> row_index(RelationLevel level) {
    switch (level) {
        case RelationLevel::Cooling:
            return 0;
        case RelationLevel::Rivalry:
            return 1;
        case RelationLevel::Feud:
            return 2;
        case RelationLevel::None:
            break;
    }
    return std::nullopt;
}

struct LevelRow {
    int index;
    std::string name;
    std::string mark;
    std::string threshold;
    std::string action;
};
}  // namespace

struct FeudWindow::Impl {
    Rml::Context* context = nullptr;
    const loc::Localizer* loc = nullptr;
    Rml::DataModelHandle model;
    Handler handler;
    Mode mode = Mode::Hidden;
    int shown = 0;
    int level = 0;
    std::string id;
    std::optional<FeudChoice> pending;
    std::array<FeudChoice, 2> choices{};
    std::array<std::string, 2> disabled;
    bool upper_off = false;
    bool lower_off = false;

    std::vector<LevelRow> rows;
    std::string badge;
    std::string brand, house, section, title, subtitle, narrative, causes, reasons, effect;
    std::string option, summary, detail, alternative, upper, lower, dismiss;
    std::string unavailable, explanation, relation, truce, until;

    [[nodiscard]] std::string text(const std::string& key) const { return loc->format("ui.feud." + key); }

    void heading(const std::string& name, const std::string& page) {
        house = loc->format("ui.hud.house", {loc::Arg("name", upper_text(name))});
        section = text(page + ".section");
        title = text(page + ".title");
        subtitle = text(page + ".subtitle");
    }

    void buttons() {
        upper_off = pending.has_value() || !disabled[0].empty() || !handler;
        lower_off = pending.has_value() || !disabled[1].empty() || !handler;
        model.DirtyVariable("upper_off");
        model.DirtyVariable("lower_off");
    }

    void choose(std::size_t index) {
        if (mode != Mode::Event || index >= choices.size() || pending || !disabled[index].empty() ||
            !handler) {
            return;
        }
        pending = choices[index];
        buttons();
        // The handler may resolve the choice synchronously.
        handler(id, *pending);
    }

    void show(Mode next) {
        mode = next;
        shown = static_cast<int>(mode);
        model.DirtyAllVariables();
        if (auto* doc = context->GetDocument(kModel)) {
            if (next == Mode::Hidden) {
                doc->Hide();
            } else if (next == Mode::Toast) {
                doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
            } else {
                doc->Show(Rml::ModalFlag::Modal, Rml::FocusFlag::Document);
            }
        }
    }

    void dismiss_sheet() {
        if (mode == Mode::Answer || mode == Mode::Restrictions || mode == Mode::Levels) {
            show(Mode::Hidden);
        }
    }
};

FeudWindow::FeudWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

FeudWindow::~FeudWindow() {
    if (auto* doc = document()) {
        doc->Close();
        impl_->context->Update();
    }
    impl_->context->RemoveDataModel(kModel);
}

core::Result<std::unique_ptr<FeudWindow>>
FeudWindow::create(engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<FeudWindow>>;
    auto impl = std::make_unique<Impl>();
    Impl* m = impl.get();
    m->context = ui.context();
    m->loc = &loc;
    auto ctor = m->context->CreateDataModel(kModel);
    if (!ctor) {
        return Result::err(core::Error{95, "cannot create the feud data model"});
    }
    if (auto row = ctor.RegisterStruct<LevelRow>()) {
        row.RegisterMember("index", &LevelRow::index);
        row.RegisterMember("name", &LevelRow::name);
        row.RegisterMember("mark", &LevelRow::mark);
        row.RegisterMember("threshold", &LevelRow::threshold);
        row.RegisterMember("action", &LevelRow::action);
    }
    ctor.RegisterArray<std::vector<LevelRow>>();
    for (const char* key : kLevels) {
        const std::string prefix(key);
        m->rows.push_back(
            {static_cast<int>(m->rows.size()), m->text(prefix + ".name"), m->text(prefix + ".mark"), {}, {}});
    }
    m->rows[0].action = m->text("appoint");
    m->rows[1].action = m->text("marriage");
    m->rows[2].action = m->text("order");
    m->brand = loc.format("ui.menu.brand");
    m->causes = m->text("causes");
    m->option = m->text("option");
    m->alternative = m->text("alternative");
    m->dismiss = m->text("close");
    m->unavailable = m->text("unavailable");
    m->explanation = m->text("explanation");
    m->relation = m->text("relation");
    m->truce = m->text("truce");
    ctor.Bind("shown", &m->shown);
    ctor.Bind("level", &m->level);
    ctor.Bind("rows", &m->rows);
    ctor.Bind("badge", &m->badge);
    ctor.Bind("brand", &m->brand);
    ctor.Bind("house", &m->house);
    ctor.Bind("section", &m->section);
    ctor.Bind("title", &m->title);
    ctor.Bind("subtitle", &m->subtitle);
    ctor.Bind("narrative", &m->narrative);
    ctor.Bind("causes", &m->causes);
    ctor.Bind("reasons", &m->reasons);
    ctor.Bind("effect", &m->effect);
    ctor.Bind("option", &m->option);
    ctor.Bind("summary", &m->summary);
    ctor.Bind("detail", &m->detail);
    ctor.Bind("alternative", &m->alternative);
    ctor.Bind("upper", &m->upper);
    ctor.Bind("lower", &m->lower);
    ctor.Bind("dismiss", &m->dismiss);
    ctor.Bind("unavailable", &m->unavailable);
    ctor.Bind("explanation", &m->explanation);
    ctor.Bind("relation", &m->relation);
    ctor.Bind("truce", &m->truce);
    ctor.Bind("until", &m->until);
    ctor.Bind("upper_off", &m->upper_off);
    ctor.Bind("lower_off", &m->lower_off);
    m->model = ctor.GetModelHandle();
    ctor.BindEventCallback("choose", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->choose(static_cast<std::size_t>(args.front().Get<int>()));
        }
    });
    ctor.BindEventCallback(
        "close", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m->dismiss_sheet(); });
    ctor.BindEventCallback("key", [m](Rml::DataModelHandle, Rml::Event& ev, const Rml::VariantList&) {
        if (ev.GetParameter<int>("key_identifier", 0) == Rml::Input::KI_ESCAPE) {
            ev.StopPropagation();
            m->dismiss_sheet();
        }
    });
    auto* loaded = ui.load_document(document);
    if (!loaded || loaded->GetId() != kModel) {
        if (loaded) {
            loaded->Close();
            ui.context()->Update();
        }
        ui.context()->RemoveDataModel(kModel);
        return Result::err(core::Error{94, "cannot load the feud window document"});
    }
    loaded->Hide();
    return Result::ok(std::unique_ptr<FeudWindow>(new FeudWindow(std::move(impl))));
}

void FeudWindow::set_choice_handler(Handler handler) {
    impl_->handler = std::move(handler);
    impl_->buttons();
}

bool FeudWindow::show_event(const FeudEventView& event) {
    auto& m = *impl_;
    const auto index = row_index(event.level);
    if (event.id.empty() || !index || event.level == RelationLevel::Cooling) {
        return false;
    }
    if (m.id != event.id) {
        m.pending.reset();
    }
    m.id = event.id;
    m.level = *index;
    const std::string prefix = kLevels[m.level];
    m.heading(event.house, prefix);
    m.badge = upper_text(m.rows[m.level].name);
    m.narrative = event.narrative;
    m.reasons = event.reasons;
    m.effect = m.text(prefix + ".effect");
    m.summary = m.text(prefix + ".summary");
    m.detail = m.text(prefix + ".detail");
    m.disabled = event.unavailable;
    m.choices = event.level == RelationLevel::Feud ? std::array{FeudChoice::Postpone, FeudChoice::Restrain}
                                                   : std::array{FeudChoice::Talk, FeudChoice::LeaveOpen};
    const auto caption = [&](std::size_t i) {
        return m.disabled[i].empty() ? m.text(kChoices[static_cast<std::size_t>(m.choices[i])])
                                     : m.disabled[i];
    };
    m.upper = caption(0);
    m.lower = caption(1);
    m.buttons();
    m.show(Mode::Event);
    return true;
}

bool FeudWindow::show_toast(RelationLevel level, const std::string& first, const std::string& second) {
    auto& m = *impl_;
    const auto index = row_index(level);
    if ((m.mode != Mode::Hidden && m.mode != Mode::Toast) || !index) {
        return false;
    }
    m.level = *index;
    m.narrative = m.loc->format(std::string("ui.feud.") + kLevels[m.level] + ".toast",
                                {loc::Arg("first", first), loc::Arg("second", second)});
    m.show(Mode::Toast);
    return true;
}

bool FeudWindow::resolve(const std::string& event_id, FeudChoice choice, bool accepted) {
    auto& m = *impl_;
    if (m.mode != Mode::Event || m.id != event_id || m.pending != choice) {
        return false;
    }
    m.pending.reset();
    m.buttons();
    if (accepted) {
        const std::string key = kChoices[static_cast<std::size_t>(choice)];
        m.title = m.text(key + ".title");
        m.narrative = m.text(key + ".body");
        m.show(Mode::Answer);
    }
    return true;
}

void FeudWindow::show_restrictions(const std::string& house) {
    if (mode() != Mode::Event) {
        impl_->heading(house, "blocked");
        impl_->show(Mode::Restrictions);
    }
}

void FeudWindow::show_levels(const std::string& house, const RelationLevelsView& levels) {
    if (mode() == Mode::Event) {
        return;
    }
    impl_->heading(house, "levels");
    for (std::size_t i = 0; i < impl_->rows.size(); ++i) {
        impl_->rows[i].threshold = impl_->loc->format(
            "ui.feud.threshold", {loc::Arg("n", format_delta(*impl_->loc, levels.thresholds[i]))});
    }
    impl_->until = levels.truce_until;
    impl_->show(Mode::Levels);
}

void FeudWindow::close() {
    impl_->pending.reset();
    impl_->show(Mode::Hidden);
}

FeudWindow::Mode FeudWindow::mode() const {
    return impl_->mode;
}

Rml::ElementDocument* FeudWindow::document() const {
    return impl_->context->GetDocument(kModel);
}

}  // namespace pat::ui
