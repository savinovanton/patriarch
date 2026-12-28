#include "pat/content/scenario_content.hpp"
#include "pat/core/fixed.hpp"
#include "pat/core/string_interner.hpp"
#include "pat/game/campaign_labels.hpp"
#include "pat/game/court_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/petition.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <string>
#include <vector>

#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat;
constexpr auto kToday = sim::Date::from_ymd(1703, 5, 20);
constexpr sim::DynastyId kCrown{0};
constexpr sim::DynastyId kHouse{1};
constexpr sim::DynastyId kOther{2};
constexpr sim::court::OfficeTypeId kOrderly = 2;

struct Scene {
    struct Sovereign final : sim::EmperorSource {
        sim::CharacterId current(const sim::World& world) const override {
            return world.dynasties().head[kCrown.index()];
        }
    } throne;
    sim::World world{kToday, 397};
    sim::CourtRules rules = sim::CourtRules::defaults();
    sim::InfluenceRules influence = sim::InfluenceRules::defaults();
    core::StringInterner names;
    sim::CharacterId emperor;
    sim::CharacterId rival;
    sim::CharacterId candidate;
    sim::court::VacancyId vacancy = 0;

    Scene() {
        REQUIRE(world.enable_dynasty_mode());
        for (auto house : {kCrown, kHouse, kOther}) {
            REQUIRE(world.create_dynasty(names.intern(std::to_string(house.value()))) == house);
            world.add_honor(house, 300);
        }
        emperor = person(kCrown, 0);
        rival = person(kOther);
        candidate = person(kHouse);
        REQUIRE(world.set_dynasty_head(kCrown, emperor));
        REQUIRE(world.set_dynasty_head(kHouse, candidate));
        REQUIRE(world.set_dynasty_head(kOther, rival));
        test::start_game(world, kHouse);
        REQUIRE(world.enable_economy(kCrown));
        REQUIRE(world.set_initial_treasury(sim::economy::AccountRef::of(kHouse), 100'000));
        REQUIRE(world.set_initial_treasury(sim::economy::AccountRef::of(kOther), 100'000));
        rules.offices[kOrderly - 1].skill_weights.fill(0);
        rules.balance.favor_weight_permille = 0;
        rules.balance.rank_cap = 0;
        rules.balance.party_balance_points = 0;
        rules.balance.min_utility = 0;
        REQUIRE(world.set_court_favor({.dynasty = kHouse, .favor_x100 = 0}));
        vacancy = open();
    }
    sim::CharacterId
    person(sim::DynastyId house, int skill = 10, sim::Date born = sim::Date::from_ymd(1670, 1, 1)) {
        sim::CharacterInit init;
        init.dynasty = house;
        init.sex = sim::Sex::Male;
        init.birth_date = born;
        init.skills.fill(core::Fixed32::from_int(skill));
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }
    sim::court::VacancyId open(std::uint32_t locus = 0) {
        sim::court::Vacancy row;
        row.type = kOrderly;
        row.locus = locus;
        row.opened = kToday;
        row.decide_by = kToday;
        const auto id = world.add_court_vacancy(row);
        REQUIRE(id.has_value());
        return *id;
    }
    sim::CommandContent content() const {
        return {.court = &rules, .emperor = &throne, .influence = &influence};
    }
    game::CourtContext context() const {
        return {test::ui_localizer(),
                world,
                kHouse,
                content(),
                {.names = &names, .events = nullptr, .house = {}, .campaign = nullptr}};
    }
    ui::CourtSelection selection() const {
        ui::CourtSelection result;
        result.office = kOrderly;
        result.vacancy = vacancy;
        result.candidate = ui::FamilyId(candidate.value());
        return result;
    }
    void execute(const sim::Command& command, sim::CommandSource source = sim::CommandSource::External) {
        REQUIRE(sim::validate(world, command, content(), source).has_value());
        sim::apply(world, command, content());
    }
};

const ui::OfficeRowView& orderly(const ui::CourtView& view) {
    const auto row = std::ranges::find(view.offices, kOrderly, &ui::OfficeRowView::type);
    REQUIRE(row != view.offices.end());
    return *row;
}
bool has_denial(const std::vector<ui::CourtDenialView>& denials, sim::CourtDenial code) {
    return std::ranges::any_of(
        denials, [code](const auto& denial) { return denial.code == static_cast<std::uint16_t>(code); });
}
}  // namespace

TEST_CASE("Court view derives empty office rows from rules and leaves its snapshot immutable") {
    Scene s;
    const auto hash = s.world.compute_hash();
    const auto view = game::build_court_view(s.context(), s.selection());
    REQUIRE(view.available);
    CHECK(view.date == game::format_date(test::ui_localizer(), kToday));
    CHECK_FALSE(view.dynasty.empty());
    CHECK_FALSE(view.servants_link.empty());
    const auto& row = orderly(view);
    CHECK(row.state == ui::CourtSeatState::Vacant);
    CHECK(row.seats_filled == 0);
    CHECK(row.holders.empty());
    CHECK(row.my_petition == 0);
    CHECK(view.my_petitions.empty());
    CHECK(view.last_outcomes.empty());
    for (const auto& office : view.offices)
        CHECK(s.rules.find_office(office.type) != nullptr);
    CHECK(s.world.compute_hash() == hash);
    s.rules.offices.clear();
    const auto empty = game::build_court_view(s.context());
    CHECK(empty.offices.empty());
    CHECK_FALSE(empty.selected.has_value());
}

TEST_CASE("Court view shows pending only after own submission and preserves preview in own outcome") {
    Scene s;
    s.execute({kOther, sim::cmd::PetitionForOffice{s.vacancy, s.rival, 0, 0, 0}});
    auto selection = s.selection();
    const auto before = game::build_court_view(s.context(), selection);
    CHECK(orderly(before).state == ui::CourtSeatState::Vacant);
    CHECK(before.my_petitions.empty());
    REQUIRE(s.world.add_influence(kHouse, 3000, sim::InfluenceReason::Start) == 3000);
    selection.influence_x100 = 3000;
    selection.gift_kop = 10'000;
    const auto hash = s.world.compute_hash();
    const auto preview = game::build_office_view(s.context(), selection);
    REQUIRE(preview.has_value());
    REQUIRE(preview->candidates.can_submit);
    CHECK(preview->candidates.rank == 1);
    const auto command = game::court_petition_order(s.context(), selection);
    REQUIRE(command.has_value());
    CHECK(s.world.compute_hash() == hash);
    const auto petition = s.world.court().meta.next_petition_id;
    s.execute(*command);
    const auto pending = game::build_court_view(s.context(), selection);
    CHECK(orderly(pending).state == ui::CourtSeatState::PetitionPending);
    CHECK(orderly(pending).my_petition == petition);
    REQUIRE(pending.my_petitions.size() == 1);
    CHECK(pending.my_petitions.front().id == petition);
    CHECK(pending.my_petitions.front().paid_weight == 15);
    CHECK(pending.my_petitions.front().can_withdraw);
    CHECK(pending.my_petitions.front().candidate.id == selection.candidate);
    CHECK(game::court_withdrawal_order(s.context(), petition).has_value());
    CHECK_FALSE(game::court_petition_order(s.context(), selection).has_value());
    const auto vacancy = *s.world.find_court_vacancy(s.vacancy);
    const auto decision = sim::court::appointment_decision(s.world, s.rules, vacancy, s.emperor);
    REQUIRE(decision.has_value());
    REQUIRE_FALSE(decision->contenders.empty());
    const auto& winner = decision->contenders.front();
    REQUIRE(winner.candidate == s.candidate);
    CHECK(winner.score == std::accumulate(winner.terms.begin(), winner.terms.end(), 0));
    const auto expected =
        game::court_explanation(test::ui_localizer(), sim::court::office_score_breakdown(winner));
    CHECK(preview->candidates.weight.value == expected.value);
    CHECK(preview->candidates.weight.terms.size() == expected.terms.size());
    s.execute({{}, *decision}, sim::CommandSource::Internal);
    const auto settled = game::build_court_view(s.context());
    CHECK(settled.my_petitions.empty());
    REQUIRE(settled.last_outcomes.size() == 1);
    const auto& outcome = settled.last_outcomes.front();
    CHECK(outcome.petition == petition);
    CHECK(outcome.mine.candidate.id == selection.candidate);
    CHECK(outcome.mine.points == winner.score);
    CHECK(outcome.mine.breakdown.value == preview->candidates.weight.value);
    CHECK(outcome.explanation.value == outcome.mine.breakdown.value);
    CHECK(outcome.explanation.terms.size() <= 3);
    CHECK(outcome.mine.breakdown.terms.size() == preview->candidates.weight.terms.size());
    REQUIRE(outcome.winner.has_value());
    CHECK(outcome.winner->candidate.id == selection.candidate);
    CHECK_FALSE(game::court_withdrawal_order(s.context(), petition).has_value());
}

TEST_CASE(
    "Court outcome summarizes the viewer's saved score without recalculating or borrowing rival motives") {
    Scene s;
    sim::court::Decision decision;
    decision.vacancy = s.vacancy;
    decision.type = kOrderly;
    decision.decided = kToday;
    decision.n = 2;
    decision.contenders[0] = {s.rival, kOther, 99, {99}, 8};
    decision.contenders[1] = {s.candidate, kHouse, 24, {5, -5, 9, 15}, 7};
    REQUIRE(s.world.append_court_decision(decision).has_value());
    const auto hash = s.world.compute_hash();
    const auto view = game::build_court_view(s.context());
    REQUIRE(view.last_outcomes.size() == 1);
    const auto& outcome = view.last_outcomes.front();
    CHECK(outcome.petition == 7);
    CHECK(outcome.mine.points == 24);
    REQUIRE(outcome.mine.breakdown.terms.size() == sim::court::kDecisionTerms);
    REQUIRE(outcome.explanation.terms.size() == 3);
    CHECK(outcome.explanation.value == outcome.mine.breakdown.value);
    CHECK(outcome.explanation.terms[0] == outcome.mine.breakdown.terms[3]);
    CHECK(outcome.explanation.terms[1] == outcome.mine.breakdown.terms[2]);
    CHECK(outcome.explanation.terms[2] == outcome.mine.breakdown.terms[0]);
    REQUIRE(outcome.winner.has_value());
    CHECK(outcome.winner->points == 99);
    CHECK(outcome.explanation != outcome.winner->breakdown);
    CHECK(s.world.compute_hash() == hash);

    s.world.add_honor(kHouse, 1000);
    REQUIRE(s.world.set_court_favor({.dynasty = kHouse, .favor_x100 = 9000}));
    s.rules.offices[kOrderly - 1].skill_weights.fill(9);
    const auto changed = game::build_court_view(s.context());
    REQUIRE(changed.last_outcomes.size() == 1);
    CHECK(changed.last_outcomes.front().explanation == outcome.explanation);
    CHECK(changed.last_outcomes.front().mine.breakdown == outcome.mine.breakdown);
    auto foreign = s.context();
    foreign.viewer = kOther;
    CHECK(game::build_court_view(foreign).last_outcomes.empty());
}

TEST_CASE("Court view stale seat selection cannot redirect orders and foreign viewers cannot act") {
    Scene s;
    const auto other_vacancy = s.open(1);
    auto missing = s.selection();
    missing.vacancy = 0;
    const auto inferred = game::build_office_view(s.context(), missing);
    REQUIRE(inferred.has_value());
    CHECK(inferred->candidates.selection.vacancy == s.vacancy);
    CHECK_FALSE(game::court_petition_order(s.context(), missing).has_value());
    auto stale = s.selection();
    REQUIRE(s.world.remove_court_vacancy(s.vacancy));
    const auto stale_view = game::build_office_view(s.context(), stale);
    if (stale_view) {
        CHECK_FALSE(stale_view->candidates.can_submit);
        CHECK(stale_view->candidates.selection.vacancy != other_vacancy);
    }
    CHECK_FALSE(game::court_petition_order(s.context(), stale).has_value());
    stale.vacancy = other_vacancy;
    stale.candidate = ui::FamilyId(s.rival.value());
    CHECK_FALSE(game::court_petition_order(s.context(), stale).has_value());
    s.execute({kOther, sim::cmd::PetitionForOffice{other_vacancy, s.rival, 0, 0, 0}});
    const auto foreign_petition = s.world.court().petitions.back().id;
    CHECK_FALSE(game::court_withdrawal_order(s.context(), foreign_petition).has_value());
    auto foreign = s.context();
    foreign.viewer = kOther;
    const auto hidden = game::build_court_view(foreign, stale);
    CHECK_FALSE(hidden.available);
    CHECK(hidden.my_petitions.empty());
    CHECK(hidden.last_outcomes.empty());
    CHECK_FALSE(game::court_petition_order(foreign, stale).has_value());
    CHECK_FALSE(game::court_withdrawal_order(foreign, foreign_petition).has_value());
}

TEST_CASE("Court view candidate age and skill refusals match the shared eligibility check") {
    Scene s;
    const auto young = s.person(kHouse, 10, sim::Date::from_ymd(1690, 1, 1));
    const auto unskilled = s.person(kHouse, 0);
    const auto hash = s.world.compute_hash();
    const auto office = game::build_office_view(s.context(), s.selection());
    REQUIRE(office.has_value());
    CHECK_FALSE(office->requirements.empty());
    for (const auto id : {young, unskilled, s.candidate}) {
        const auto row = std::ranges::find_if(office->candidates.rows, [id](const auto& candidate) {
            return candidate.character.id == ui::FamilyId(id.value());
        });
        REQUIRE(row != office->candidates.rows.end());
        sim::OfficeEligibilityContext check;
        check.petitioner = kHouse;
        const auto expected = sim::check_office_eligibility(s.world, s.rules, kOrderly, 0, id, check);
        CHECK(row->eligible == expected.empty());
        for (const auto& denial : expected) {
            CHECK(has_denial(row->denials, denial.code));
        }
        if (id == young) {
            CHECK(row->age == 13);
            CHECK(has_denial(row->denials, sim::CourtDenial::TooYoung));
        }
        if (id == unskilled)
            CHECK(has_denial(row->denials, sim::CourtDenial::SkillTooLow));
    }
    CHECK(s.world.compute_hash() == hash);
}

TEST_CASE("Court view honors office date windows and actual held seats") {
    Scene s;
    s.rules.offices[kOrderly - 1].from_date = kToday + 10;
    const auto blocked = game::build_court_view(s.context(), s.selection());
    CHECK(orderly(blocked).state == ui::CourtSeatState::Unavailable);
    CHECK_FALSE(orderly(blocked).available_from.empty());
    CHECK_FALSE(game::court_petition_order(s.context(), s.selection()).has_value());
    s.rules.offices[kOrderly - 1].from_date = sim::kNoDate;
    s.execute({kCrown, sim::cmd::AssignOffice{kOrderly, 0, s.candidate, 0, {}}});
    const auto held = game::build_court_view(s.context());
    const auto& row = orderly(held);
    CHECK(row.seats_filled == 1);
    REQUIRE(row.holders.size() == 1);
    CHECK(row.holders.front().person.id == ui::FamilyId(s.candidate.value()));
    CHECK(row.holders.front().mine);
    CHECK_FALSE(row.holders.front().since.empty());
}

TEST_CASE("Court portraits reuse the house art catalogue for holders and only own candidates") {
    Scene s;
    content::ScenarioDefinition campaign;
    auto& names = campaign.people_rules.emplace().names;
    names.portraits = {{1, sim::Sex::Male, sim::LifeStage::Prime},
                       {2, sim::Sex::Male, sim::LifeStage::Elder},
                       {3, sim::Sex::Female, sim::LifeStage::Prime},
                       {4, sim::Sex::Female, sim::LifeStage::Mature}};
    s.world.set_character_portrait(s.candidate, 1);
    s.world.set_character_portrait(s.rival, 2);
    auto ctx = s.context();
    ctx.names.campaign = &campaign;
    const auto hash = s.world.compute_hash();
    const auto office = game::build_office_view(ctx, s.selection());
    REQUIRE(office.has_value());
    REQUIRE(office->candidates.rows.size() == 1);
    CHECK(office->candidates.rows.front().character.id == ui::FamilyId(s.candidate.value()));
    CHECK(office->candidates.rows.front().character.portrait == "portrait_ivan_golitsyn.jpg");
    CHECK(office->candidates.rows.front().character.portrait == game::detail::portrait_file(names, 1));
    CHECK(game::detail::portrait_file(names, 3) == "portrait_sofya_dolgorukova.jpg");
    CHECK(game::detail::portrait_file(names, 4).empty());
    CHECK(game::detail::portrait_file(names, 999).empty());
    CHECK(s.world.compute_hash() == hash);

    s.execute({kCrown, sim::cmd::AssignOffice{kOrderly, 0, s.rival, 0, {}}});
    const auto held = game::build_court_view(ctx);
    REQUIRE(orderly(held).holders.size() == 1);
    const auto& holder = orderly(held).holders.front();
    CHECK_FALSE(holder.mine);
    CHECK(holder.person.id == ui::FamilyId(s.rival.value()));
    CHECK(holder.person.portrait == "portrait_head_of_dynasty.jpg");
    auto foreign = ctx;
    foreign.viewer = kOther;
    CHECK_FALSE(game::build_court_view(foreign, s.selection()).available);
}

TEST_CASE("Court portraits leave absent art empty instead of inventing a face") {
    Scene s;
    content::ScenarioDefinition campaign;
    auto ctx = s.context();
    ctx.names.campaign = &campaign;
    const auto portrait = [&] {
        const auto office = game::build_office_view(ctx, s.selection());
        REQUIRE(office.has_value());
        REQUIRE(office->candidates.rows.size() == 1);
        return office->candidates.rows.front().character.portrait;
    };
    CHECK(portrait().empty());
    campaign.people_rules.emplace().names.portraits = {{1, sim::Sex::Male, sim::LifeStage::Prime}};
    CHECK(portrait().empty());  // Character has no assigned portrait.
    s.world.set_character_portrait(s.candidate, 99);
    CHECK(portrait().empty());
    s.world.set_character_portrait(s.candidate, 1);
    REQUIRE_FALSE(portrait().empty());
    ctx.names.campaign = nullptr;
    CHECK(portrait().empty());
    const ui::CourtPerson legacy{ui::FamilyId(s.candidate.value()), "Name", "House"};
    CHECK(legacy.portrait.empty());
}
