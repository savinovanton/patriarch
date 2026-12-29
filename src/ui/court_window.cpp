#include "pat/ui/court_window.hpp"

#include "pat/ui/text.hpp"

#include <algorithm>
#include <initializer_list>
#include <limits>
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
constexpr std::size_t kCards = 3;

struct Record {
    std::string key, name, note, value, detail, portrait, badge, tip;
    bool selected = false;
    bool denied = false;
    bool mine = false;
};
using Rows = std::vector<Record>;

struct Seat {
    std::uint8_t office = 0;
    std::uint32_t vacancy = 0;
    FamilyId holder{};
    bool submitted = false;
    bool operator==(const Seat&) const = default;
};

using detail::parse_row;

constexpr const char* kCaptions[] = {"close",
                                     "close_symbol",
                                     "office_label",
                                     "holder_label",
                                     "favor_label",
                                     "favourite_label",
                                     "parties_label",
                                     "party_hint",
                                     "history",
                                     "requirements_label",
                                     "selected_label",
                                     "denied_label",
                                     "eligible_label",
                                     "none_eligible",
                                     "back",
                                     "previous",
                                     "next",
                                     "servants",
                                     "realm",
                                     "throne",
                                     "gift",
                                     "plots",
                                     "influence_label",
                                     "change",
                                     "unavailable",
                                     "weight_label",
                                     "compare_label",
                                     "ranking_label",
                                     "rivals_label",
                                     "offer_label",
                                     "treasury_label",
                                     "party_label",
                                     "send",
                                     "cancel",
                                     "less",
                                     "more",
                                     "my_requests",
                                     "past_decisions",
                                     "no_pending",
                                     "no_outcomes",
                                     "recall",
                                     "recall_confirm",
                                     "recall_warning",
                                     "pending_label",
                                     "offer_warning",
                                     "return_candidates",
                                     "awaiting",
                                     "spending_label",
                                     "accept_loss"};

}  // namespace

struct CourtWindow::Impl {
    detail::ReviewSheet sheet;
    std::unique_ptr<CourtDialogs> dialogs;
    CourtView view;
    std::optional<OfficeView> details;
    std::vector<Seat> seats;
    Seat seat;
    CourtSelection draft;
    CourtRequest pending;
    std::uint32_t recall_id = 0;
    std::size_t first = 0;
    std::string status;
    Rows offices, parties, candidates, terms, rivals, gaps, petitions, results;
    std::vector<std::pair<std::string, Explanation>> outcome_tips;
    bool available = false, can_open = false, can_influence = false, has_candidates = false,
         several_pages = false;
    bool can_review = false, can_submit = false, can_party = false, party_selected = false;
    bool can_gift = false, can_servants = false, can_realm = false, can_throne = false, can_plots = false;
    bool can_less = false, can_more = false, has_requests = false, has_outcomes = false, can_recall = false;
    bool has_rivals = false, has_gaps = false;
    std::function<void()> leave, realm, throne, plots, servants;
    Quote quote;
    GiftQuote gift_quote;
    Submit submit;

    ~Impl() {
        dialogs.reset();
        sheet.unload();
    }

    std::string tr(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return sheet.loc->format("ui.court_window." + std::string(key), args);
    }
    std::string cash(std::int64_t amount) const {
        return format_hundredths(*sheet.loc, amount, HundredthsStyle::Roubles);
    }
    std::string join(const std::string& a, const std::string& b) const {
        if (a.empty() || b.empty())
            return a.empty() ? b : a;
        return tr("join", {Arg("first", a), Arg("second", b)});
    }

    void bind(Rml::DataModelConstructor& ctor) {
        if (auto r = ctor.RegisterStruct<Record>()) {
            r.RegisterMember("key", &Record::key);
            r.RegisterMember("name", &Record::name);
            r.RegisterMember("note", &Record::note);
            r.RegisterMember("value", &Record::value);
            r.RegisterMember("detail", &Record::detail);
            r.RegisterMember("portrait", &Record::portrait);
            r.RegisterMember("badge", &Record::badge);
            r.RegisterMember("tip", &Record::tip);
            r.RegisterMember("selected", &Record::selected);
            r.RegisterMember("denied", &Record::denied);
            r.RegisterMember("mine", &Record::mine);
        }
        ctor.RegisterArray<Rows>();
        for (const auto* name : kCaptions) {
            auto& field = sheet.fields[name];
            field = tr(name);
            ctor.Bind(name, &field);
        }
        ctor.Bind("offices", &offices);
        ctor.Bind("parties", &parties);
        ctor.Bind("candidates", &candidates);
        ctor.Bind("terms", &terms);
        ctor.Bind("rivals", &rivals);
        ctor.Bind("gaps", &gaps);
        ctor.Bind("petitions", &petitions);
        ctor.Bind("results", &results);
        ctor.Bind("status", &status);
        ctor.Bind("available", &available);
        ctor.Bind("can_open", &can_open);
        ctor.Bind("can_influence", &can_influence);
        ctor.Bind("has_candidates", &has_candidates);
        ctor.Bind("several_pages", &several_pages);
        ctor.Bind("can_review", &can_review);
        ctor.Bind("can_submit", &can_submit);
        ctor.Bind("can_party", &can_party);
        ctor.Bind("party_selected", &party_selected);
        ctor.Bind("can_gift", &can_gift);
        ctor.Bind("can_servants", &can_servants);
        ctor.Bind("can_realm", &can_realm);
        ctor.Bind("can_throne", &can_throne);
        ctor.Bind("can_plots", &can_plots);
        ctor.Bind("can_less", &can_less);
        ctor.Bind("can_more", &can_more);
        ctor.Bind("has_requests", &has_requests);
        ctor.Bind("has_outcomes", &has_outcomes);
        ctor.Bind("can_recall", &can_recall);
        ctor.Bind("has_rivals", &has_rivals);
        ctor.Bind("has_gaps", &has_gaps);
    }

    const OfficeRowView* office() const {
        auto row = std::ranges::find(view.offices, seat.office, &OfficeRowView::type);
        return row == view.offices.end() ? nullptr : &*row;
    }

    const VacancyView* vacancy() const {
        const auto* row = office();
        if (!row || !seat.vacancy)
            return nullptr;
        auto found = std::ranges::find(row->vacancies, seat.vacancy, &VacancyView::id);
        return found == row->vacancies.end() ? nullptr : &*found;
    }

    const CourtCandidateView* chosen() const {
        if (!details || !draft.candidate.valid())
            return nullptr;
        const auto& rows = details->candidates.rows;
        auto found = std::ranges::find_if(
            rows, [&](const auto& item) { return item.character.id == draft.candidate; });
        return found == rows.end() ? nullptr : &*found;
    }

    const PetitionStateView* withdrawal() const {
        auto it = std::ranges::find(view.my_petitions, recall_id, &PetitionStateView::id);
        return it == view.my_petitions.end() ? nullptr : &*it;
    }

    void list_seats() {
        offices.clear();
        seats.clear();
        for (const auto& row : view.offices) {
            // The overview carries three faces per office. Fetch its complete roster only on demand.
            std::optional<OfficeView> roster;
            if (quote && row.seats_filled > row.holders.size()) {
                CourtSelection request;
                request.office = row.type;
                roster = quote(request);
            }
            const auto& holders = roster && roster->row.type == row.type ? roster->row.holders : row.holders;
            const auto add = [&](Seat key, const CourtPerson* person, const std::string& label, bool mine) {
                Record r;
                r.key = std::to_string(seats.size());
                r.name = row.name;
                r.value = label;
                r.note = row.group;
                r.denied = row.state == CourtSeatState::Unavailable;
                r.mine = mine;
                if (person) {
                    r.portrait = person->portrait;
                    r.badge = house_initial(person->house);
                }
                offices.push_back(std::move(r));
                seats.push_back(key);
            };
            for (const auto& holder : holders)
                add({row.type, 0, holder.person.id}, &holder.person, holder.person.name, holder.mine);
            for (const auto& opening : row.vacancies)
                add({row.type, opening.id, {}, opening.my_petition != 0},
                    nullptr,
                    opening.my_petition ? tr("awaiting") : tr("vacancy"),
                    opening.my_petition != 0);
            if (row.vacancies.empty() && row.holders.empty())
                add({row.type, 0, {}}, nullptr, row.state_label, false);
        }
    }

    bool refresh_quote(bool suggest) {
        details.reset();
        const auto* opening = vacancy();
        if (!opening || opening->my_petition)
            return false;
        if (quote)
            details = quote(draft);
        else if (view.selected && view.selected->row.type == draft.office)
            details = view.selected;
        if (!details || details->row.type != seat.office ||
            details->candidates.selection.vacancy != seat.vacancy) {
            details.reset();
            return false;
        }
        if (suggest && !draft.candidate.valid()) {
            const auto& rows = details->candidates.rows;
            const auto eligible = std::ranges::find(rows, true, &CourtCandidateView::eligible);
            if (eligible != rows.end() && quote) {
                draft.candidate = eligible->character.id;
                return refresh_quote(false);
            }
        }
        return true;
    }

    void select(Seat key) {
        seat = key;
        first = 0;
        draft = {};
        draft.office = key.office;
        draft.vacancy = key.vacancy;
        refresh_quote(true);
    }

    void prepare_seats() {
        list_seats();
        if (seats.empty()) {
            select({});
            return;
        }
        if (std::ranges::find(seats, seat) != seats.end()) {
            refresh_quote(false);
            return;
        }
        auto initial = std::ranges::find_if(seats, [&](const Seat& entry) {
            return view.selected && view.selected->row.type == entry.office &&
                   view.selected->candidates.selection.vacancy == entry.vacancy;
        });
        if (initial == seats.end())
            initial = std::ranges::find_if(
                seats, [&](const Seat& entry) { return entry.vacancy && !entry.submitted; });
        select(initial == seats.end() ? seats.front() : *initial);
    }

    void overview() {
        auto& f = sheet.fields;
        available = view.available;
        can_gift = available && bool(gift_quote) && bool(submit);
        can_servants = available && bool(servants);
        can_throne = bool(throne);
        can_realm = bool(realm);
        can_plots = bool(plots);
        f["heading"] = tr("title");
        f["section"] = tr("section_court");
        f["subtitle"] = join(view.dynasty, view.date);
        f["initials"] = monogram(view.dynasty);
        std::string ratio;
        const auto& favor = view.favor;
        if (favor.available)
            ratio = tr("ratio", {Arg("current", favor.value), Arg("limit", favor.max)});
        f["favor_value"] = ratio;
        const auto percent = favor.max_x100 > 0
                                 ? std::clamp(std::int64_t{100} * favor.value_x100 / favor.max_x100,
                                              std::int64_t{0},
                                              std::int64_t{100})
                                 : 0;
        f["favor_width"] = std::to_string(percent) + "%";
        f["favourite"] = view.favourite.holder ? view.favourite.holder->person.name : tr("no_favourite");
        parties.clear();
        for (const auto& party : view.favor.parties) {
            Record item;
            item.name = party.name;
            item.mine = party.my_membership;
            item.value =
                join(sheet.loc->format("ui.fmt.percent",
                                       {Arg("value", format_number(*sheet.loc, party.share_percent))}),
                     party.agenda);
            parties.push_back(std::move(item));
        }

        for (std::size_t index = 0; index < seats.size(); ++index)
            offices[index].selected = seats[index] == seat;
        const auto* row = office();
        const auto* opening = vacancy();
        const auto* selected = chosen();
        can_open = opening && (opening->my_petition || details.has_value());
        can_influence =
            details && selected && selected->eligible && !details->candidates.backing.spending.steps.empty();
        f["office_name"] = row ? row->name : tr("unavailable");
        f["office_state"] = row ? row->state_label : "";
        f["office_note"] = row ? row->description : "";
        f["primary_text"] = tr("not_open");
        f["influence_value"] = tr("choose_office");
        if (!row)
            return;
        if (seat.holder.valid()) {
            const auto holder =
                std::ranges::find_if(row->holders, [&](const auto& h) { return h.person.id == seat.holder; });
            if (holder != row->holders.end()) {
                f["office_state"] = join(holder->person.name, holder->since);
                f["primary_text"] = tr("held");
            }
        }
        if (!opening)
            return;
        if (opening->my_petition) {
            f["office_state"] = tr("awaiting");
            f["primary_text"] = tr("awaiting");
            f["influence_value"] = tr("already_sent");
            const auto found =
                std::ranges::find(view.my_petitions, opening->my_petition, &PetitionStateView::id);
            if (found != view.my_petitions.end())
                f["office_note"] = join(found->candidate.name, found->decide_by);
        } else if (details) {
            f["primary_text"] = tr("choose_candidate");
            f["office_state"] =
                selected ? tr("candidate", {Arg("name", selected->character.name)}) : details->state_note;
            f["office_note"] = join(selected ? candidate_summary(*selected) : details->candidates.refusal,
                                    deadline(opening->decide_by));
            f["influence_value"] = can_influence ? backing_label() : tr("none_eligible");
        }
    }

    std::string deadline(const std::string& date) const {
        return date.empty() ? "" : tr("decide_by", {Arg("date", date)});
    }
    std::string backing_label() const {
        if (!details)
            return {};
        const auto& spending = details->candidates.backing.spending;
        if (spending.selected >= spending.steps.size())
            return {};
        const auto& step = spending.steps[spending.selected];
        return tr("push_summary",
                  {Arg("cost", format_hundredths(*sheet.loc, step.influence_x100)),
                   Arg("points", format_delta(*sheet.loc, step.weight_bonus))});
    }
    std::string candidate_summary(const CourtCandidateView& c) const {
        auto value = tr("age", {Arg("n", c.age)});
        for (const auto& skill : c.skills)
            value = join(value, tr("skill", {Arg("name", skill.name), Arg("level", skill.level)}));
        return value;
    }
    void people() {
        if (!details)
            return;
        auto& f = sheet.fields;
        f["section"] = tr("section_petition");
        f["heading"] = tr("candidates_title");
        f["subtitle"] = join(details->row.name, tr("candidate_hint"));
        f["requirements"].clear();
        for (const auto& req : details->requirements)
            f["requirements"] = join(f["requirements"], req);
        if (f["requirements"].empty())
            f["requirements"] = details->row.description;
        const auto& list = details->candidates;
        has_candidates = std::ranges::any_of(list.rows, &CourtCandidateView::eligible);
        f["empty_reason"] = details->state_note;
        if (!has_candidates) {
            for (const auto& person : list.rows)
                if (!person.denials.empty()) {
                    f["empty_reason"] = join(person.character.name, person.denials.front().text);
                    break;
                }
        }
        first = first >= list.rows.size() ? 0 : first;
        several_pages = has_candidates && list.rows.size() > kCards;
        f["pager"] = tr("page",
                        {Arg("current", static_cast<int>(first / kCards + 1)),
                         Arg("total", static_cast<int>((list.rows.size() + kCards - 1) / kCards))});
        candidates.clear();
        for (std::size_t i = first; i < std::min(first + kCards, list.rows.size()); ++i) {
            const auto& person = list.rows[i];
            Record card;
            card.key = std::to_string(i);
            card.selected = draft.candidate == person.character.id;
            card.denied = !person.eligible;
            card.name = person.character.name;
            card.badge = monogram(card.name);
            card.portrait = person.character.portrait;
            card.value = candidate_summary(person);
            card.note = person.eligible ? tr("qualified") : tr("denied_label");
            card.detail = person.eligible ? tr("candidate_hint") : "";
            for (const auto& denial : person.denials)
                card.detail = join(card.detail, denial.text);
            candidates.push_back(std::move(card));
        }
        const auto* person = chosen();
        can_review = has_candidates && person && person->eligible;
        f["review_text"] =
            can_review ? tr("open_review", {Arg("name", person->character.name)}) : tr("choose_candidate");
        if (!has_candidates)
            f["review_text"] = tr("none_eligible");
    }

    void costs() {
        if (!details || !chosen())
            return;
        auto& f = sheet.fields;
        const auto& list = details->candidates;
        const auto& price = list.backing;
        f["section"] = tr("section_petition");
        f["heading"] = tr("check_request");
        f["subtitle"] = join(details->row.name, chosen()->character.name);
        f["offer"] = cash(draft.gift_kop);
        f["treasury"] = cash(price.treasury_kop);
        f["push"] = backing_label();
        f["party_note"] =
            price.party_available ? tr(draft.party ? "party_yes" : "party_no") : price.party_refusal;
        can_less = draft.gift_kop > 0;
        can_more = price.gift_unit_kop > 0 && draft.gift_kop < price.max_gift_kop;
        can_party = price.party_available || draft.party;
        party_selected = draft.party;
        can_submit = bool(submit) && list.can_submit && chosen()->eligible;
        f["refusal"] = list.refusal;
        if (price.shortage_kop > 0)
            f["refusal"] = tr("shortage", {Arg("amount", cash(price.shortage_kop))});
        f["weight"] = list.weight.value;
        f["rank"] = list.rank ? tr("position", {Arg("rank", static_cast<int>(list.rank))}) : "";
        terms.clear();
        detail::visit_explanation_terms(list.weight, [&](const Explanation& term, int depth) {
            Record row;
            row.key = std::to_string(depth);
            row.name = term.label;
            row.value = term.value;
            row.note = term.note;
            terms.push_back(std::move(row));
        });
        rivals.clear();
        for (const auto& other : list.rank_among) {
            Record row;
            row.name = join(other.candidate.name, other.candidate.house);
            row.value = format_number(*sheet.loc, other.points);
            row.mine = other.candidate.id == draft.candidate;
            rivals.push_back(std::move(row));
        }
        gaps.clear();
        for (const auto& gap : list.shortfall) {
            Record row;
            row.name = gap.label;
            row.value = format_delta(*sheet.loc, gap.gap);
            gaps.push_back(std::move(row));
        }
        has_rivals = !rivals.empty();
        has_gaps = !gaps.empty();
        auto& missing = f["missing"];
        missing.clear();
        if (list.points_needed > 0) {
            missing = tr("need", {Arg("points", list.points_needed)});
            if (list.additional_gift_kop && *list.additional_gift_kop > 0)
                missing = join(missing, tr("extra", {Arg("amount", cash(*list.additional_gift_kop))}));
        } else if (can_submit)
            missing = tr("first_choice");
    }

    void history_page() {
        auto& f = sheet.fields;
        f["heading"] = tr("history");
        f["section"] = tr("section_court");
        f["subtitle"] = join(view.dynasty, view.date);
        petitions.clear();
        for (const auto& p : view.my_petitions) {
            Record row;
            row.key = std::to_string(petitions.size());
            row.name = p.candidate.name;
            row.value = p.office_name;
            row.note = deadline(p.decide_by);
            row.detail =
                p.can_withdraw
                    ? tr("paid",
                         {Arg("amount", cash(p.gift_kop)), Arg("weight", static_cast<int>(p.paid_weight))})
                    : p.refusal;
            row.denied = !p.can_withdraw;
            petitions.push_back(std::move(row));
        }
        results.clear();
        outcome_tips.clear();
        for (const auto& outcome : view.last_outcomes) {
            Record row;
            if (!outcome.explanation.label.empty()) {
                row.tip = "court.outcome." + std::to_string(outcome.sequence) + "." +
                          std::to_string(outcome.petition);
                outcome_tips.emplace_back(row.tip, outcome.explanation);
            }
            row.name = join(outcome.office_name, outcome.decided);
            row.value = outcome.result;
            row.note = tr("score", {Arg("name", outcome.mine.candidate.name), Arg("n", outcome.mine.points)});
            if (outcome.winner && outcome.winner->candidate.id != outcome.mine.candidate.id)
                row.detail =
                    tr("winner",
                       {Arg("name", outcome.winner->candidate.name), Arg("n", outcome.winner->points)});
            results.push_back(std::move(row));
        }
        has_requests = !petitions.empty();
        has_outcomes = !results.empty();
        const auto* choice = withdrawal();
        can_recall = choice && choice->can_withdraw && bool(submit);
        if (sheet.page == "withdraw" && choice) {
            f["heading"] = tr("recall_confirm");
            f["subtitle"] = join(choice->office_name, choice->candidate.name);
            f["recall_cost"] = tr("paid",
                                  {Arg("amount", cash(choice->gift_kop)),
                                   Arg("weight", static_cast<int>(choice->paid_weight))});
            f["refusal"] = choice->refusal;
        }
    }

    void show_page(std::string page) {
        outcome_tips.clear();
        sheet.page = std::move(page);
        overview();
        if (sheet.page == "candidates")
            people();
        else if (sheet.page == "review")
            costs();
        else if (sheet.page == "history" || sheet.page == "withdraw")
            history_page();
        sheet.present(sheet.page);
    }

    void update(const CourtView& next) {
        outcome_tips.clear();
        view = next;
        if (sheet.page.empty())
            return;
        if (sheet.busy)
            return;  // the host publishes before delivering this request's receipt
        prepare_seats();
        const auto mode = dialogs->mode();
        if (mode == CourtDialogs::Mode::Gift && gift_quote) {
            const auto prices = gift_quote(dialogs->gift_selected());
            if (!prices.steps.empty())
                dialogs->show_gift(prices);
            else
                dialogs->close();
        } else if (mode == CourtDialogs::Mode::Petition)
            dialogs->close();
        if (sheet.page == "review" || sheet.page == "withdraw") {
            status = tr("stale");
            show_page(sheet.page == "withdraw" ? "history" : details ? "candidates" : "offices");
        } else {
            show_page(!view.available || (!details && sheet.page == "candidates") ? "offices" : sheet.page);
        }
    }

    void submit_request(CourtRequest request) {
        if (!submit || sheet.busy)
            return;
        if (!submit(request)) {
            status = tr("stale");
            sheet.model.DirtyVariable("status");
            return;
        }
        pending = request;
        sheet.busy = true;
        status = tr("queued");
        if (request.action == CourtAction::Gift)
            dialogs->set_gift_pending(true);
        sheet.model.DirtyAllVariables();
    }

    void finish(bool accepted) {
        if (!sheet.busy)
            return;
        const auto action = pending.action;
        sheet.busy = false;
        pending = {};
        status = tr(accepted ? (action == CourtAction::Petition   ? "submitted"
                                : action == CourtAction::Withdraw ? "withdrawn"
                                                                  : "sent_gift")
                             : "rejected");
        if (action == CourtAction::Gift) {
            dialogs->set_gift_pending(false);
            if (accepted)
                dialogs->show_gift_sent();
            else if (gift_quote) {
                auto prices = gift_quote(dialogs->gift_selected());
                if (!prices.steps.empty())
                    dialogs->show_gift(prices);
                else
                    dialogs->close();
            }
        }
        if (accepted && action != CourtAction::Gift) {
            recall_id = 0;
            seat = {};
            draft = {};
        }
        prepare_seats();
        if (accepted && action != CourtAction::Gift)
            show_page("history");
        else if (sheet.page == "review" && (!details || !chosen()))
            show_page("offices");
        else if (sheet.page == "withdraw" && !withdrawal())
            show_page("history");
        else
            show_page(sheet.page);
    }

    void change_draft(const CourtSelection& next) {
        if (sheet.busy || !details)
            return;
        draft = next;
        status.clear();
        if (!refresh_quote(false)) {
            status = tr("stale");
            show_page("offices");
            return;
        }
        show_page(sheet.page);
    }

    void setup_dialogs() {
        dialogs->set_gift_handler([this](std::int64_t amount) {
            if (sheet.page != "offices" || !can_gift || dialogs->mode() != CourtDialogs::Mode::Gift)
                return;
            CourtRequest request;
            request.action = CourtAction::Gift;
            request.rubles = amount;
            submit_request(request);
        });
        dialogs->set_petition_handler([this](std::int32_t amount) {
            if (sheet.busy || !can_influence || !details || dialogs->mode() != CourtDialogs::Mode::Petition ||
                amount < 0 || amount > std::numeric_limits<std::uint16_t>::max())
                return;
            const auto& steps = details->candidates.backing.spending.steps;
            const auto it = std::ranges::find(steps, amount, &PetitionStepView::influence_x100);
            if (it == steps.end() || !it->available)
                return;
            auto next = draft;
            next.influence_x100 = static_cast<std::uint16_t>(amount);
            dialogs->close();
            change_draft(next);
        });
    }

    void act(std::string_view action) {
        if (sheet.page.empty() || sheet.busy || dialogs->visible())
            return;
        status.clear();
        sheet.model.DirtyVariable("status");
        if (action == "close" || action == "escape" || action == "back") {
            if (action == "close" || sheet.page == "offices") {
                if (leave)
                    leave();
                return;
            }
            if (sheet.page == "withdraw")
                show_page("history");
            else if (sheet.page == "review")
                show_page("candidates");
            else
                show_page("offices");
            return;
        }
        if (sheet.page == "offices") {
            if (auto row = parse_row(action, "office:", seats.size())) {
                select(seats[*row]);
                show_page("offices");
            } else if (action == "candidates" && can_open) {
                show_page(seat.submitted ? "history" : "candidates");
            } else if (action == "history" && available)
                show_page("history");
            else if (action == "influence" && can_influence)
                dialogs->show_petition(details->candidates.backing.spending);
            else if (action == "gift" && can_gift) {
                auto prices = gift_quote(0);
                if (!prices.steps.empty())
                    dialogs->show_gift(prices);
                else {
                    status = tr("stale");
                    sheet.model.DirtyVariable("status");
                }
            } else if (action == "realm" && can_realm)
                realm();
            else if (action == "throne" && can_throne)
                throne();
            else if (action == "plots" && can_plots)
                plots();
            else if (action == "servants" && can_servants)
                servants();
        } else if (sheet.page == "candidates" && details) {
            const auto& rows = details->candidates.rows;
            if (auto row = parse_row(action, "person:", rows.size())) {
                if (*row < first || *row >= first + kCards || !rows[*row].eligible)
                    return;
                auto next = draft;
                next.candidate = rows[*row].character.id;
                change_draft(next);
            } else if (action == "review" && can_review)
                show_page("review");
            else if (several_pages && (action == "previous" || action == "next")) {
                const auto last = (rows.size() - 1) / kCards * kCards;
                if (action == "next")
                    first = first >= last ? 0 : first + kCards;
                else
                    first = first == 0 ? last : first - kCards;
                show_page("candidates");
            }
        } else if (sheet.page == "review" && details) {
            auto next = draft;
            const auto& price = details->candidates.backing;
            if (action == "plus" && can_more) {
                next.gift_kop += std::min(price.gift_unit_kop, price.max_gift_kop - next.gift_kop);
                change_draft(next);
            } else if (action == "minus" && can_less) {
                next.gift_kop -= std::min(price.gift_unit_kop, next.gift_kop);
                change_draft(next);
            } else if (action == "party" && can_party) {
                next.party = !next.party;
                change_draft(next);
            } else if (action == "push" && can_influence)
                dialogs->show_petition(price.spending);
            else if (action == "submit" && can_submit) {
                CourtRequest request;
                request.selection = draft;
                submit_request(request);
            }
        } else if (sheet.page == "history") {
            if (auto row = parse_row(action, "recall:", view.my_petitions.size())) {
                const auto& p = view.my_petitions[*row];
                if (p.can_withdraw) {
                    recall_id = p.id;
                    show_page("withdraw");
                }
            }
        } else if (sheet.page == "withdraw" && action == "withdraw" && can_recall) {
            CourtRequest request;
            request.action = CourtAction::Withdraw;
            request.petition = recall_id;
            submit_request(request);
        }
    }
};

CourtWindow::CourtWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
CourtWindow::~CourtWindow() = default;

core::Result<std::unique_ptr<CourtWindow>> CourtWindow::create(engine::UiContext& ui,
                                                               const std::filesystem::path& path,
                                                               const std::filesystem::path& icons,
                                                               const loc::Localizer& loc) {
    using Result = core::Result<std::unique_ptr<CourtWindow>>;
    auto impl = std::make_unique<Impl>();
    if (!impl->sheet.load(
            ui,
            path,
            loc,
            "court",
            {"art",          "decor",           "section",      "heading",      "subtitle",     "initials",
             "favor_value",  "favor_width",     "favourite",    "office_name",  "office_state", "office_note",
             "primary_text", "influence_value", "requirements", "empty_reason", "pager",        "review_text",
             "offer",        "treasury",        "push",         "party_note",   "weight",       "rank",
             "missing",      "refusal",         "recall_cost"},
            *impl))
        return Result::err({108, "cannot load court window"});
    impl->sheet.fields["art"] = detail::relative_dir(icons.parent_path() / "art", path);
    impl->sheet.fields["decor"] = detail::relative_dir(icons.parent_path() / "decor", path);
    auto dialogs = CourtDialogs::create(ui, path.parent_path() / "court_dialogs.rml", loc);
    if (!dialogs)
        return Result::err(dialogs.error());
    impl->dialogs = std::move(dialogs).value();
    impl->setup_dialogs();
    return Result::ok(std::unique_ptr<CourtWindow>(new CourtWindow(std::move(impl))));
}

void CourtWindow::update(const CourtView& view) {
    impl_->update(view);
}
void CourtWindow::action_finished(bool accepted) {
    impl_->finish(accepted);
}
void CourtWindow::show(bool show_window) {
    if (!show_window) {
        impl_->outcome_tips.clear();
        impl_->dialogs->close();
        impl_->sheet.busy = false;
        impl_->pending = {};
        impl_->recall_id = 0;
        impl_->seat = {};
        impl_->draft = {};
        impl_->details.reset();
        impl_->status.clear();
        impl_->sheet.present("");
    } else if (!visible()) {
        impl_->prepare_seats();
        impl_->show_page("offices");
    }
}
bool CourtWindow::visible() const {
    return !impl_->sheet.page.empty();
}
Rml::ElementDocument* CourtWindow::document() const {
    return impl_->sheet.document();
}
const Explanation* CourtWindow::tooltip(std::string_view key) const {
    const auto* doc = document();
    if (!key.starts_with("court.outcome.") || !visible() || !doc || !doc->IsVisible() ||
        impl_->sheet.page != "history" || !impl_->view.available || impl_->sheet.busy ||
        impl_->dialogs->visible()) {
        return nullptr;
    }
    const auto found = std::ranges::find(
        impl_->outcome_tips, key, [](const auto& row) { return std::string_view(row.first); });
    return found == impl_->outcome_tips.end() ? nullptr : &found->second;
}
void CourtWindow::set_close_handler(std::function<void()> handler) {
    impl_->leave = std::move(handler);
}
void CourtWindow::set_realm_handler(std::function<void()> handler) {
    impl_->realm = std::move(handler);
}
void CourtWindow::set_throne_handler(std::function<void()> handler) {
    impl_->throne = std::move(handler);
}
void CourtWindow::set_plots_handler(std::function<void()> handler) {
    impl_->plots = std::move(handler);
}
void CourtWindow::set_servants_handler(std::function<void()> handler) {
    impl_->servants = std::move(handler);
}
void CourtWindow::set_quote_handler(Quote handler) {
    impl_->quote = std::move(handler);
}
void CourtWindow::set_gift_quote_handler(GiftQuote handler) {
    impl_->gift_quote = std::move(handler);
}
void CourtWindow::set_action_handler(Submit handler) {
    impl_->submit = std::move(handler);
}
}  // namespace pat::ui
