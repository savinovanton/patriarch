#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/court_planner.hpp"
#include "pat/sim/court/ai.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/petition.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/influence_rules.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "world_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::court;
using pat::core::Fixed32;
using pat::core::StringId;

constexpr auto kToday = Date::from_ymd(1703, 5, 20);
constexpr DynastyId kCrown{0};
constexpr DynastyId kHouse{1};
constexpr DynastyId kRival{2};
constexpr OfficeTypeId kOrderly = 2;

struct PetitionScene {
    struct Sovereign final : EmperorSource {
        CharacterId current(const World& world) const override {
            return world.dynasties().head[kCrown.index()];
        }
    } throne;
    World world{kToday, 388};
    CourtRules rules = CourtRules::defaults();
    InfluenceRules influence = InfluenceRules::defaults();
    CharacterId emperor;
    CharacterId rival;
    CharacterId candidate;
    VacancyId vacancy = 0;

    explicit PetitionScene(bool economy = true,
                           std::int64_t initial_treasury = 100'000,
                           DynastyId player = kHouse) {
        REQUIRE(world.enable_dynasty_mode());
        for (auto house : {kCrown, kHouse, kRival}) {
            REQUIRE(world.create_dynasty(StringId(1 + house.value())) == house);
            world.add_honor(house, 300);
        }
        emperor = person(kCrown, 0);
        rival = person(kRival);
        candidate = person(kHouse);
        REQUIRE(world.set_dynasty_head(kCrown, emperor));
        REQUIRE(world.set_dynasty_head(kHouse, candidate));
        REQUIRE(world.set_dynasty_head(kRival, rival));
        pat::test::start_game(world, player);
        if (economy) {
            REQUIRE(world.enable_economy(kCrown));
            REQUIRE(world.set_initial_treasury(economy::AccountRef::of(kHouse), initial_treasury));
        }
        rules.offices[kOrderly - 1].skill_weights.fill(0);
        rules.balance.favor_weight_permille = 0;
        rules.balance.rank_cap = 0;
        rules.balance.party_balance_points = 0;
        rules.balance.min_utility = 0;
        const auto opened = world.add_court_vacancy(
            {.type = kOrderly, .opened = kToday, .decide_by = kToday, .previous_holder = {}});
        REQUIRE(opened.has_value());
        vacancy = *opened;
    }

    CharacterId person(DynastyId house, int skill = 10) {
        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        init.skills.fill(Fixed32::from_int(skill));
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }
    CommandContent content() const { return {.court = &rules, .emperor = &throne, .influence = &influence}; }
    cmd::PetitionForOffice
    proposal(economy::Kopecks gift = 0, std::uint8_t flags = 0, std::uint16_t push = 0) const {
        return {vacancy, candidate, gift, flags, push};
    }
    void execute(const Command& command, CommandSource source = CommandSource::External) {
        REQUIRE(validate(world, command, content(), source).has_value());
        apply(world, command, content());
    }
    PetitionId submit(const cmd::PetitionForOffice& petition) {
        const auto id = world.court().meta.next_petition_id;
        execute({kHouse, petition});
        REQUIRE(world.find_court_petition(id) != nullptr);
        return id;
    }
    void reject(const Command& command, CourtDenial denial, CommandSource source = CommandSource::External) {
        const auto hash = world.compute_hash();
        const auto verdict = validate(world, command, content(), source);
        REQUIRE_FALSE(verdict.has_value());
        CHECK(verdict.error().code == static_cast<std::uint16_t>(denial));
        CHECK(world.compute_hash() == hash);
    }
    void backing(std::int32_t amount = 3000, Party party = Party::OldNobility) {
        REQUIRE(world.add_influence(kHouse, amount, InfluenceReason::Start) == amount);
        REQUIRE(world.set_court_favor({.dynasty = kHouse, .party = party}));
    }
};
}  // namespace

TEST_CASE("court petition COURT-A1: backing wins equal candidates and preview equals current decision") {
    PetitionScene s;
    s.backing();
    // Default favor (50) already qualifies for self-nomination. Start one
    // point below the threshold so only a petition brings this house into the pool.
    auto favor = *s.world.court_favor_row(kHouse);
    favor.favor_x100 = (s.rules.balance.self_nomination_min_favor - 1) * 100;
    REQUIRE(s.world.set_court_favor(favor));
    const auto vacancy = *s.world.find_court_vacancy(s.vacancy);
    const auto baseline = appointment_decision(s.world, s.rules, vacancy, s.emperor);
    REQUIRE(baseline.has_value());
    REQUIRE_FALSE(baseline->contenders.empty());
    CHECK(baseline->contenders.front().candidate == s.rival);
    CHECK(std::ranges::count(baseline->contenders, s.candidate, &Contender::candidate) == 0);
    const auto request = s.proposal(10'000, kPetitionParty, 3000);
    const auto hash = s.world.compute_hash();
    const auto preview = petition_preview(s.world, kHouse, request, s.content());
    CHECK(s.world.compute_hash() == hash);
    REQUIRE(preview.eligibility.empty());
    REQUIRE(preview.rank == 1);
    CHECK(preview.points_needed == 0);
    REQUIRE(preview.additional_gift_kop.has_value());
    CHECK(*preview.additional_gift_kop == 0);
    REQUIRE_FALSE(preview.rank_among.empty());
    CHECK(preview.rank_among.front().candidate == s.candidate);
    CHECK(std::ranges::count(preview.rank_among, s.candidate, &Contender::candidate) == 1);
    CHECK(preview.utility.root().code == 14000);
    CHECK(preview.utility.is_consistent());

    const auto id = s.submit(request);
    const auto decision = appointment_decision(s.world, s.rules, vacancy, s.emperor);
    REQUIRE(decision.has_value());
    REQUIRE(decision->result == DecisionResult::Appointed);
    REQUIRE_FALSE(decision->contenders.empty());
    const auto& winner = decision->contenders.front();
    CHECK(winner.candidate == s.candidate);
    CHECK(winner.petition == id);
    CHECK(preview.utility == office_score_breakdown(winner));
    CHECK(preview.rank_among.front().score == winner.score);
    CHECK(preview.rank_among.front().terms == winner.terms);
    CHECK(winner.terms[5] == 2);
    CHECK(winner.terms[6] == 15);
    s.execute({{}, *decision}, CommandSource::Internal);
    REQUIRE_FALSE(s.world.court().decisions.empty());
    const auto& recorded = s.world.court().decisions.back();
    CHECK(recorded.contenders[0] == winner);
    pat::test::require_valid(s.world);
}

TEST_CASE("court petition preview: tie breakers change the points and exact additional gift needed") {
    PetitionScene s;
    auto request = s.proposal();
    auto preview = petition_preview(s.world, kHouse, request, s.content());
    REQUIRE(preview.eligibility.empty());
    CHECK(preview.rank == 2);
    CHECK(preview.points_needed == 1);
    REQUIRE(preview.additional_gift_kop.has_value());
    CHECK(*preview.additional_gift_kop == s.rules.balance.gift_unit_kop);
    CHECK(std::ranges::count(preview.rank_among, s.candidate, &Contender::candidate) == 1);
    for (std::size_t i = 1; i < preview.shortfall.size(); ++i)
        CHECK(preview.shortfall[i - 1].gap >= preview.shortfall[i].gap);
    for (const auto& difference : preview.shortfall) {
        CHECK(difference.term < kDecisionTerms);
        CHECK(difference.gap == 0);
    }
    // Higher honor wins an equal score without needing another utility point.
    s.world.add_honor(kHouse, 1);
    preview = petition_preview(s.world, kHouse, request, s.content());
    CHECK(preview.rank == 1);
    CHECK(preview.points_needed == 0);
    s.world.add_honor(kHouse, -1);
    request.gift_kop = s.rules.balance.gift_unit_kop - 1;
    preview = petition_preview(s.world, kHouse, request, s.content());
    REQUIRE(preview.additional_gift_kop.has_value());
    CHECK(*preview.additional_gift_kop == 1);
    s.rules.balance.gift_cap = 0;
    preview = petition_preview(s.world, kHouse, request, s.content());
    CHECK_FALSE(preview.additional_gift_kop.has_value());
    request.candidate = s.rival;
    preview = petition_preview(s.world, kHouse, request, s.content());
    CHECK_FALSE(preview.eligibility.empty());
    CHECK(preview.rank == 0);
}

TEST_CASE("court petition preview: shortfall compares signed terms against the current leader") {
    PetitionScene s;
    s.backing();
    REQUIRE(s.world.set_initial_treasury(economy::AccountRef::of(kRival), 100'000));
    s.execute({kRival, cmd::PetitionForOffice{s.vacancy, s.rival, 100'000, 0}});
    const auto request = s.proposal(0, 0, 3000);
    const auto preview = petition_preview(s.world, kHouse, request, s.content());
    REQUIRE(preview.eligibility.empty());
    REQUIRE(preview.rank == 2);
    CHECK(preview.points_needed == 6);
    REQUIRE(preview.additional_gift_kop.has_value());
    CHECK(*preview.additional_gift_kop == 30'000);
    CHECK(preview.shortfall.front().term == 5);
    CHECK(preview.shortfall.front().gap == 20);
    CHECK(preview.shortfall.back().term == 6);
    CHECK(preview.shortfall.back().gap == -15);
    const auto own = std::ranges::find(preview.rank_among, s.candidate, &Contender::candidate);
    REQUIRE(own != preview.rank_among.end());
    const auto& leader = preview.rank_among.front();
    std::array<bool, kDecisionTerms> seen{};
    for (const auto& difference : preview.shortfall) {
        REQUIRE(difference.term < kDecisionTerms);
        CHECK_FALSE(seen[difference.term]);
        seen[difference.term] = true;
        CHECK(difference.gap == leader.terms[difference.term] - own->terms[difference.term]);
    }
}

TEST_CASE("court petition influence: hundredths are priced by the supplied rules and charged once") {
    PetitionScene s;
    s.backing();
    for (const auto amount : {std::uint16_t{199}, std::uint16_t{200}, std::uint16_t{3000}}) {
        const auto preview = petition_preview(s.world, kHouse, s.proposal(0, 0, amount), s.content());
        REQUIRE(preview.eligibility.empty());
        const auto node = preview.utility.find(14007);
        REQUIRE(node != economy::kNoNode);
        CHECK(preview.utility.node(node).value == (amount / 200) * Fixed32::one_raw);
    }
    CHECK(s.world.influence_x100(kHouse) == 3000);
    s.influence.petition_x100_per_utility = 100;
    s.influence.petition_max_utility = 2;
    const auto request = s.proposal(0, 0, 200);
    const auto preview = petition_preview(s.world, kHouse, request, s.content());
    REQUIRE(preview.eligibility.empty());
    const auto node = preview.utility.find(14007);
    REQUIRE(node != economy::kNoNode);
    CHECK(preview.utility.node(node).value == 2 * Fixed32::one_raw);
    s.reject({kHouse, s.proposal(0, 0, 201)}, CourtDenial::InfluenceAmountInvalid);
    s.submit(request);
    CHECK(s.world.influence_x100(kHouse) == 2800);
    REQUIRE_FALSE(s.world.influence_state().log.empty());
    CHECK(s.world.influence_state().log.back().reason == InfluenceReason::PetitionPush);
    CHECK(s.world.influence_state().log.back().delta_x100 == -200);
    s.reject({kHouse, request}, CourtDenial::PetitionDuplicate);
    CHECK(s.world.influence_x100(kHouse) == 2800);
}

TEST_CASE("court petition: duplicate, money and backing validation has no side effects") {
    PetitionScene s(true, 4'999);
    s.reject({kHouse, s.proposal(-1)}, CourtDenial::GiftInvalid);
    s.reject({kHouse, s.proposal(s.rules.balance.gift_max_kop + 1)}, CourtDenial::GiftInvalid);
    s.reject({kHouse, s.proposal(5'000)}, CourtDenial::CannotAfford);
    s.reject({kHouse, s.proposal(0, 0, 3000)}, CourtDenial::InfluenceTooLow);
    s.reject({kHouse, s.proposal(0, 0, 3001)}, CourtDenial::InfluenceAmountInvalid);
    CHECK_FALSE(validate(s.world, {kHouse, s.proposal(0, kPetitionService)}, s.content()).has_value());
    s.reject({kHouse, s.proposal(0, kPetitionParty)}, CourtDenial::NoParty);
    s.backing();
    auto favor = *s.world.court_favor_row(kHouse);
    favor.party_support_on = kToday;
    REQUIRE(s.world.set_court_favor(favor));
    s.reject({kHouse, s.proposal(0, kPetitionParty)}, CourtDenial::PartySupportCooldown);
    const auto unknown = validate(s.world, {kHouse, s.proposal(0, 0x80)}, s.content());
    CHECK_FALSE(unknown.has_value());
    const auto id = s.submit(s.proposal());
    s.reject({kHouse, s.proposal()}, CourtDenial::PetitionDuplicate);
    auto other = s.proposal();
    other.candidate = s.person(kHouse);
    s.reject({kHouse, other}, CourtDenial::PetitionDuplicate);
    CHECK(s.world.find_court_petition(id)->candidate == s.candidate);
}

TEST_CASE("court petition: submission charges backing once and withdrawal refunds only system gifts") {
    for (const auto reason : {cmd::WithdrawPetition::kVoluntary,
                              cmd::WithdrawPetition::kCandidateLeft,
                              cmd::WithdrawPetition::kVacancyClosed}) {
        CAPTURE(reason);
        PetitionScene s;
        s.backing(6000);
        constexpr economy::Kopecks gift = 10'000;
        const auto id = s.submit(s.proposal(gift, kPetitionParty, 3000));
        REQUIRE(s.world.court_favor_row(kHouse) != nullptr);
        CHECK(s.world.court_favor_row(kHouse)->services == 0);
        CHECK(s.world.influence_x100(kHouse) == 3000);
        REQUIRE_FALSE(s.world.influence_state().log.empty());
        CHECK(s.world.influence_state().log.back().reason == InfluenceReason::PetitionPush);
        CHECK(s.world.influence_state().log.back().delta_x100 == -3000);
        CHECK(s.world.court_favor_row(kHouse)->party_support_on == kToday);
        CHECK(s.world.treasury(economy::AccountRef::of(kHouse)) == 100'000 - gift);
        CHECK(s.world.treasury(economy::AccountRef::crown()) == gift);
        const auto payer = *s.world.resolve_account(economy::AccountRef::of(kHouse));
        const auto crown = *s.world.resolve_account(economy::AccountRef::crown());
        CHECK(s.world.economy().accounts.open_line(payer, economy::LedgerCode::GiftsBribes) == -gift);
        CHECK(s.world.economy().accounts.open_line(crown, economy::LedgerCode::GrantsIn) == gift);
        const auto favor = *s.world.court_favor_row(kHouse);
        const Command withdrawal{reason == cmd::WithdrawPetition::kVoluntary ? kHouse : DynastyId{},
                                 cmd::WithdrawPetition{id, reason}};
        const auto source =
            reason == cmd::WithdrawPetition::kVoluntary ? CommandSource::External : CommandSource::Internal;
        if (reason != cmd::WithdrawPetition::kVoluntary) {
            CHECK_FALSE(validate(s.world, withdrawal, s.content(), CommandSource::External).has_value());
            CHECK_FALSE(validate(s.world, {kHouse, withdrawal.payload}, s.content(), CommandSource::Internal)
                            .has_value());
        }
        s.execute(withdrawal, source);
        CHECK(s.world.find_court_petition(id) == nullptr);
        const auto refund = reason == cmd::WithdrawPetition::kVoluntary ? 0 : gift;
        CHECK(s.world.treasury(economy::AccountRef::of(kHouse)) == 100'000 - gift + refund);
        CHECK(s.world.treasury(economy::AccountRef::crown()) == gift - refund);
        CHECK(s.world.economy().accounts.open_line(payer, economy::LedgerCode::GiftsBribes) ==
              -gift + refund);
        CHECK(s.world.economy().accounts.open_line(crown, economy::LedgerCode::GrantsIn) == gift - refund);
        CHECK(*s.world.court_favor_row(kHouse) == favor);
        s.reject(withdrawal, CourtDenial::PetitionNotFound, source);
        CHECK(s.world.influence_x100(kHouse) == 3000);
        pat::test::require_valid(s.world);
    }
}

TEST_CASE("court petition: free petitions work without economy and paid petitions cannot mint money") {
    PetitionScene s(false);
    CHECK_FALSE(validate(s.world, {kHouse, s.proposal(1)}, s.content()).has_value());
    const auto preview = petition_preview(s.world, kHouse, s.proposal(), s.content());
    REQUIRE(preview.eligibility.empty());
    const auto id = s.submit(s.proposal());
    s.execute({{}, cmd::WithdrawPetition{id, cmd::WithdrawPetition::kVacancyClosed}},
              CommandSource::Internal);
    CHECK(s.world.find_court_petition(id) == nullptr);
    pat::test::require_valid(s.world);
}

namespace {
struct PlannerScene : PetitionScene {
    explicit PlannerScene(std::int64_t cash = 100'000) : PetitionScene(true, cash, kRival) {
        auto seat = *world.find_court_vacancy(vacancy);
        seat.decide_by = kToday + 10;
        REQUIRE(world.update_court_vacancy(seat));
        rules.balance.ai_min_utility = 0;
    }
    cmd::PetitionForOffice plan() const {
        const auto before = world.compute_hash();
        const auto result = plan_office_petition(world, kHouse, content());
        REQUIRE(result.has_value());
        CHECK(world.compute_hash() == before);
        CHECK(validate(world, {kHouse, *result}, content(), CommandSource::Internal).has_value());
        CHECK(validate(world, {kHouse, *result}, content(), CommandSource::External).has_value());
        return *result;
    }
    void opposition(std::int64_t gift) {
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(kRival), gift));
        execute({kRival, cmd::PetitionForOffice{vacancy, rival, gift, 0}});
    }
};
}  // namespace

TEST_CASE("court AI: a trailing house obeys the treasury fraction, gift cap and debt ban") {
    for (const auto cash : {100'019, 900'000}) {
        CAPTURE(cash);
        PlannerScene s(cash);
        const auto baseline = petition_preview(s.world, kHouse, s.proposal(), s.content());
        REQUIRE(baseline.points_needed == 1);
        const auto bid = s.plan();
        CHECK(bid == s.proposal(cash < 600'000 ? 5'000 : 30'000));
        s.execute({kHouse, bid}, CommandSource::Internal);
        CHECK(s.world.treasury(economy::AccountRef::of(kHouse)) == cash - bid.gift_kop);
        CHECK_FALSE(plan_office_petition(s.world, kHouse, s.content()).has_value());
    }
    PlannerScene borrower;
    const auto rules = economy::EconomyRules::defaults();
    REQUIRE(borrower.world.take_loan(kHouse, 1000, rules.loans).has_value());
    CHECK(borrower.plan() == borrower.proposal());
}

TEST_CASE("court AI: an unassisted winner spends nothing and the player never bids through the fallback") {
    PlannerScene s;
    s.world.add_honor(kHouse, 1);  // The honor tie-break, not extra spending, secures first place.
    s.backing();
    REQUIRE(petition_preview(s.world, kHouse, s.proposal(), s.content()).rank == 1);
    CHECK(s.plan() == s.proposal());
    CHECK_FALSE(plan_office_petition(s.world, kRival, s.content()).has_value());
    s.rules.balance.ai_min_utility = 1;
    CHECK_FALSE(plan_office_petition(s.world, kHouse, s.content()).has_value());
}

TEST_CASE("court AI: influence covers the exact residual gap only if the reserve remains") {
    for (const int balance : {1199, 1200}) {
        CAPTURE(balance);
        PlannerScene s(0);
        REQUIRE(s.world.add_influence(kHouse, balance, InfluenceReason::Start) == balance);
        const auto bid = s.plan();
        CHECK(bid == s.proposal(0, 0, balance == 1200 ? 200 : 0));
        CHECK(petition_preview(s.world, kHouse, bid, s.content()).points_needed == (balance == 1200 ? 0 : 1));
    }
}

TEST_CASE("court AI: party support and influence are committed together only when decisive") {
    PlannerScene s(0);
    s.opposition(25'000);
    s.backing(1200);
    REQUIRE(petition_preview(s.world, kHouse, s.proposal(), s.content()).points_needed == 6);
    const auto bid = s.plan();
    CHECK(bid == s.proposal(0, kPetitionParty, 200));
    CHECK(petition_preview(s.world, kHouse, bid, s.content()).rank == 1);
    auto favor = *s.world.court_favor_row(kHouse);
    favor.party_support_on = kToday;
    REQUIRE(s.world.set_court_favor(favor));
    CHECK(s.plan() == s.proposal());
    PlannerScene outbid(0);
    outbid.opposition(100'000);
    outbid.backing(6000);
    CHECK(outbid.plan() == outbid.proposal());
}

namespace {
struct AgentCourt : PlannerScene {
    ai::AiRules options = ai::AiRules::defaults();

    explicit AgentCourt(std::int64_t cash = 100'000) : PlannerScene(cash) {
        REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
        ai::Agent agent;
        agent.dynasty = kHouse;
        agent.due = world.today();
        agent.base_tier = agent.tier = 1;
        REQUIRE(world.set_ai_agent(agent));
        rules.offices[kOrderly - 1].skill_weights.fill(1);
    }
    CommandContent orders() const {
        auto cfg = content();
        cfg.ai = &options;
        return cfg;
    }
};
}  // namespace

TEST_CASE("ai court: control passes from the monthly fallback and only a competitive offer can be issued") {
    AgentCourt s;
    const auto cfg = s.orders();
    const ai::AiView view(s.world, kHouse, s.options, nullptr, nullptr, &cfg);
    CHECK_FALSE(plan_office_petition(s.world, kHouse, cfg).has_value());
    const auto before = s.world.compute_hash();
    const auto bid = view.office_bid(s.vacancy);
    REQUIRE(bid);
    CHECK(bid->gap == 1);
    CHECK(bid->remaining == 0);
    CHECK(bid->order == s.proposal(5000));
    CHECK(s.world.compute_hash() == before);
    CHECK(petition_preview(s.world, kHouse, bid->order, cfg).rank == 1);
    SUBCASE("a bid below the data threshold cannot be rescued with a gift") {
        s.rules.balance.ai_min_utility = bid->score + 1;
        CHECK_FALSE(view.office_bid(s.vacancy).has_value());
    }
    SUBCASE("a rich rival leaves a gap after all backing") {
        s.opposition(100'000);
        CHECK_FALSE(view.office_bid(s.vacancy).has_value());
    }
    SUBCASE("the quote stops being usable after the order is applied") {
        s.execute({kHouse, bid->order}, CommandSource::Internal);
        CHECK_FALSE(view.office_bid(s.vacancy).has_value());
    }
}

TEST_CASE("ai court: an unpaid bid uses only the decisive party and influence allowed by E10") {
    AgentCourt s(0);
    s.opposition(25'000);
    s.backing(1200);
    const auto cfg = s.orders();
    const ai::AiView view(s.world, kHouse, s.options, nullptr, nullptr, &cfg);
    const auto bid = view.office_bid(s.vacancy);
    REQUIRE(bid.has_value());
    CHECK(bid->gap == 6);
    CHECK(bid->order == s.proposal(0, kPetitionParty, 200));
    CHECK(view.emperor_gift() == 0);
    s.execute({kHouse, bid->order}, CommandSource::Internal);
    CHECK(s.world.influence_x100(kHouse) == 1000);
}

TEST_CASE("ai court: the last vacancy is reachable at tier two and a partial survey never loses its place") {
    namespace runtime = pat::sim::ai::runtime;
    AgentCourt s;
    const auto cfg = s.orders();
    const ai::AiView view(s.world, kHouse, s.options, nullptr, nullptr, &cfg);
    WorkBudget budget;
    runtime::TickReservations reservations;
    std::vector<Command> orders;
    runtime::DecisionLogWriter log(budget, s.options.budget);
    runtime::CommandSink sink(s.world, kHouse, cfg, reservations, orders, log);
    runtime::PassContext context{view, s.options, budget, sink, log, 17, 2};
    runtime::CourtPlanner planner;
    ai::Frame frame;
    frame.dynasty = kHouse;
    frame.started = s.world.today();
    ai::GoalFacts facts;
    REQUIRE(view.office_work() > 0);
    budget.reset(view.office_work() - 1);
    REQUIRE(planner.survey(context, facts, frame) == runtime::StepResult::NeedMoreBudget);
    CHECK(frame.cursor == 0);
    CHECK(frame.planner == ai::PlannerId::Court);
    CHECK(budget.used() == 0);
    budget.reset(view.office_work());
    REQUIRE(planner.survey(context, facts, frame) == runtime::StepResult::Done);
    CHECK(budget.used() == view.office_work());
    CHECK(facts.best_office > 0);
    CHECK(facts.costs[ai::goal_index(ai::GoalKind::GainOffice)].loss == 5000);
    CHECK(frame.planner == ai::PlannerId::None);
    CHECK(frame.goals[0] == 0);
    context.ratings[ai::goal_index(ai::GoalKind::GainOffice)].net = 1000;
    context.goal_ap = sink.available();
    REQUIRE(planner.step(context, ai::GoalKind::GainOffice, frame) == runtime::StepResult::Done);
    REQUIRE(context.quotes.size() == 1);
    const auto* plan = context.quoted(frame.best_key, static_cast<CommandType>(frame.best_tag));
    REQUIRE(plan);
    REQUIRE(plan->detail);
    CHECK(plan->detail->object == ai::object_key(ai::ObjKind::Person, s.candidate.value()));
    CHECK(plan->detail->top[0] == ai::TopTerm{ai::term::kPetitionGift, 5000});
    CHECK(plan->detail->top[1] == ai::TopTerm{ai::term::kPetitionGap, 1});
    CHECK(budget.remaining() == 0);
    // Retry an emission in a new pass. A decision key alone must not bypass the quote fee.
    context.quotes.clear();
    const auto prior = frame;
    budget.reset(view.office_work() - 1);
    CHECK(planner.step(context, ai::GoalKind::GainOffice, frame) == runtime::StepResult::NeedMoreBudget);
    CHECK(frame == prior);
    CHECK(context.quotes.empty());
    budget.reset(view.office_work());
    CHECK(planner.step(context, ai::GoalKind::GainOffice, frame) == runtime::StepResult::Done);
    CHECK(budget.remaining() == 0);
    CHECK(context.quotes.size() == 1);
    CHECK(orders.empty());
    CHECK(sink.spent() == 0);
}

TEST_CASE("ai court: two individually legal payments cannot reserve the same coins twice") {
    namespace runtime = pat::sim::ai::runtime;
    AgentCourt s(10'000);
    const auto cfg = s.orders();
    runtime::TickReservations reservations;
    runtime::DecisionLogWriter log;
    std::vector<Command> orders;
    runtime::CommandSink sink(s.world, kHouse, cfg, reservations, orders, log);
    const auto one = s.proposal(7000);
    REQUIRE(sink.emit(one, 1, 0, {}, false, false, one.gift_kop) == runtime::EmitResult::Issued);
    const cmd::GiftToEmperor second{kHouse, 4000};
    REQUIRE(validate(s.world, {kHouse, second}, cfg, CommandSource::Internal).has_value());
    CHECK(sink.emit(second, 2, 0, {}, false, false, second.amount_kop) == runtime::EmitResult::Reserved);
    CHECK(orders.size() == 1);
    CHECK(sink.spent() == s.options.command_costs.petition_for_office);
    CHECK(sink.emit_rejected() == 0);
}

TEST_CASE("ai court: a resumed action refreshes the rating after recovering its paid quote") {
    namespace runtime = pat::sim::ai::runtime;
    AgentCourt s;
    const auto cfg = s.orders();
    const ai::AiView view(s.world, kHouse, s.options, nullptr, nullptr, &cfg);
    WorkBudget budget;
    budget.reset(view.office_work());
    runtime::TickReservations reservations;
    std::vector<Command> orders;
    runtime::DecisionLogWriter log(budget, s.options.budget);
    runtime::CommandSink sink(s.world, kHouse, cfg, reservations, orders, log);
    runtime::PassContext context{view, s.options, budget, sink, log, 17, 1};
    context.goal_ap = sink.available();
    ai::Frame frame;
    frame.dynasty = kHouse;
    frame.started = s.world.today() - 1;
    frame.goals[0] = static_cast<std::uint8_t>(ai::GoalKind::GainOffice);
    frame.planner = ai::PlannerId::Court;
    const auto index = ai::goal_index(ai::GoalKind::GainOffice);
    REQUIRE(context.ratings[index].net == 0);
    runtime::CourtPlanner planner;
    REQUIRE(planner.step(context, ai::GoalKind::GainOffice, frame) == runtime::StepResult::Done);
    CHECK(context.ratings[index].net > 0);
    CHECK(frame.best_key == ai::object_key(ai::ObjKind::Vacancy, s.vacancy));
    CHECK(frame.best_score > 0);
    CHECK(context.quotes.size() == 1);
    CHECK(budget.remaining() == 0);
    CHECK(orders.empty());
}
