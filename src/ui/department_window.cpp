#include "pat/ui/department_window.hpp"

#include "pat/ui/text.hpp"
#include "pat/ui/tooltip_state.hpp"

#include <RmlUi/Core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <utility>

namespace pat::ui {
namespace {
using loc::Arg;
constexpr const char* kModel = "department_window";

}  // namespace

struct DepartmentWindow::Impl {
    Rml::Context* context = nullptr;
    const loc::Localizer* loc = nullptr;
    Rml::DataModelHandle model;
    Handler handler;
    std::string seat;
    std::uint64_t revision = 0;
    std::uint64_t serial = 0;
    std::optional<DepartmentRequest> pending;
    std::array<std::optional<DepartmentAction>, 2> actions{};
    std::array<std::string, 2> order_details{};
    bool opened = false;
    bool lost = false;
    bool show_tip = false;
    bool educator = false;
    bool governor = false;
    bool hostile = false;
    bool first_off = true;
    bool second_off = true;
    int percent = 0;
    std::string tip_x = "0px", tip_y = "0px";
    std::string brand, date, section, title, category, subject, holder;
    std::string education, score, opinion, control, control_value, unrest, unrest_value;
    std::string corruption, corruption_value, read_only, course, effects, orders, first, second, vacancy;
    std::string loss_title, inertia, rollback;
    std::string pressure_title, band, offices, offices_value, noise, noise_value, recent, recent_value;
    std::string favor, favor_value, suspicion, suspicion_value, envy, envy_value;

    std::string text(const std::string& key, std::initializer_list<Arg> args = {}) const {
        return loc->format("ui.department." + key, args);
    }

    void sync() {
        const bool busy = !handler || pending.has_value();
        first_off = busy || !actions[0];
        second_off = busy || !actions[1];
        model.DirtyAllVariables();
    }

    void present() {
        sync();
        auto* doc = context->GetDocument(kModel);
        if (opened) {
            if (!doc->IsModal() || !doc->IsVisible()) {
                doc->Show(Rml::ModalFlag::Modal, Rml::FocusFlag::Document);
            }
        } else if (lost || show_tip) {
            doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        } else {
            doc->Hide();
        }
    }

    void dismiss() {
        opened = false;
        show_tip = false;
        seat.clear();
        pending.reset();
        actions = {};
        present();
    }

    void choose(int index) {
        if (!opened || !handler || pending || (index != 0 && index != 1)) {
            return;
        }
        const auto action = actions[static_cast<std::size_t>(index)];
        if (!action) {
            return;
        }
        pending = DepartmentRequest{seat, revision, *action, ++serial};
        sync();
        // Pass a copy. The host can replace the snapshot or finish synchronously.
        handler(*pending);
    }

    std::string denied(const std::string& name, const std::string& reason) const {
        return text("denied",
                    {Arg("order", name), Arg("reason", reason.empty() ? text("unavailable") : reason)});
    }

    std::string amounts(const DepartmentOrderAmounts& values) const {
        std::string result;
        const auto append = [&](const std::string& part) {
            if (!result.empty()) {
                result += " · ";
            }
            result += part;
        };
        if (values.money_kop > 0) {
            append(format_hundredths(*loc, values.money_kop, HundredthsStyle::Roubles));
        }
        if (values.influence_x100 > 0) {
            append(text("cost.influence", {Arg("n", format_hundredths(*loc, values.influence_x100))}));
        }
        if (values.favor_x100 > 0) {
            append(text("cost.favor", {Arg("n", format_hundredths(*loc, values.favor_x100))}));
        }
        return result;
    }

    std::string
    order(std::size_t index, DepartmentAction action, const std::string& key, const DepartmentOrder& detail) {
        const auto name = text(key);
        const auto missing = detail.shortfall ? amounts(*detail.shortfall) : std::string{};
        const bool available = detail.available && detail.denial.empty() && missing.empty();
        if (available) {
            actions[index] = action;
        }
        auto& note = order_details[index];
        if (!missing.empty()) {
            note = text("cost.shortfall", {Arg("amounts", missing)});
        }
        if (detail.cost) {
            if (!detail.denial.empty()) {
                note = note.empty() ? detail.denial : detail.denial + " · " + note;
            } else if (!available && note.empty()) {
                note = text("unavailable");
            }
            auto price = amounts(*detail.cost);
            if (price.empty()) {
                price = text("cost.free");
            }
            return detail.days > 0
                       ? text("terms", {Arg("order", name), Arg("price", price), Arg("n", detail.days)})
                       : text("priced", {Arg("order", name), Arg("price", price)});
        }
        if (!available) {
            return denied(name, detail.denial);
        }
        return text("terms",
                    {Arg("order", name),
                     Arg("price", loc->format("ui.fmt.rouble", {Arg("n", detail.rubles)})),
                     Arg("n", detail.days)});
    }

    void fill(const EducatorView& view) {
        title = text("educator");
        category = text("heir");
        subject = view.heir;
        percent = std::clamp(view.education, 0, 100);
        score = text("score", {Arg("n", percent)});
        opinion = text("opinion", {Arg("delta", format_delta(*loc, view.opinion))});
        orders = text("orders");
        first = order(0, DepartmentAction::Lessons, "lessons", view.lessons);
        second = order(1, DepartmentAction::Ties, "ties", view.ties);
    }

    void fill(const GovernorView& view) {
        title = text("governor");
        category = text("province");
        subject = view.province;
        control_value = text("score", {Arg("n", view.control)});
        unrest_value = text("score", {Arg("n", view.unrest)});
        corruption_value = text("percent", {Arg("n", view.corruption_percent)});
        orders = text("local_orders");
        first = order(0, DepartmentAction::Audit, "audit", view.audit);
        second = order(1, DepartmentAction::Pacify, "pacify", view.pacify);
    }

    void fill(const HostileSuccessorView& view) {
        title = text("hostile");
        category = text("foreign");
        subject = view.office;
        read_only = text("read_only", {Arg("house", view.house)});
        orders = text("response");
        first = text("occupied");
        second = loc->format("ui.court.gift.title");
        if (view.gift_available && view.gift_denial.empty()) {
            actions[1] = DepartmentAction::Gift;
        } else {
            second = denied(second, view.gift_denial);
        }
    }
};

DepartmentWindow::DepartmentWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

DepartmentWindow::~DepartmentWindow() {
    if (auto* doc = document()) {
        doc->Close();
        impl_->context->Update();
    }
    impl_->context->RemoveDataModel(kModel);
}

core::Result<std::unique_ptr<DepartmentWindow>> DepartmentWindow::create(
    engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<DepartmentWindow>>;
    auto impl = std::make_unique<Impl>();
    Impl* m = impl.get();
    m->context = ui.context();
    m->loc = &loc;
    auto ctor = m->context->CreateDataModel(kModel);
    if (!ctor) {
        return Result::err(core::Error{96, "cannot create the department data model"});
    }
    m->brand = loc.format("ui.menu.brand");
    m->section = m->text("section");
    m->education = m->text("education");
    m->control = m->text("control");
    m->unrest = m->text("unrest");
    m->corruption = m->text("corruption");
    m->vacancy = m->text("vacancy");
    m->loss_title = m->text("lost");
    m->pressure_title = m->text("pressure");
    m->offices = m->text("offices");
    m->noise = m->text("noise");
    m->recent = m->text("recent");
    m->favor = m->text("favor");
    m->suspicion = m->text("suspicion");
    m->envy = m->text("envy");
    ctor.Bind("opened", &m->opened);
    ctor.Bind("lost", &m->lost);
    ctor.Bind("show_tip", &m->show_tip);
    ctor.Bind("educator", &m->educator);
    ctor.Bind("governor", &m->governor);
    ctor.Bind("hostile", &m->hostile);
    ctor.Bind("first_off", &m->first_off);
    ctor.Bind("second_off", &m->second_off);
    ctor.Bind("percent", &m->percent);
    ctor.Bind("tip_x", &m->tip_x);
    ctor.Bind("tip_y", &m->tip_y);
    ctor.Bind("brand", &m->brand);
    ctor.Bind("date", &m->date);
    ctor.Bind("section", &m->section);
    ctor.Bind("title", &m->title);
    ctor.Bind("category", &m->category);
    ctor.Bind("subject", &m->subject);
    ctor.Bind("holder", &m->holder);
    ctor.Bind("education", &m->education);
    ctor.Bind("score", &m->score);
    ctor.Bind("opinion", &m->opinion);
    ctor.Bind("control", &m->control);
    ctor.Bind("control_value", &m->control_value);
    ctor.Bind("unrest", &m->unrest);
    ctor.Bind("unrest_value", &m->unrest_value);
    ctor.Bind("corruption", &m->corruption);
    ctor.Bind("corruption_value", &m->corruption_value);
    ctor.Bind("read_only", &m->read_only);
    ctor.Bind("course", &m->course);
    ctor.Bind("effects", &m->effects);
    ctor.Bind("orders", &m->orders);
    ctor.Bind("first", &m->first);
    ctor.Bind("vacancy", &m->vacancy);
    ctor.Bind("second", &m->second);
    ctor.Bind("first_detail", &m->order_details[0]);
    ctor.Bind("second_detail", &m->order_details[1]);
    ctor.Bind("loss_title", &m->loss_title);
    ctor.Bind("inertia", &m->inertia);
    ctor.Bind("rollback", &m->rollback);
    ctor.Bind("pressure_title", &m->pressure_title);
    ctor.Bind("band", &m->band);
    ctor.Bind("offices", &m->offices);
    ctor.Bind("offices_value", &m->offices_value);
    ctor.Bind("noise", &m->noise);
    ctor.Bind("noise_value", &m->noise_value);
    ctor.Bind("recent", &m->recent);
    ctor.Bind("recent_value", &m->recent_value);
    ctor.Bind("favor", &m->favor);
    ctor.Bind("favor_value", &m->favor_value);
    ctor.Bind("suspicion", &m->suspicion);
    ctor.Bind("suspicion_value", &m->suspicion_value);
    ctor.Bind("envy", &m->envy);
    ctor.Bind("envy_value", &m->envy_value);
    m->model = ctor.GetModelHandle();
    ctor.BindEventCallback("choose", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->choose(args.front().Get<int>());
        }
    });
    ctor.BindEventCallback("key", [m](Rml::DataModelHandle, Rml::Event& ev, const Rml::VariantList&) {
        if (m->opened && ev.GetParameter<int>("key_identifier", 0) == Rml::Input::KI_ESCAPE) {
            ev.StopPropagation();
            m->dismiss();
        }
    });
    auto* loaded = ui.load_document(document);
    if (!loaded || loaded->GetId() != kModel) {
        if (loaded) {
            loaded->Close();
            ui.context()->Update();
        }
        ui.context()->RemoveDataModel(kModel);
        return Result::err(core::Error{97, "cannot load the department window document"});
    }
    loaded->Hide();
    return Result::ok(std::unique_ptr<DepartmentWindow>(new DepartmentWindow(std::move(impl))));
}

void DepartmentWindow::set_handler(Handler handler) {
    impl_->handler = std::move(handler);
    impl_->sync();
}

void DepartmentWindow::show(const DepartmentSnapshot& snapshot) {
    auto& m = *impl_;
    if (snapshot.seat.empty()) {
        m.dismiss();
        return;
    }
    if (m.seat != snapshot.seat || m.revision != snapshot.revision) {
        m.pending.reset();
    }
    m.seat = snapshot.seat;
    m.revision = snapshot.revision;
    m.date = snapshot.date;
    m.effects = snapshot.effects;
    m.educator = std::holds_alternative<EducatorView>(snapshot.detail);
    m.governor = std::holds_alternative<GovernorView>(snapshot.detail);
    m.hostile = std::holds_alternative<HostileSuccessorView>(snapshot.detail);
    m.holder = m.text(m.educator ? "tutor" : "holder", {Arg("name", snapshot.holder)});
    m.course = m.text(m.hostile ? "action" : "course", {Arg("name", snapshot.course)});
    m.actions = {};
    m.order_details = {};
    std::visit([&m](const auto& view) { m.fill(view); }, snapshot.detail);
    m.opened = true;
    m.present();
}

bool DepartmentWindow::finish(const DepartmentRequest& request) {
    if (!impl_->pending || *impl_->pending != request) {
        return false;
    }
    impl_->pending.reset();
    impl_->sync();
    return true;
}

void DepartmentWindow::close() {
    impl_->dismiss();
}

void DepartmentWindow::show_pressure(const DepartmentPressure& pressure, float cursor_x, float cursor_y) {
    auto& m = *impl_;
    m.band = m.text("band", {Arg("n", pressure.value), Arg("band", pressure.band)});
    m.offices_value = format_delta(*m.loc, pressure.offices);
    m.noise_value = format_delta(*m.loc, pressure.noise);
    m.recent_value = format_delta(*m.loc, pressure.orders);
    m.favor_value = format_delta(*m.loc, pressure.favor);
    m.suspicion_value = m.text("monthly", {Arg("rate", pressure.suspicion)});
    m.envy_value = m.text("up_to", {Arg("rate", pressure.envy)});
    const auto dims = m.context->GetDimensions();
    const float scale = m.context->GetDensityIndependentPixelRatio();
    PlaceRequest request;
    request.viewport = {static_cast<float>(dims.x), static_cast<float>(dims.y)};
    request.size = {540.0f * scale, 392.0f * scale};
    request.cursor_x = cursor_x;
    request.cursor_y = cursor_y;
    request.margin *= scale;
    request.gap *= scale;
    const RectF rect = place_tooltip(request);
    m.tip_x = std::to_string(std::lround(rect.x)) + "px";
    m.tip_y = std::to_string(std::lround(rect.y)) + "px";
    m.show_tip = true;
    m.present();
}

void DepartmentWindow::hide_pressure() {
    impl_->show_tip = false;
    impl_->present();
}

void DepartmentWindow::show_loss(const std::string& seat, const std::string& office, int months_left) {
    auto& m = *impl_;
    m.inertia = months_left > 0 ? m.text("inertia", {Arg("office", office), Arg("n", months_left)}) : office;
    m.rollback = m.text(months_left > 0 ? "rollback" : "rolling_back");
    m.lost = true;
    if (m.opened && m.seat == seat) {
        m.dismiss();
    } else {
        m.present();
    }
}

void DepartmentWindow::hide_loss() {
    impl_->lost = false;
    impl_->present();
}

Rml::ElementDocument* DepartmentWindow::document() const {
    return impl_->context->GetDocument(kModel);
}
}  // namespace pat::ui
