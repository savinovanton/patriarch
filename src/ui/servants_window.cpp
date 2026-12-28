#include "pat/ui/servants_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "art_paths.hpp"
#include "review_row.hpp"
#include "review_sheet.hpp"

namespace pat::ui {
namespace {
using loc::Arg;

struct StaffRow {
    std::string key, title, name, terms, wage, note;
    bool selected = false;
    bool risk = false;
};
using Rows = std::vector<StaffRow>;

constexpr const char* kLabels[] = {"staffed",
                                   "month",
                                   "choose",
                                   "upkeep",
                                   "fee",
                                   "funds",
                                   "after",
                                   "effect",
                                   "end_now",
                                   "end_after",
                                   "end_effect",
                                   "unavailable"};
}  // namespace

struct ServantsWindow::Impl {
    detail::ReviewSheet sheet;
    ServantsView staff;
    HireView offer;
    FireView release;
    std::uint8_t role_id = 0;
    Rows roles, candidates;
    bool available = false, can_choose = false, can_fire = false, can_submit = false;
    bool occupied = false, risk = false, shortage = false;
    std::function<void()> leave, court;
    HireQuote preview_hire;
    FireQuote preview_fire;
    Hire hire;
    Fire fire;

    ~Impl() { sheet.unload(); }

    std::string tr(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.staff." + std::string(key), args);
    }
    std::string cash(std::int64_t amount) const {
        return format_hundredths(*sheet.loc, amount, HundredthsStyle::Roubles);
    }
    std::string monthly(std::int64_t wage) const { return tr("per_month", {Arg("wage", cash(wage))}); }
    std::string role_object(const ServantRoleView& role) const {
        return role.name_key.empty() ? role.name : sheet.loc->format(role.name_key + ".object");
    }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto row = ctor.RegisterStruct<StaffRow>()) {
            row.RegisterMember("key", &StaffRow::key);
            row.RegisterMember("title", &StaffRow::title);
            row.RegisterMember("name", &StaffRow::name);
            row.RegisterMember("terms", &StaffRow::terms);
            row.RegisterMember("wage", &StaffRow::wage);
            row.RegisterMember("note", &StaffRow::note);
            row.RegisterMember("selected", &StaffRow::selected);
            row.RegisterMember("risk", &StaffRow::risk);
        }
        ctor.RegisterArray<Rows>();
        ctor.Bind("roles", &roles);
        ctor.Bind("candidates", &candidates);
        ctor.Bind("available", &available);
        ctor.Bind("occupied", &occupied);
        ctor.Bind("can_choose", &can_choose);
        ctor.Bind("can_fire", &can_fire);
        ctor.Bind("can_submit", &can_submit);
        ctor.Bind("risk", &risk);
        ctor.Bind("shortage", &shortage);
        for (const auto* key : kLabels) {
            auto& field = sheet.fields[key];
            field = tr(key);
            ctor.Bind(key, &field);
        }
    }

    const ServantRoleView* selected() const {
        if (!staff.available)
            return nullptr;
        const auto it = std::ranges::find(staff.roles, role_id, &ServantRoleView::role);
        return it == staff.roles.end() ? nullptr : &*it;
    }

    const ServantRoleView* vacancy() const {
        if (const auto* role = selected(); role && !role->servant)
            return role;
        const auto it = std::ranges::find_if(staff.roles, [](const auto& r) { return !r.servant; });
        return it != staff.roles.end() && staff.available ? &*it : nullptr;
    }

    void roster(std::string message = {}) {
        offer = {};
        release = {};
        candidates.clear();
        roles.clear();
        auto& f = sheet.fields;
        available = staff.available && !staff.roles.empty();
        if (available && !selected())
            role_id = staff.roles.front().role;
        const auto* role = selected();
        const auto* open = vacancy();
        f["section"] = tr("section");
        f["heading"] = tr("heading");
        f["subtitle"] = tr("subtitle");
        f["initials"] = house_initial(staff.dynasty_name);
        f["back"] = tr("court");
        f["status"] = std::move(message);
        f["summary"] = tr(staff.filled ? "summary" : "empty");
        f["count"] =
            tr("count",
               {Arg("count", static_cast<int>(staff.filled)), Arg("total", static_cast<int>(staff.total))});
        f["total"] = cash(staff.monthly_wage_kop);
        f["hint"] = tr("hint");
        occupied = role && role->servant.has_value();
        risk = occupied && role->servant->loyalty_band == ServantLoyaltyBand::Unreliable;
        f["notice"] = tr(risk ? "risk" : "tone");
        f["note"] = staff.loyalty_note;
        f["fire"] = occupied ? tr("end", {Arg("role", role_object(*role))}) : "";
        can_choose = open && bool(preview_hire);
        can_fire = occupied && role->can_fire && bool(preview_fire);
        if (occupied) {
            const auto& person = *role->servant;
            if (!person.loyalty_breakdown.value.empty() && !person.loyalty_if_late.value.empty())
                f["hint"] = tr(
                    "loyalty_change",
                    {Arg("paid", person.loyalty_breakdown.value), Arg("late", person.loyalty_if_late.value)});
        }
        for (const auto& slot : staff.roles) {
            StaffRow row;
            row.key = std::to_string(roles.size());
            row.selected = slot.role == role_id;
            row.title = slot.name;
            row.name = slot.servant ? slot.servant->name : tr("free");
            if (slot.servant) {
                const auto& person = *slot.servant;
                row.terms = tr("terms",
                               {Arg("skill", int(person.skill)),
                                Arg("loyalty", int(person.loyalty)),
                                Arg("wage", cash(person.wage_kop))});
                row.risk = person.loyalty_band == ServantLoyaltyBand::Unreliable;
                if (row.risk)
                    row.note = tr("risk");
                if (person.arrears) {
                    if (!row.note.empty())
                        row.note += " · ";
                    row.note += tr("arrears", {Arg("months", int(person.arrears))});
                }
            } else {
                row.terms = tr("empty_slot");
            }
            roles.push_back(std::move(row));
        }
        sheet.present("roster");
    }

    void show_hire(const ServantRoleView& role, HireView next) {
        if (role.servant || !next.available || next.dynasty != staff.dynasty || next.role != role.role ||
            !next.choice()) {
            roster(next.refusal.empty() ? tr("no_candidates") : next.refusal);
            return;
        }
        role_id = role.role;
        offer = std::move(next);
        auto& f = sheet.fields;
        f["heading"] = tr("hiring");
        f["subtitle"] = tr("hire_subtitle");
        f["back"] = tr("roster");
        f["section"] = tr("section");
        f["person"] = offer.choice()->name;
        f["assignment"] = tr("appointment", {Arg("role", role.name)});
        f["salary"] = monthly(offer.wage_kop);
        f["price"] = cash(offer.fee_kop);
        f["treasury"] = cash(offer.treasury_kop);
        shortage = offer.shortage.tone == TipTone::Warning;
        f["remainder"] = shortage ? tr("insufficient") : cash(offer.remaining_kop);
        f["impact"] = offer.effect;
        f["confirm"] = shortage ? tr("no_money") : tr("hire", {Arg("role", role_object(role))});
        f["status"] = offer.refusal;
        if (shortage && !offer.shortage.lines.empty())
            f["status"] = tr(
                "reason", {Arg("detail", offer.shortage.lines.front()), Arg("reason", offer.shortage.label)});
        can_submit = offer.can_hire && bool(hire);
        candidates.clear();
        for (const auto& candidate : offer.candidates) {
            StaffRow row;
            row.key = std::to_string(candidates.size());
            row.name = candidate.name;
            row.terms =
                tr("rates", {Arg("skill", int(candidate.skill)), Arg("loyalty", int(candidate.loyalty))});
            row.wage = monthly(candidate.wage_kop);
            row.note = candidate.denials.empty() ? tr("suitable", {Arg("role", role.name)})
                                                 : candidate.denials.front().text;
            row.selected = offer.selected == candidate.index;
            row.risk = !candidate.can_hire;
            candidates.push_back(std::move(row));
        }
        sheet.present("hire");
    }

    void show_release(const ServantRoleView& role, FireView next) {
        if (!role.servant || !next.available || next.dynasty != staff.dynasty || next.role != role.role ||
            !next.servant || next.servant->id != role.servant->id) {
            roster(next.refusal.empty() ? tr("changed") : next.refusal);
            return;
        }
        release = std::move(next);
        const auto label = role_object(role);
        auto& f = sheet.fields;
        f["section"] = tr("end_section");
        f["heading"] = tr("end_heading", {Arg("role", label)});
        f["subtitle"] = tr("end_subtitle", {Arg("name", release.servant->name)});
        f["back"] = tr("keep");
        f["confirm"] = tr("end", {Arg("role", label)});
        f["vacate"] = tr("vacate", {Arg("role", label)});
        f["before"] = monthly(release.wage_now_kop);
        f["remaining"] = monthly(release.wage_after_kop);
        f["loss"] = release.consequence;
        f["status"] = release.refusal;
        can_submit = release.can_fire && bool(fire);
        sheet.present("fire");
    }

    // Refreshing a paused snapshot must not silently change a selection
    // under the confirm button. A changed offer needs a fresh review.
    void update(const ServantsView& view) {
        staff = view;
        if (sheet.page.empty() || sheet.busy)
            return;
        const auto* role = selected();
        if (sheet.page == "hire" && role && !role->servant && preview_hire) {
            auto next = preview_hire(role_id, offer.selected);
            if (offer.same_offer(next)) {
                show_hire(*role, std::move(next));
                return;
            }
        }
        if (sheet.page == "fire" && role && role->servant && preview_fire) {
            auto next = preview_fire(role->servant->id);
            if (release.same_terms(next)) {
                show_release(*role, std::move(next));
                return;
            }
        }
        roster(sheet.page == "roster" ? "" : tr("changed"));
    }

    void confirm() {
        if (!can_submit)
            return;
        const bool sent = sheet.page == "hire" ? hire && hire(offer) : fire && fire(release);
        if (!sent) {
            roster(tr("changed"));
            return;
        }
        sheet.busy = true;
        sheet.fields["status"] = tr("pending");
        sheet.model.DirtyAllVariables();
    }

    void act(std::string_view action) {
        if (sheet.busy || sheet.page.empty())
            return;
        if (action == "close" || (action == "escape" && sheet.page == "roster")) {
            if (leave)
                leave();
            else
                sheet.present("");
            return;
        }
        if (action == "back" || action == "escape") {
            if (sheet.page != "roster")
                roster();
            else if (court)
                court();
            return;
        }
        if (!available)
            return;
        if (sheet.page == "roster") {
            if (const auto row = detail::parse_row(action, "role:", staff.roles.size())) {
                role_id = staff.roles[*row].role;
                roster();
            } else if (action == "choose" && can_choose) {
                if (const auto* open = vacancy())
                    show_hire(*open, preview_hire(open->role, 0));
            } else if (action == "fire" && can_fire) {
                if (const auto* role = selected(); role && role->servant)
                    show_release(*role, preview_fire(role->servant->id));
            }
        } else if (action == "confirm") {
            confirm();
        } else if (sheet.page == "hire" && preview_hire) {
            if (const auto row = detail::parse_row(action, "candidate:", offer.candidates.size())) {
                if (const auto* role = selected())
                    show_hire(*role, preview_hire(role_id, offer.candidates[*row].index));
            }
        }
    }
};

ServantsWindow::ServantsWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ServantsWindow::~ServantsWindow() = default;

core::Result<std::unique_ptr<ServantsWindow>> ServantsWindow::create(engine::UiContext& ui,
                                                                     const std::filesystem::path& path,
                                                                     const std::filesystem::path& icons,
                                                                     const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<ServantsWindow>>;
    auto impl = std::make_unique<Impl>();
    if (!impl->sheet.load(ui,
                          path,
                          loc,
                          "servants",
                          {"art",    "decor",     "section",   "heading", "subtitle",    "initials",
                           "back",   "status",    "summary",   "count",   "total",       "hint",
                           "notice", "note",      "fire",      "person",  "assignment",  "salary",
                           "price",  "treasury",  "remainder", "impact",  "confirm",     "vacate",
                           "before", "remaining", "loss",      "close",   "close_symbol"},
                          *impl))
        return Result::err({109, "cannot load servants window"});
    auto& fields = impl->sheet.fields;
    fields["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    fields["close"] = loc.format("ui.court_window.close");
    fields["close_symbol"] = loc.format("ui.court_window.close_symbol");
    return Result::ok(std::unique_ptr<ServantsWindow>(new ServantsWindow(std::move(impl))));
}

void ServantsWindow::update(const ServantsView& view) {
    impl_->update(view);
}
void ServantsWindow::action_finished(bool accepted) {
    if (!impl_->sheet.busy)
        return;
    impl_->sheet.busy = false;
    const bool hiring = impl_->sheet.page == "hire";
    impl_->roster(impl_->tr(accepted ? (hiring ? "hired" : "dismissed") : "refused"));
}
void ServantsWindow::show(bool show_window) {
    if (!show_window) {
        impl_->sheet.busy = false;
        impl_->role_id = 0;
        impl_->offer = {};
        impl_->release = {};
        impl_->sheet.present("");
    } else if (!visible()) {
        impl_->roster();
    }
}
bool ServantsWindow::visible() const {
    return !impl_->sheet.page.empty();
}
Rml::ElementDocument* ServantsWindow::document() const {
    return impl_->sheet.document();
}
void ServantsWindow::set_close_handler(std::function<void()> handler) {
    impl_->leave = std::move(handler);
}
void ServantsWindow::set_court_handler(std::function<void()> handler) {
    impl_->court = std::move(handler);
}
void ServantsWindow::set_hire_handlers(HireQuote quote, Hire submit) {
    impl_->preview_hire = std::move(quote);
    impl_->hire = std::move(submit);
}
void ServantsWindow::set_fire_handlers(FireQuote quote, Fire submit) {
    impl_->preview_fire = std::move(quote);
    impl_->fire = std::move(submit);
}
}  // namespace pat::ui
