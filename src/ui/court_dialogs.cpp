#include "pat/ui/court_dialogs.hpp"

#include "pat/ui/text.hpp"

#include <RmlUi/Core.h>

#include <algorithm>
#include <system_error>
#include <utility>

namespace pat::ui {

namespace {

constexpr const char* kModelName = "court_dialogs";

// The petition boards space the amount buttons 146 dp apart.
constexpr int kStepPitch = 146;

using loc::Arg;

/// Captions and texts of the open window (one struct so that the document reads them as `t.name`).
struct Texts {
    Rml::String gift_title;
    Rml::String gift_subtitle;
    Rml::String amount;
    Rml::String favor;
    Rml::String treasury;
    Rml::String send;
    Rml::String sent_title;
    Rml::String sent_text;
    Rml::String to_court;
    Rml::String pet_title;
    Rml::String pet_rate;
    Rml::String pet_value;
    Rml::String pet_rest;
    Rml::String pet_note;
};

struct StepRow {
    int index = 0;
    Rml::String label;
    Rml::String left;
    Rml::String denial;
    std::int32_t influence_x100 = 0;
    bool unavailable = false;
};

}  // namespace

struct CourtDialogs::Impl {
    engine::UiContext* ui = nullptr;
    const loc::Localizer* loc = nullptr;
    Rml::DataModelHandle handle;
    std::string source_url;
    GiftSnapshot gift;
    PetitionReview petition;
    std::size_t petition_preview = 0;
    Mode mode = Mode::None;
    std::function<void(std::int64_t)> on_gift;
    std::function<void(std::int32_t)> on_petition;
    std::function<void()> on_closed;

    // ---- bound variables (names are used by the document)
    Texts t;
    std::vector<StepRow> rows;
    int shown = 0;  // 0 none, 1 gift, 2 sent, 3 petition
    int pet_sel = 0;
    bool can_send = false;
    bool gift_pending = false;
    bool gift_denied = false;
    bool petition_denied = false;
    bool at_min = true;  // the minus / plus button is at the end of the steps (the board paints it sand)
    bool at_max = true;

    struct KeyListener : Rml::EventListener {
        Impl* owner = nullptr;
        void ProcessEvent(Rml::Event& ev) override { owner->handle_key(ev); }
    } key_listener;

    [[nodiscard]] Rml::ElementDocument* find_document() const {
        Rml::Context* ctx = ui->context();
        for (int i = 0; i < ctx->GetNumDocuments(); ++i) {
            Rml::ElementDocument* doc = ctx->GetDocument(i);
            if (doc != nullptr && doc->GetSourceURL() == source_url) {
                return doc;
            }
        }
        return nullptr;
    }

    [[nodiscard]] const GiftStepView* gift_step() const {
        return gift.selected < gift.steps.size() ? &gift.steps[gift.selected] : nullptr;
    }

    void refresh_gift() {
        t.gift_title = loc->format("ui.court.gift.title");
        t.gift_subtitle = loc->format("ui.court.gift.subtitle");
        const GiftStepView* step = gift_step();
        if (step != nullptr && step->affordable) {
            t.favor = loc->format("ui.court.gift.favor", {Arg("value", format_hundredths(step->favor_x100))});
            t.treasury =
                step->treasury_after_kop
                    ? loc->format(
                          "ui.court.gift.treasury_exact",
                          {Arg("n",
                               format_hundredths(*loc, *step->treasury_after_kop, HundredthsStyle::Roubles))})
                    : loc->format("ui.court.gift.treasury", {Arg("n", step->treasury_after_rubles)});
            t.send = loc->format("ui.court.gift.send");
        } else if (step != nullptr && !step->denial.empty()) {
            t.favor = step->denial;
            t.treasury.clear();
            if (step->treasury_kop) {
                const auto have = format_hundredths(*loc, *step->treasury_kop, HundredthsStyle::Roubles);
                t.treasury =
                    step->shortfall_kop > 0
                        ? loc->format(
                              "ui.court.gift.treasury_short_exact",
                              {Arg("have", have),
                               Arg("missing",
                                   format_hundredths(*loc, step->shortfall_kop, HundredthsStyle::Roubles))})
                        : loc->format("ui.court.gift.treasury_current", {Arg("n", have)});
            }
            t.send = loc->format("ui.court.gift.unavailable");
        } else {
            // The treasury cannot pay the step (board "1500 ₽"): the reason in red, the shortage, a dead
            // button. The treasury now is what is left after the gift plus the gift.
            const std::int64_t have = step != nullptr ? step->treasury_after_rubles + step->rubles : 0;
            const std::int64_t missing = step != nullptr ? -step->treasury_after_rubles : 0;
            t.favor = loc->format("ui.court.gift.short");
            t.treasury =
                loc->format("ui.court.gift.treasury_short", {Arg("have", have), Arg("missing", missing)});
            t.send = loc->format("ui.court.gift.unavailable");
        }
        t.amount =
            step != nullptr ? loc->format("ui.court.gift.amount", {Arg("n", step->rubles)}) : Rml::String();
        gift_denied = step == nullptr || !step->affordable;
        can_send = !gift_pending && !gift_denied;
        if (gift_pending)
            t.send = loc->format("ui.court.gift.pending");
        at_min = gift_pending || gift.selected == 0;
        at_max = gift_pending || gift.selected + 1 >= gift.steps.size();
        handle.DirtyVariable("t");
        handle.DirtyVariable("can_send");
        handle.DirtyVariable("gift_pending");
        handle.DirtyVariable("gift_denied");
        handle.DirtyVariable("at_min");
        handle.DirtyVariable("at_max");
    }

    void refresh_sent() {
        t.sent_title = loc->format("ui.court.sent.title");
        t.sent_text = loc->format("ui.court.sent.text");
        t.to_court = loc->format("ui.court.sent.to_court");
        handle.DirtyVariable("t");
    }

    [[nodiscard]] std::string petition_denial(const PetitionStepView& step) const {
        if (step.influence_x100 < 0 || step.influence_x100 > petition.max_spend_x100) {
            return loc->format("ui.court.petition.out_of_range");
        }
        if (!step.denial.empty()) {
            return step.denial;
        }
        if (step.shortfall_x100 > 0) {
            return loc->format("ui.court.petition.shortfall",
                               {Arg("n", format_hundredths(*loc, step.shortfall_x100))});
        }
        return step.available ? std::string{} : loc->format("ui.court.petition.unavailable");
    }

    void refresh_petition() {
        t.pet_title = loc->format("ui.court.petition.title");
        t.pet_rate = loc->format("ui.court.petition.rate",
                                 {Arg("per", format_hundredths(*loc, petition.per_weight_x100)),
                                  Arg("max", format_hundredths(*loc, petition.max_spend_x100))});
        t.pet_note = loc->format("ui.court.petition.note");
        rows.clear();
        rows.reserve(petition.steps.size());
        for (std::size_t i = 0; i < petition.steps.size(); ++i) {
            const auto& step = petition.steps[i];
            StepRow row;
            row.index = static_cast<int>(i);
            row.influence_x100 = step.influence_x100;
            row.label = format_hundredths(*loc, step.influence_x100);
            row.left = std::to_string(i * kStepPitch) + "dp";
            row.denial = petition_denial(step);
            row.unavailable = !row.denial.empty();
            rows.push_back(std::move(row));
        }
        t.pet_value.clear();
        t.pet_rest = loc->format("ui.court.petition.unavailable");
        petition_denied = true;
        if (petition_preview < petition.steps.size()) {
            const auto& step = petition.steps[petition_preview];
            const auto& row = rows[petition_preview];
            t.pet_value =
                loc->format("ui.court.petition.value", {Arg("n", row.label), Arg("w", step.weight_bonus)});
            petition_denied = row.unavailable;
            t.pet_rest = petition_denied
                             ? row.denial
                             : loc->format("ui.court.petition.rest",
                                           {Arg("n", format_hundredths(*loc, step.balance_after_x100))});
        }
        pet_sel = static_cast<int>(petition.selected);
        handle.DirtyVariable("t");
        handle.DirtyVariable("rows");
        handle.DirtyVariable("pet_sel");
        handle.DirtyVariable("petition_denied");
    }

    void set_mode(Mode next) {
        mode = next;
        shown = static_cast<int>(next);
        handle.DirtyVariable("shown");
        Rml::ElementDocument* doc = find_document();
        if (doc == nullptr) {
            return;
        }
        if (next == Mode::None) {
            doc->Hide();
        } else {
            // Modal: the mouse and Tab stay in this document; the focus starts on the document itself.
            doc->Show(Rml::ModalFlag::Modal, Rml::FocusFlag::Document);
        }
    }

    void close_by_player() {
        if (mode == Mode::None || gift_pending) {
            return;
        }
        set_mode(Mode::None);
        if (on_closed) {
            on_closed();
        }
    }

    void step_gift(int delta) {
        if (mode != Mode::Gift || gift_pending || gift.steps.empty()) {
            return;
        }
        const int last = static_cast<int>(gift.steps.size()) - 1;
        const int next = std::clamp(static_cast<int>(gift.selected) + delta, 0, last);
        gift.selected = static_cast<std::size_t>(next);
        refresh_gift();
    }

    bool send_gift() {
        const GiftStepView* step = gift_step();
        if (mode != Mode::Gift || gift_pending || step == nullptr || !step->affordable) {
            return false;
        }
        if (on_gift) {
            on_gift(step->rubles);
        }
        return true;
    }

    bool choose_petition(std::size_t index) {
        if (mode != Mode::Petition || index >= petition.steps.size()) {
            return false;
        }
        petition_preview = index;
        if (rows[index].unavailable) {
            refresh_petition();
            return false;
        }
        petition.selected = index;
        const auto amount = petition.steps[index].influence_x100;
        refresh_petition();
        if (on_petition) {
            on_petition(amount);
        }
        return true;
    }

    void handle_key(Rml::Event& ev) {
        if (mode == Mode::None) {
            return;
        }
        const auto key = static_cast<Rml::Input::KeyIdentifier>(
            ev.GetParameter<int>("key_identifier", static_cast<int>(Rml::Input::KI_UNKNOWN)));
        if (key == Rml::Input::KI_ESCAPE) {
            ev.StopPropagation();  // closes the window; the game must not treat it as "open the menu"
            close_by_player();
        } else if (mode == Mode::Gift && (key == Rml::Input::KI_LEFT || key == Rml::Input::KI_RIGHT)) {
            step_gift(key == Rml::Input::KI_LEFT ? -1 : 1);
            ev.StopPropagation();
        } else if (mode == Mode::Petition && (key == Rml::Input::KI_LEFT || key == Rml::Input::KI_RIGHT)) {
            const auto* focus = ui->context()->GetFocusElement();
            const auto current = focus ? focus->GetAttribute<int>("data-petition-index", pet_sel) : pet_sel;
            const int delta = key == Rml::Input::KI_LEFT ? -1 : 1;
            for (int next = current + delta; next >= 0 && next < static_cast<int>(rows.size());
                 next += delta) {
                if (!rows[static_cast<std::size_t>(next)].unavailable) {
                    if (auto* doc = find_document()) {
                        if (auto* option = doc->GetElementById("court-step-" + std::to_string(next))) {
                            option->Focus();
                        }
                    }
                    ui->context()->GetRootElement()->SetClass("kbd", true);
                    break;
                }
            }
            ev.StopPropagation();
        }
    }
};

CourtDialogs::CourtDialogs(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

CourtDialogs::~CourtDialogs() {
    if (impl_ != nullptr && impl_->ui != nullptr) {
        Rml::Context* ctx = impl_->ui->context();
        if (Rml::ElementDocument* doc = impl_->find_document()) {
            doc->RemoveEventListener(Rml::EventId::Keydown, &impl_->key_listener, true);
            doc->Close();
        }
        ctx->Update();  // lets the context drop the closed document before the model goes
        ctx->RemoveDataModel(kModelName);
    }
}

core::Result<std::unique_ptr<CourtDialogs>> CourtDialogs::create(engine::UiContext& ui,
                                                                 const std::filesystem::path& document,
                                                                 const loc::Localizer& loc) {
    using R = core::Result<std::unique_ptr<CourtDialogs>>;
    auto impl = std::make_unique<Impl>();
    impl->ui = &ui;
    impl->loc = &loc;

    Rml::DataModelConstructor ctor = ui.context()->CreateDataModel(kModelName);
    if (!ctor) {
        return R::err(core::Error{95, "cannot create the court dialogs data model"});
    }
    if (auto texts = ctor.RegisterStruct<Texts>()) {
        texts.RegisterMember("gift_title", &Texts::gift_title);
        texts.RegisterMember("gift_subtitle", &Texts::gift_subtitle);
        texts.RegisterMember("amount", &Texts::amount);
        texts.RegisterMember("favor", &Texts::favor);
        texts.RegisterMember("treasury", &Texts::treasury);
        texts.RegisterMember("send", &Texts::send);
        texts.RegisterMember("sent_title", &Texts::sent_title);
        texts.RegisterMember("sent_text", &Texts::sent_text);
        texts.RegisterMember("to_court", &Texts::to_court);
        texts.RegisterMember("pet_title", &Texts::pet_title);
        texts.RegisterMember("pet_rate", &Texts::pet_rate);
        texts.RegisterMember("pet_value", &Texts::pet_value);
        texts.RegisterMember("pet_rest", &Texts::pet_rest);
        texts.RegisterMember("pet_note", &Texts::pet_note);
    }
    if (auto row = ctor.RegisterStruct<StepRow>()) {
        row.RegisterMember("index", &StepRow::index);
        row.RegisterMember("label", &StepRow::label);
        row.RegisterMember("left", &StepRow::left);
        row.RegisterMember("denial", &StepRow::denial);
        row.RegisterMember("influence_x100", &StepRow::influence_x100);
        row.RegisterMember("unavailable", &StepRow::unavailable);
    }
    ctor.RegisterArray<std::vector<StepRow>>();

    Impl* m = impl.get();
    ctor.Bind("t", &m->t);
    ctor.Bind("rows", &m->rows);
    ctor.Bind("shown", &m->shown);
    ctor.Bind("pet_sel", &m->pet_sel);
    ctor.Bind("petition_denied", &m->petition_denied);
    ctor.Bind("can_send", &m->can_send);
    ctor.Bind("gift_pending", &m->gift_pending);
    ctor.Bind("gift_denied", &m->gift_denied);
    ctor.Bind("at_min", &m->at_min);
    ctor.Bind("at_max", &m->at_max);
    m->handle = ctor.GetModelHandle();

    ctor.BindEventCallback("step", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->step_gift(args[0].Get<int>());
        }
    });
    ctor.BindEventCallback(
        "send", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m->send_gift(); });
    ctor.BindEventCallback("pick", [m](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) {
        const auto* button = event.GetCurrentElement();
        const auto index = button->GetAttribute<int>("data-petition-index", -1);
        if (index < 0 || static_cast<std::size_t>(index) >= m->petition.steps.size()) {
            return;
        }
        const auto step = static_cast<std::size_t>(index);
        // A replaced snapshot can still have an older caption until RmlUi updates the document.
        if (button->GetAttribute<int>("data-petition-amount", -1) == m->petition.steps[step].influence_x100) {
            m->choose_petition(step);
        }
    });
    ctor.BindEventCallback(
        "close", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m->close_by_player(); });
    m->refresh_gift();
    m->refresh_sent();
    m->refresh_petition();

    Rml::ElementDocument* loaded = ui.load_document(document);
    if (loaded == nullptr) {
        ui.context()->RemoveDataModel(kModelName);
        m->ui = nullptr;
        return R::err(core::Error{94, "cannot load the court dialogs document " + document.generic_string()});
    }
    m->source_url = loaded->GetSourceURL();
    m->key_listener.owner = m;
    loaded->AddEventListener(Rml::EventId::Keydown, &m->key_listener, /*in_capture_phase=*/true);
    loaded->Hide();
    return R::ok(std::unique_ptr<CourtDialogs>(new CourtDialogs(std::move(impl))));
}

void CourtDialogs::show_gift(const GiftSnapshot& snapshot) {
    if (impl_->gift_pending)
        return;
    impl_->gift = snapshot;
    if (impl_->gift.selected >= impl_->gift.steps.size()) {
        impl_->gift.selected = 0;
    }
    impl_->refresh_gift();
    impl_->set_mode(Mode::Gift);
}

void CourtDialogs::show_gift_sent() {
    impl_->gift_pending = false;
    impl_->refresh_sent();
    impl_->set_mode(Mode::GiftSent);
}

void CourtDialogs::set_gift_pending(bool pending) {
    impl_->gift_pending = pending && impl_->mode == Mode::Gift;
    impl_->refresh_gift();
}

void CourtDialogs::show_petition(const PetitionReview& review) {
    if (impl_->gift_pending)
        return;
    impl_->petition = review;
    if (impl_->petition.selected >= impl_->petition.steps.size()) {
        impl_->petition.selected = 0;
    }
    impl_->petition_preview = impl_->petition.selected;
    impl_->refresh_petition();
    if (impl_->mode != Mode::Petition) {
        impl_->set_mode(Mode::Petition);
    }
}

void CourtDialogs::close() {
    impl_->gift_pending = false;
    impl_->set_mode(Mode::None);
}

CourtDialogs::Mode CourtDialogs::mode() const {
    return impl_->mode;
}

bool CourtDialogs::visible() const {
    return impl_->mode != Mode::None;
}

void CourtDialogs::set_gift_handler(std::function<void(std::int64_t)> handler) {
    impl_->on_gift = std::move(handler);
}

void CourtDialogs::set_petition_handler(std::function<void(std::int32_t)> handler) {
    impl_->on_petition = std::move(handler);
}

void CourtDialogs::set_closed_handler(std::function<void()> handler) {
    impl_->on_closed = std::move(handler);
}

void CourtDialogs::step_gift(int delta) {
    impl_->step_gift(delta);
}

std::size_t CourtDialogs::gift_selected() const {
    return impl_->gift.selected;
}

bool CourtDialogs::send_gift() {
    return impl_->send_gift();
}

bool CourtDialogs::choose_petition(std::size_t index) {
    return impl_->choose_petition(index);
}

std::size_t CourtDialogs::petition_selected() const {
    return impl_->petition.selected;
}

void CourtDialogs::relocalize() {
    impl_->refresh_gift();
    impl_->refresh_sent();
    impl_->refresh_petition();
}

Rml::ElementDocument* CourtDialogs::document() const {
    return impl_->find_document();
}

}  // namespace pat::ui
