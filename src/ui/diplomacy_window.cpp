#include "pat/ui/diplomacy_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "review_sheet.hpp"

namespace pat::ui {
namespace {
using Action = DiplomacyAction;
using loc::Arg;
constexpr std::size_t kPageSize = 3;
constexpr std::array<const char*, 4> kTabs{"alliance", "pledge", "claim", "marriage"};
constexpr std::array<Action, 3> kActions{Action::Alliance, Action::Pledge, Action::Claim};

struct DiplomacyRow {
    std::string slot;
    std::string top;
    std::string title;
    std::string detail;
    std::string score;
    std::string trust;
    bool negative = false;
    bool selected = false;
};
using Rows = std::vector<DiplomacyRow>;

DiplomacyRow& add_row(Rows& rows, std::size_t start, std::size_t step) {
    auto slot = rows.size();
    auto& row = rows.emplace_back();
    row.slot = std::to_string(slot);
    row.top = std::to_string(start + slot * step) + "dp";
    return row;
}
}  // namespace

struct DiplomacyWindow::Impl : detail::ReviewSheet {
    DiplomacySnapshot snapshot;
    Handler handler;
    Closed closed;
    std::optional<DiplomacyRequest> pending;
    std::optional<std::uint64_t> consumed;
    std::uint64_t serial = 0;
    Rows houses, offers, factors;
    std::vector<std::size_t> order;
    std::size_t offset = 0;
    std::size_t inbox_offset = 0;
    std::size_t selected_house = 0;
    std::size_t selected_offer = 0;
    bool by_name = true;
    int filter_mode = 0;
    int tab_index = 0;
    bool incoming = false;
    bool has_prev = false;
    bool has_next = false;
    bool show_back = false;
    bool show_confirm = false;
    bool tip_open = false;
    bool explainable = false;
    bool ordinary = false;
    bool focused_offer = false;
    bool is_counter = false;
    bool can_counter = false;
    bool blocked = false;
    bool accept_blocked = false;
    bool refuse_blocked = false;

    ~Impl() { unload(); }
    void bind(Rml::DataModelConstructor& ctor) {
        if (auto item = ctor.RegisterStruct<DiplomacyRow>()) {
            item.RegisterMember("slot", &DiplomacyRow::slot);
            item.RegisterMember("top", &DiplomacyRow::top);
            item.RegisterMember("title", &DiplomacyRow::title);
            item.RegisterMember("detail", &DiplomacyRow::detail);
            item.RegisterMember("score", &DiplomacyRow::score);
            item.RegisterMember("trust", &DiplomacyRow::trust);
            item.RegisterMember("negative", &DiplomacyRow::negative);
            item.RegisterMember("selected", &DiplomacyRow::selected);
        }
        ctor.RegisterArray<Rows>();
        ctor.Bind("houses", &houses);
        ctor.Bind("offers", &offers);
        ctor.Bind("factors", &factors);
        ctor.Bind("tab_index", &tab_index);
        ctor.Bind("filter_mode", &filter_mode);
        ctor.Bind("incoming", &incoming);
        ctor.Bind("has_prev", &has_prev);
        ctor.Bind("has_next", &has_next);
        ctor.Bind("show_back", &show_back);
        ctor.Bind("show_confirm", &show_confirm);
        ctor.Bind("tip_open", &tip_open);
        ctor.Bind("explainable", &explainable);
        ctor.Bind("ordinary", &ordinary);
        ctor.Bind("focused_offer", &focused_offer);
        ctor.Bind("is_counter", &is_counter);
        ctor.Bind("can_counter", &can_counter);
        ctor.Bind("blocked", &blocked);
        ctor.Bind("accept_blocked", &accept_blocked);
        ctor.Bind("refuse_blocked", &refuse_blocked);
    }

    std::string text(const std::string& key, std::initializer_list<Arg> args = {}) const {
        return loc->format("ui.treaty_ui." + key, args);
    }

    void display(const std::string& next,
                 const std::string& heading,
                 const std::string& subtitle,
                 const std::string& reason = {}) {
        fields["heading"] = next == "gift"
                                ? text(heading, {Arg("name", snapshot.houses[selected_house].name)})
                                : text(heading);
        if (focused_offer) {
            fields["heading"] =
                loc->format(next == "reply" ? "ui.marriage_inbox.reply" : "marriage.inbox.title");
        }
        fields["subtitle"] = subtitle;
        fields["message"] = reason;
        show_back = next == "terms" || next == "gift" || next == "inbox";
        show_confirm = next != "houses" && next != "inbox" && !(next == "terms" && tab_index == 3);
        fields["back_label"] =
            text(next == "gift" || (next == "terms" && tab_index != 3) ? "cancel" : "back");
        if (focused_offer)
            fields["back_label"] = loc->format("ui.marriage_inbox.close");
        blocked = show_back && (!handler || !reason.empty() || consumed == snapshot.revision);
        if (show_back && (show_confirm || next == "inbox") && reason.empty()) {
            if (consumed == snapshot.revision)
                fields["message"] = text("refresh");
            else if (!handler)
                fields["message"] = text("unavailable");
        }
        if (next != "houses" && next != "inbox")
            has_prev = has_next = false;
        present(next);
    }

    void directory() {
        const auto& list = snapshot.houses;
        order.clear();
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& h = list[i];
            if (h.id.empty())
                continue;
            if (filter_mode == 1 && h.relation != HouseRelation::Friendly)
                continue;
            if (filter_mode == 2 && h.relation != HouseRelation::Hostile)
                continue;
            order.push_back(i);
        }
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            const auto& left = list[a];
            const auto& right = list[b];
            if (!by_name && left.opinion != right.opinion)
                return left.opinion > right.opinion;
            const auto& l = left.sort_key.empty() ? left.name : left.sort_key;
            const auto& r = right.sort_key.empty() ? right.name : right.sort_key;
            return l == r ? left.id < right.id : l < r;
        });
        if (offset >= order.size())
            offset = 0;
        houses.clear();
        for (std::size_t i = offset; i < order.size() && houses.size() < kPageSize; ++i) {
            const auto& h = list[order[i]];
            auto& row = add_row(houses, 442, 130);
            row.title = h.name;
            row.detail = h.status;
            row.score = format_delta(*loc, h.opinion);
            row.negative = h.opinion < 0;
            row.trust = text("trust_score", {Arg("n", h.trust)});
        }
        incoming = !snapshot.inbox.empty();
        has_prev = offset > 0;
        has_next = offset + houses.size() < order.size();
        fields["inbox_label"] =
            text("inbox_count", {Arg("n", static_cast<std::int64_t>(snapshot.inbox.size()))});
        fields["sort_caption"] = text(by_name ? "by_name" : "by_opinion");
        fields["directory_note"] = text(order.empty() ? "empty" : "hint");
        display("houses", "directory", snapshot.subtitle);
    }

    void inbox() {
        offers.clear();
        for (std::size_t i = inbox_offset; i < snapshot.inbox.size() && offers.size() < kPageSize; ++i) {
            const auto& entry = snapshot.inbox[i];
            auto& row = add_row(offers, 331, 155);
            row.title = entry.name;
            row.detail = entry.summary;
            row.selected = i == selected_offer;
        }
        has_prev = inbox_offset > 0;
        has_next = inbox_offset + offers.size() < snapshot.inbox.size();
        const auto& o = snapshot.inbox[selected_offer];
        ordinary = o.kind == OfferKind::Alliance;
        is_counter = o.kind == OfferKind::Counter;
        can_counter = ordinary && !o.counter_label.empty();
        accept_blocked = !o.accept_disabled_reason.empty();
        refuse_blocked = !o.refuse_disabled_reason.empty();
        fields["offer_title"] = o.title;
        fields["offer_terms"] = o.terms;
        fields["deadline"] = o.deadline;
        fields["agree_label"] = text(ordinary || o.kind == OfferKind::Marriage ? "agree" : "agree_terms");
        fields["counter_label"] = o.counter_label;
        display("inbox",
                "inbox",
                snapshot.inbox_subtitle,
                o.id.empty() || o.house.empty() ? text("unavailable") : o.disabled_reason);
        if (!blocked && (accept_blocked || refuse_blocked)) {
            fields["message"] = accept_blocked ? o.accept_disabled_reason : o.refuse_disabled_reason;
            model.DirtyAllVariables();
        }
    }

    const TreatyPreview& preview() const {
        const auto& h = snapshot.houses[selected_house];
        if (tab_index == 1)
            return h.pledge;
        if (tab_index == 2)
            return h.claim;
        return h.alliance;
    }
    void terms() {
        const auto& h = snapshot.houses[selected_house];
        fields["marriage_terms"] = h.marriage_terms;
        if (tab_index == 3) {
            explainable = false;
            display("terms", "conditions", h.treaty_subtitle);
            return;
        }
        const auto& t = preview();
        explainable = t.explanation.has_value();
        fields["terms_title"] = text(kTabs[static_cast<std::size_t>(tab_index)]);
        fields["terms_text"] = t.terms;
        fields["forecast"] = t.forecast;
        fields["why_label"] = text("why", {Arg("score", t.visible_score)});
        fields["summary"] = t.summary;
        fields["proposal_note"] = snapshot.proposal_note;
        auto reason = t.disabled_reason;
        if (t.terms.empty() && reason.empty())
            reason = text("unavailable");
        fields["confirm"] = reason.empty() ? text("submit") : reason;
        display("terms", "conditions", h.treaty_subtitle, reason);
    }

    void gift_details(const GiftDetails& g, bool done) {
        fields["amount"] = g.amount;
        fields["treasury_caption"] = text(done ? "treasury_done" : "treasury");
        fields["treasury_text"] = g.treasury;
        fields["effect_text"] = g.effect;
        fields["cooldown_text"] = g.cooldown;
        fields["confirm"] = done ? text("delivered") : text("send_gift", {Arg("amount", g.amount)});
    }
    void gift() {
        const auto& h = snapshot.houses[selected_house];
        gift_details(h.gift, false);
        fields["gift_note"] = text("gift_note");
        display("gift",
                "gift_heading",
                text("gift_subtitle"),
                h.gift.amount.empty() ? text("unavailable") : h.gift_disabled_reason);
    }
    void explain(const DiplomacyBreakdown& b) {
        fields["tip_title"] = b.title;
        fields["tip_note"] = b.note;
        factors.clear();
        for (const auto& f : b.factors) {
            auto& row = add_row(factors, 0, 54);
            row.title = f.label;
            row.detail = f.value;
        }
        tip_open = true;
        model.DirtyAllVariables();
    }

    void submit(Action action) {
        if (!handler || blocked || busy || consumed == snapshot.revision)
            return;
        DiplomacyRequest req;
        req.serial = ++serial;
        req.revision = snapshot.revision;
        req.action = action;
        if (page == "inbox") {
            const auto& o = snapshot.inbox[selected_offer];
            req.house = o.house;
            req.offer = o.id;
        } else
            req.house = snapshot.houses[selected_house].id;
        pending = req;
        busy = true;
        fields["message"] = text("pending");
        model.DirtyAllVariables();
        handler(std::move(req));
    }
    void close_focused() {
        const bool completed = page == "reply";
        present("");
        if (auto notify = closed)
            notify(completed);
    }

    void act(const std::string& id) {
        if (page.empty())
            return;
        if (tip_open) {
            if (id == "dismiss" || id == "escape") {
                tip_open = false;
                model.DirtyAllVariables();
            }
            return;
        }
        if (busy) {
            if (!focused_offer && id == "escape")
                present("");
            return;
        }
        if (focused_offer && (id == "escape" || (page == "reply" && id == "confirm"))) {
            close_focused();
            return;
        }
        if (id == "escape") {
            if (show_back)
                directory();
            else
                present("");
            return;
        }
        if (page == "houses") {
            if (id == "inbox" && incoming) {
                inbox_offset = selected_offer = 0;
                inbox();
            } else if (id == "all" || id == "friendly" || id == "hostile" || id == "sort") {
                if (id == "sort")
                    by_name = !by_name;
                else
                    filter_mode = id == "all" ? 0 : (id == "friendly" ? 1 : 2);
                offset = 0;
                directory();
            } else if ((id == "prev" && has_prev) || (id == "next" && has_next)) {
                offset = id == "next" ? offset + kPageSize : offset - kPageSize;
                directory();
            } else {
                for (std::size_t i = 0; i < houses.size(); ++i) {
                    const auto& slot = houses[i].slot;
                    const auto index = order[offset + i];
                    if (id == "opinion" + slot) {
                        explain(snapshot.houses[index].breakdown);
                        return;
                    }
                    if (id == "gift" + slot || id == "treaty" + slot) {
                        selected_house = index;
                        tab_index = 0;
                        if (id == "gift" + slot)
                            gift();
                        else
                            terms();
                        return;
                    }
                }
            }
        } else if (page == "terms") {
            for (std::size_t i = 0; i < kTabs.size(); ++i) {
                if (id == kTabs[i]) {
                    tab_index = static_cast<int>(i);
                    terms();
                    return;
                }
            }
            if (id == "why" && explainable)
                explain(*preview().explanation);
            if (id == "confirm" && show_confirm)
                submit(kActions[static_cast<std::size_t>(tab_index)]);
        } else if (page == "gift") {
            if (id == "confirm")
                submit(Action::Gift);
        } else if (page == "inbox") {
            if ((id == "prev" && has_prev) || (id == "next" && has_next)) {
                inbox_offset = id == "next" ? inbox_offset + kPageSize : inbox_offset - kPageSize;
                selected_offer = inbox_offset;
                inbox();
                return;
            }
            for (std::size_t i = 0; i < offers.size(); ++i) {
                if (id == "offer" + offers[i].slot) {
                    selected_offer = inbox_offset + i;
                    inbox();
                    return;
                }
            }
            if (id == "agree" && !accept_blocked)
                submit(Action::Accept);
            else if (id == "refuse" && !refuse_blocked)
                submit(Action::Refuse);
            else if (id == "counter" && can_counter)
                submit(Action::Counter);
        } else if (id == "confirm")
            present("");
    }
};

DiplomacyWindow::DiplomacyWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
DiplomacyWindow::~DiplomacyWindow() = default;
core::Result<std::unique_ptr<DiplomacyWindow>> DiplomacyWindow::create(engine::UiContext& ui,
                                                                       const std::filesystem::path& document,
                                                                       const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<DiplomacyWindow>>;
    auto m = std::make_unique<Impl>();
    if (!m->load(ui,
                 document,
                 loc,
                 "diplomacy_window",
                 {"section",
                  "heading",
                  "subtitle",
                  "all_houses",
                  "friendly",
                  "hostile",
                  "sort_caption",
                  "inbox_label",
                  "house_caption",
                  "opinion_caption",
                  "trust_caption",
                  "actions_caption",
                  "gift",
                  "treaty",
                  "directory_note",
                  "alliance",
                  "pledge",
                  "claim",
                  "marriage",
                  "terms_title",
                  "terms_text",
                  "forecast_caption",
                  "forecast",
                  "why_label",
                  "summary",
                  "proposal_note",
                  "marriage_heading",
                  "marriage_body",
                  "terms_caption",
                  "marriage_terms",
                  "amount",
                  "treasury_caption",
                  "treasury_text",
                  "effect_caption",
                  "effect_text",
                  "cooldown_caption",
                  "cooldown_text",
                  "gift_note",
                  "offer_title",
                  "offer_terms",
                  "deadline_caption",
                  "deadline",
                  "agree_label",
                  "refuse",
                  "counter_label",
                  "no_counter",
                  "result_title",
                  "result_detail",
                  "waiting_caption",
                  "waiting_note",
                  "prev",
                  "next",
                  "back_label",
                  "confirm",
                  "message",
                  "tip_title",
                  "tip_note",
                  "dismiss"},
                 *m))
        return Result::err(core::Error{98, "cannot open the diplomacy window"});
    for (const char* key : {"section",
                            "all_houses",
                            "friendly",
                            "hostile",
                            "house_caption",
                            "opinion_caption",
                            "trust_caption",
                            "actions_caption",
                            "gift",
                            "treaty",
                            "alliance",
                            "pledge",
                            "claim",
                            "marriage",
                            "forecast_caption",
                            "marriage_heading",
                            "marriage_body",
                            "terms_caption",
                            "effect_caption",
                            "cooldown_caption",
                            "gift_note",
                            "deadline_caption",
                            "refuse",
                            "no_counter",
                            "waiting_caption",
                            "waiting_note",
                            "prev",
                            "next",
                            "dismiss"})
        m->fields[key] = m->text(key);
    return Result::ok(std::unique_ptr<DiplomacyWindow>(new DiplomacyWindow(std::move(m))));
}

void DiplomacyWindow::set_handler(Handler handler) {
    auto& m = *impl_;
    m.handler = std::move(handler);
    if (m.busy)
        return;
    if (m.page == "terms")
        m.terms();
    else if (m.page == "gift")
        m.gift();
    else if (m.page == "inbox")
        m.inbox();
}

void DiplomacyWindow::set_closed_handler(Closed closed) {
    impl_->closed = std::move(closed);
}

bool DiplomacyWindow::show_marriage_offer(const DiplomacySnapshot& snapshot, const std::string& message) {
    auto& m = *impl_;
    if (m.busy || snapshot.inbox.size() != 1 || snapshot.inbox.front().kind != OfferKind::Marriage)
        return false;
    m.snapshot = snapshot;
    m.focused_offer = true;
    m.fields["section"] = m.loc->format("ui.marriage_inbox.section");
    m.consumed.reset();
    m.tip_open = false;
    m.inbox_offset = m.selected_offer = 0;
    m.inbox();
    if (!message.empty()) {
        m.fields["message"] = message;
        m.model.DirtyAllVariables();
    }
    return true;
}

void DiplomacyWindow::show(const DiplomacySnapshot& snapshot) {
    auto& m = *impl_;
    if (!m.focused_offer && m.snapshot.revision == snapshot.revision && !m.page.empty())
        return;
    if (m.focused_offer || m.snapshot.revision != snapshot.revision) {
        m.pending.reset();
        m.busy = false;
        m.consumed.reset();
    }
    m.snapshot = snapshot;
    m.focused_offer = false;
    m.fields["section"] = m.text("section");
    m.tip_open = false;
    m.offset = 0;
    m.directory();
    if (m.busy) {
        m.fields["message"] = m.text("pending");
        m.model.DirtyAllVariables();
    }
}

void DiplomacyWindow::close() {
    auto& m = *impl_;
    if (m.focused_offer) {
        m.pending.reset();
        m.busy = false;
    }
    m.tip_open = false;
    m.present("");
}

bool DiplomacyWindow::accept(const DiplomacyRequest& request, const DiplomacyReceipt& receipt) {
    auto& m = *impl_;
    if (!m.pending || *m.pending != request)
        return false;
    m.pending.reset();
    m.busy = false;
    m.consumed = request.revision;
    if (m.page.empty())
        return true;
    m.fields["result_title"] = receipt.title;
    m.fields["result_detail"] = receipt.detail;
    if (request.action == Action::Gift) {
        m.gift_details(receipt.gift, true);
        m.fields["gift_note"] = receipt.detail;
        m.display("delivered", "gift_done", receipt.subtitle);
    } else if (!request.offer.empty()) {
        m.fields["confirm"] = m.focused_offer ? m.loc->format("ui.marriage_inbox.close")
                                              : m.text(m.ordinary ? "saved" : "decided");
        m.display("reply",
                  m.ordinary ? "reply_sent" : (request.action == Action::Accept ? "accepted" : "refused"),
                  receipt.subtitle);
    } else {
        m.fields["confirm"] = m.text("waiting");
        m.display("sent", "sent", receipt.subtitle);
    }
    return true;
}

bool DiplomacyWindow::reject(const DiplomacyRequest& request, const std::string& reason) {
    auto& m = *impl_;
    if (!m.pending || *m.pending != request)
        return false;
    m.pending.reset();
    m.busy = false;
    if (!m.page.empty()) {
        m.fields["message"] = reason.empty() ? m.text("failed") : reason;
        m.model.DirtyAllVariables();
    }
    return true;
}

Rml::ElementDocument* DiplomacyWindow::document() const {
    return impl_->document();
}
}  // namespace pat::ui
