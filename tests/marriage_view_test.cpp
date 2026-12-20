#include "pat/game/marriage_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/marriage_envoy.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

#include "marriage_test_fixture.hpp"
#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
using economy::AccountRef;

struct Scene : test::marriage::Scene {
    MarriageRules rules = MarriageRules::defaults();

    Scene() {
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
    }

    auto preview(bool dispensation = false) const {
        return pat::game::marriage_proposal_view(
            test::ui_localizer(), world, rules, bride_house, bride, groom, dispensation);
    }

    void execute(const Command& command) {
        const CommandContent content{.marriage = &rules};
        REQUIRE(validate(world, command, content).has_value());
        apply(world, command, content);
    }
};

void check_reasons(const std::vector<ui::MarriageReason>& reasons, const MarriageDenials& denials) {
    const auto& loc = test::ui_localizer();
    REQUIRE(reasons.size() == denials.size());
    for (std::size_t i = 0; i < denials.size(); ++i) {
        const auto key = marriage_denial_key(denials[i]);
        REQUIRE(loc.contains("ru", key));
        CHECK(reasons[i].code == static_cast<std::uint16_t>(denials[i]));
        CHECK(reasons[i].text == loc.format(key));
    }
}

}  // namespace

TEST_CASE("marriage bridge: candidate rows and filtered counts follow the proposing bride's query") {
    Scene s;
    const auto& loc = test::ui_localizer();
    core::StringInterner names;
    s.world.set_character_name(s.bride, names.intern("Анна"));
    s.world.set_character_name(s.groom, names.intern("Иван Петрович"));
    const auto younger_house = s.world.create_dynasty(names.intern("Волковы"));
    const auto younger = s.person(younger_house, Sex::Male, Date::from_ymd(1689, 1, 1));
    s.world.set_character_name(younger, names.intern("Фёдор Петрович"));
    REQUIRE(s.world.set_dynasty_head(younger_house, younger));
    const auto different_name = s.person(s.third_house, Sex::Male);
    s.world.set_character_name(different_name, names.intern("Семён"));
    REQUIRE(s.world.add_opinion(s.bride, s.groom, core::Fixed32::from_int(40), 1));

    constexpr std::array forecast_keys{
        "ui.marriage.forecast.likely", "ui.marriage.forecast.unclear", "ui.marriage.forecast.unlikely"};
    CandidateQuery q;
    q.member = s.bride;
    q.names = &names;
    q.text = "ПЕТРОВИЧ";
    q.faith = "orthodox";
    q.min_age = 14;
    q.sort = CandidateSort::Age;
    q.ascending = true;
    const auto before = s.world.compute_hash();
    for (const bool as_betrothal : {false, true}) {
        q.as_betrothal = as_betrothal;
        for (const auto availability : {CandidateAvailability::All,
                                        CandidateAvailability::Available,
                                        CandidateAvailability::Unavailable}) {
            q.availability = availability;
            const auto expected = find_candidates(s.world, s.rules, q);
            const auto view = pat::game::candidate_list_view(loc, s.world, s.rules, q);
            CHECK(view.member.id.value() == s.bride.value());
            CHECK(view.member.name == "Анна");
            CHECK(view.member.female);
            CHECK(view.search == q.text);
            CHECK(view.faith == q.faith);
            CHECK(view.ascending == q.ascending);
            CHECK_FALSE(view.availability_filter.empty());
            CHECK_FALSE(view.sort_by.empty());
            CHECK_FALSE(view.count_label.empty());
            CHECK(view.total == expected.total);
            CHECK(view.total == 2);
            CHECK(view.available_count == expected.available_count);
            CHECK(view.available_count == (as_betrothal ? 2 : 1));
            REQUIRE(view.rows.size() == expected.rows.size());
            for (std::size_t i = 0; i < expected.rows.size(); ++i) {
                const auto& actual = view.rows[i];
                const auto& row = expected.rows[i];
                CAPTURE(row.person.value());
                CHECK(actual.person.id.value() == row.person.value());
                CHECK(actual.person.name == names.view(s.world.characters().name[row.person.index()]));
                if (row.house == younger_house) {
                    CHECK(actual.person.house == "Волковы");
                }
                CHECK_FALSE(actual.person.female);
                CHECK(actual.person.age == row.age);
                CHECK(actual.faith_key == row.faith);
                CHECK(actual.availability ==
                      (row.available() ? ui::MatchAvailability::Free : ui::MatchAvailability::TooYoung));
                CHECK_FALSE(actual.availability_label.empty());
                check_reasons(actual.denials, row.denials);
                CHECK(actual.dispensable == row.dispensable);
                CHECK(actual.relation == row.relation);
                CHECK_FALSE(actual.relation_label.empty());
                CHECK(actual.match_value == row.match_value);
                CHECK_FALSE(actual.match.terms.empty());
                CHECK(actual.dowry_kop == row.dowry_kop);
                const auto forecast_key = forecast_keys[static_cast<std::size_t>(row.forecast)];
                REQUIRE(loc.contains("ru", forecast_key));
                CHECK(actual.forecast == loc.format(forecast_key));
            }
        }
    }
    CHECK(s.world.compute_hash() == before);
}

TEST_CASE("marriage bridge: demo search matches a displayed name and handles empty results") {
    Scene s;
    const auto& loc = test::ui_localizer();
    const auto before = s.world.compute_hash();
    CandidateQuery q;
    q.member = s.bride;
    const auto all = pat::game::candidate_list_view(loc, s.world, s.rules, q);
    REQUIRE(all.rows.size() == 1);
    REQUIRE_FALSE(all.rows.front().person.name.empty());
    q.text = all.rows.front().person.name;
    const auto found = pat::game::candidate_list_view(loc, s.world, s.rules, q);
    REQUIRE(found.rows.size() == 1);
    CHECK(found.rows.front().person.id == all.rows.front().person.id);

    q.text = "zz-no-such-name-zz";
    const auto unmatched = pat::game::candidate_list_view(loc, s.world, s.rules, q);
    CHECK(unmatched.rows.empty());
    CHECK(unmatched.total == 0);
    CHECK(unmatched.available_count == 0);
    q.member = CharacterId(99999);
    q.text = {};
    const auto unknown = pat::game::candidate_list_view(loc, s.world, s.rules, q);
    CHECK_FALSE(unknown.member.id.valid());
    CHECK(unknown.rows.empty());
    CHECK(unknown.total == 0);
    CHECK(s.world.compute_hash() == before);
}

TEST_CASE("marriage bridge: reversing the pair keeps canonical roles and charges the proposing bride") {
    Scene s;
    const auto& loc = test::ui_localizer();
    REQUIRE(s.world.enable_economy());
    const auto payer = AccountRef::of(s.bride_house);
    const auto other = AccountRef::of(s.groom_house);
    constexpr bool dispensation = true;
    const auto cost = envoy_cost(s.rules, dispensation);
    REQUIRE(cost > 0);
    REQUIRE(s.world.set_initial_treasury(other, cost + 100));

    bool shortage = false;
    SUBCASE("one kopeck short") {
        shortage = true;
    }
    SUBCASE("exactly enough") {}
    const auto treasury = cost - (shortage ? 1 : 0);
    REQUIRE(s.world.set_initial_treasury(payer, treasury));
    const auto before = s.world.compute_hash();
    const auto preview = s.preview(dispensation);
    CHECK(preview.groom.id.value() == s.groom.value());
    CHECK(preview.bride.id.value() == s.bride.value());
    CHECK_FALSE(preview.groom.female);
    CHECK(preview.bride.female);
    CHECK(preview.free_to_marry);
    CHECK(preview.kinship_clear);
    CHECK(preview.dispensation);
    CHECK(preview.cost_kop == cost);
    CHECK(preview.treasury_kop == treasury);
    CHECK(preview.remaining_kop == treasury - cost);
    CHECK(preview.cost.label == loc.format("marriage.envoy.total"));
    CHECK(preview.cost.value == pat::game::format_money(loc, cost));
    REQUIRE(preview.cost.terms.size() == 3);
    CHECK(preview.cost.terms[0].label == loc.format("marriage.envoy.road"));
    CHECK(preview.cost.terms[1].label == loc.format("marriage.envoy.gifts"));
    CHECK(preview.cost.terms[2].label == loc.format("marriage.envoy.dispensation"));
    CHECK(preview.dowry_expected_kop == standard_dowry(s.world, s.rules, s.bride_house));
    CHECK_FALSE(preview.dowry_note.empty());
    CHECK(s.world.compute_hash() == before);

    const Command send{s.bride_house, cmd::SendMarriageEnvoy{s.bride, s.groom, 1}};
    const CommandContent content{.marriage = &s.rules};
    CHECK(preview.can_send == validate(s.world, send, content).has_value());
    if (shortage) {
        CHECK_FALSE(preview.can_send);
        check_reasons(preview.denials, {MarriageDenial::InsufficientFunds});
        REQUIRE(preview.shortage.has_value());
        CHECK(preview.shortage->tone == ui::TipTone::Warning);
        CHECK(
            preview.shortage->label ==
            loc.format("ui.tip.shortage.title", {pat::loc::Arg("amount", pat::game::format_money(loc, 1))}));
        return;
    }
    CHECK(preview.can_send);
    CHECK(preview.denials.empty());
    CHECK_FALSE(preview.shortage.has_value());
    s.execute(send);
    CHECK(s.world.treasury(payer) == 0);
    CHECK(s.world.treasury(other) == cost + 100);
    const auto pending_hash = s.world.compute_hash();
    const auto pending = s.preview(dispensation);
    CHECK_FALSE(pending.can_send);
    const auto denied = can_send_envoy(s.world, s.rules, s.bride_house, s.bride, s.groom, dispensation);
    CHECK(std::ranges::find(denied, MarriageDenial::InNegotiation) != denied.end());
    check_reasons(pending.denials, denied);
    CHECK(s.world.compute_hash() == pending_hash);
}

TEST_CASE("marriage bridge: an unaffordable remarriage still quotes the widow's dowry") {
    Scene s;
    s.rules.eligibility.mourning_days_female = 0;
    s.rules.consequences.widow_claim_permille = 500;
    REQUIRE(s.world.enable_economy());
    const auto payer = AccountRef::of(s.bride_house);
    const auto cost = envoy_cost(s.rules, false);
    constexpr economy::Kopecks original_dowry = 1'000;
    REQUIRE(s.world.set_initial_treasury(payer, original_dowry + cost - 1));
    const auto former_groom = s.person(s.third_house, Sex::Male);
    s.execute(
        Command{DynastyId(), cmd::Betroth{former_groom, s.bride, original_dowry, s.bride_house, false}});
    REQUIRE(s.world.family().betrothals.size() == 1);
    s.execute(Command{DynastyId(), cmd::Wed{s.world.family().betrothals.front().id}});
    REQUIRE(s.world.die(former_groom, CauseOfDeath::Illness));
    s.execute(Command{DynastyId(), cmd::SettleWidowhood{former_groom}});
    const auto claim = widow_dowry(s.world, s.bride, s.groom_house);
    REQUIRE(claim.has_value());
    REQUIRE(claim->amount > 0);

    const auto before = s.world.compute_hash();
    const auto preview = s.preview();
    CHECK_FALSE(preview.can_send);
    check_reasons(preview.denials, {MarriageDenial::InsufficientFunds});
    CHECK(preview.dowry_expected_kop == claim->amount);
    CHECK(preview.dowry == pat::game::format_money(test::ui_localizer(), claim->amount));
    CHECK(preview.treasury_kop == cost - 1);
    CHECK(s.world.compute_hash() == before);
}

TEST_CASE("marriage bridge: no economy waives envoy cost and an invalid participant blocks sending") {
    Scene s;
    const auto& loc = test::ui_localizer();
    const auto before = s.world.compute_hash();
    const auto preview = s.preview(true);
    CHECK(preview.can_send);
    CHECK(preview.cost_kop == 0);
    CHECK(preview.treasury_kop == 0);
    CHECK(preview.remaining_kop == 0);
    CHECK_FALSE(preview.shortage.has_value());

    const CharacterId missing(99999);
    const auto unknown =
        pat::game::marriage_proposal_view(loc, s.world, s.rules, s.bride_house, s.bride, missing);
    CHECK_FALSE(unknown.can_send);
    const auto denied = can_send_envoy(s.world, s.rules, s.bride_house, s.bride, missing, false);
    CHECK(std::ranges::find(denied, MarriageDenial::NotAlive) != denied.end());
    check_reasons(unknown.denials, denied);
    CHECK(s.world.compute_hash() == before);
}
