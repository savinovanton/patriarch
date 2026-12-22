#include "pat/core/bytes.hpp"
#include "pat/data/content_source.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/marriage_candidates.hpp"
#include "pat/sim/religion/faith_policy.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

#include "marriage_test_fixture.hpp"

namespace {

using namespace pat::sim;
namespace rel = pat::sim::religion;

struct Scene : pat::test::marriage::Scene {
    MarriageRules marriage = MarriageRules::defaults();
    rel::ReligionRules religion = rel::ReligionRules::defaults();

    Scene() {
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
    }

    void set_stance(DynastyId house, rel::FaithStance stance) {
        auto row = world.dynasty_faith(house);
        row.stance = stance;
        row.faith = stance == rel::FaithStance::Support ? world.religion().meta.official_faith
                                                        : religion.stance_costs[0].faith;
        row.favor_x100 = 0;
        REQUIRE(world.set_dynasty_faith(row));
    }

    family::Negotiation offer() const {
        family::Negotiation row;
        row.initiator = groom_house;
        row.groom = groom;
        row.bride = bride;
        row.groom_house = groom_house;
        row.bride_house = bride_house;
        row.dowry_kop = standard_dowry(world, marriage, bride_house);
        return row;
    }
};

bool has_faith_denial(const MarriageDenials& denials) {
    return std::ranges::find(denials, MarriageDenial::FaithMismatch) != denials.end();
}

}  // namespace

TEST_CASE(
    "religion faith policy: activation replaces starting labels with current explicit and implicit faith") {
    Scene scene;
    constexpr std::array<std::string_view, 3> starting{"orthodox", "legacy", "orthodox"};
    const FaithPolicy legacy(starting);
    const rel::ChurchFaithPolicy church(scene.world);

    REQUIRE_FALSE(scene.world.religion_enabled());
    CHECK(church.active_or(&legacy) == &legacy);
    CHECK(church.active_or(nullptr) == nullptr);
    CHECK(church.faith_of(scene.bride_house) == "orthodox");
    CHECK(church.active_or(&legacy)->faith_of(scene.bride_house) == "legacy");
    CHECK(
        has_faith_denial(check_marriage(scene.world, scene.marriage, scene.groom, scene.bride, {}, &legacy)));
    CHECK(rel::mixed_marriage_penalty(scene.world, scene.groom_house, scene.bride_house) == 0);

    REQUIRE(scene.world.enable_religion(scene.religion));
    const auto& active = *church.active_or(&legacy);
    CHECK(church.active_or(&legacy) == &church);
    CHECK(church.active_or(nullptr) == &church);
    REQUIRE(scene.world.find_dynasty_faith(scene.bride_house) == nullptr);
    CHECK(scene.world.dynasty_faith(scene.bride_house).faith == scene.world.religion().meta.official_faith);
    CHECK(active.faith_of(scene.bride_house) == "orthodox");
    CHECK(active.allows(scene.world, scene.groom, scene.bride));

    scene.set_stance(scene.bride_house, rel::FaithStance::Schism);
    const auto* schism = scene.world.find_dynasty_faith(scene.bride_house);
    REQUIRE(schism != nullptr);
    CHECK(schism->faith == scene.religion.stance_costs[0].faith);
    CHECK(active.faith_of(scene.bride_house) == "old_believers");
    CHECK(scene.world.find_dynasty_faith(scene.groom_house) == nullptr);
    CHECK(active.faith_of(scene.groom_house) == "orthodox");
    CHECK(active.allows(scene.world, scene.groom, scene.bride));
    CHECK(active.allows(scene.world, scene.bride, scene.groom));
    CHECK_FALSE(
        has_faith_denial(check_marriage(scene.world, scene.marriage, scene.groom, scene.bride, {}, &legacy)));

    scene.set_stance(scene.bride_house, rel::FaithStance::Support);
    REQUIRE(scene.world.find_dynasty_faith(scene.bride_house) != nullptr);
    CHECK(active.faith_of(scene.bride_house) == "orthodox");
    CHECK(rel::mixed_marriage_penalty(scene.world, scene.groom_house, scene.bride_house) == 0);
    REQUIRE(scene.world.erase_dynasty_faith(scene.bride_house));
    CHECK(active.faith_of(scene.bride_house) == "orthodox");
}

TEST_CASE("religion faith policy: disabling mixed marriages for either faith denies the match and keeps "
          "faith filtering") {
    Scene scene;
    const auto schism_id = scene.religion.stance_costs[0].faith;
    const auto schism = std::ranges::find(scene.religion.faiths, schism_id, &rel::FaithDef::id);
    REQUIRE(schism != scene.religion.faiths.end());
    schism->mixed_marriage = false;
    const auto official_bride = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.enable_religion(scene.religion));
    scene.set_stance(scene.bride_house, rel::FaithStance::Schism);
    const auto hash = scene.world.compute_hash();
    const auto rng = scene.world.rng().save();
    const rel::ChurchFaithPolicy church(scene.world);

    CHECK_FALSE(church.allows(scene.world, scene.groom, scene.bride));
    CHECK_FALSE(church.allows(scene.world, scene.bride, scene.groom));
    CHECK(church.allows(scene.world, scene.groom, official_bride));
    CHECK(has_faith_denial(check_marriage(scene.world, scene.marriage, scene.groom, scene.bride)));
    CHECK(rel::mixed_marriage_penalty(scene.world, scene.groom_house, scene.bride_house) == 0);
    CHECK(rel::mixed_marriage_penalty(scene.world, scene.bride_house, scene.groom_house) == 0);

    CandidateQuery query;
    query.member = scene.groom;
    query.faith = "old_believers";
    const auto denied = find_candidates(scene.world, scene.marriage, query);
    REQUIRE(denied.rows.size() == 1);
    CHECK(denied.rows.front().person == scene.bride);
    CHECK(denied.rows.front().faith == "old_believers");
    CHECK(has_faith_denial(denied.rows.front().denials));
    query.faith = "orthodox";
    const auto same_faith = find_candidates(scene.world, scene.marriage, query);
    REQUIRE(same_faith.rows.size() == 1);
    CHECK(same_faith.rows.front().person == official_bride);
    CHECK(same_faith.rows.front().faith == "orthodox");
    CHECK_FALSE(has_faith_denial(same_faith.rows.front().denials));

    CHECK(scene.world.compute_hash() == hash);
    CHECK(scene.world.rng().save() == rng);
}

TEST_CASE("religion faith policy: compatible mixed matches score both sides and explain the capped penalty") {
    Scene scene;
    const auto offer = scene.offer();
    const auto before_religion = scene.world.compute_hash();
    const auto legacy = evaluate_envoy_match(scene.world, scene.marriage, offer);
    REQUIRE(legacy.has_value());
    CHECK(legacy->score(MatchSide::Groom).faith_part == 0);
    CHECK(legacy->score(MatchSide::Bride).faith_part == 0);
    CHECK_FALSE(has_faith_denial(check_marriage(scene.world, scene.marriage, scene.groom, scene.bride)));
    CHECK(scene.world.compute_hash() == before_religion);

    REQUIRE(scene.world.enable_religion(scene.religion));
    scene.set_stance(scene.bride_house, rel::FaithStance::Schism);
    const auto hash = scene.world.compute_hash();
    const auto rng = scene.world.rng().save();
    CHECK(rel::mixed_marriage_penalty(scene.world, scene.groom_house, scene.bride_house) == 20);
    CHECK(rel::mixed_marriage_penalty(scene.world, scene.bride_house, scene.groom_house) == 20);
    CHECK_FALSE(has_faith_denial(check_marriage(scene.world, scene.marriage, scene.groom, scene.bride)));

    const pat::data::DirectorySource source(PATRIARCH_DATA_DIR);
    const auto loc = pat::loc::load_localization(source);
    REQUIRE(loc.ok());
    constexpr std::uint16_t faith_term = 10013;
    static_assert(marriage_term::kFaithPenalty == faith_term);
    const auto description = marriage_term_key(faith_term);
    REQUIRE(loc.localizer.contains("ru", description));
    CHECK(loc.localizer.format(description) == "Различие веры");

    for (const int cap : {100, 8}) {
        scene.marriage.score.faith_penalty_cap = cap;
        const auto mixed = evaluate_envoy_match(scene.world, scene.marriage, offer);
        REQUIRE(mixed.has_value());
        const auto penalty = std::min(cap, 20);
        for (const auto side : {MatchSide::Groom, MatchSide::Bride}) {
            economy::Breakdown explanation;
            const auto& score = accept_score(*mixed, side, &explanation);
            CHECK(score.faith_part == -penalty);
            CHECK(score.score == legacy->score(side).score - penalty);
            CHECK(explanation.is_consistent());
            const auto term = explanation.find(faith_term);
            REQUIRE(term != economy::kNoNode);
            CHECK(explanation.node(term).value == -penalty * pat::core::Fixed32::one_raw);
        }

        CandidateQuery query;
        query.member = scene.groom;
        query.faith = "old_believers";
        const auto candidates = find_candidates(scene.world, scene.marriage, query);
        REQUIRE(candidates.rows.size() == 1);
        CHECK(candidates.rows.front().person == scene.bride);
        CHECK(candidates.rows.front().available());
        CHECK(candidates.rows.front().score == mixed->score(MatchSide::Groom));
    }
    CHECK(scene.world.compute_hash() == hash);
    CHECK(scene.world.rng().save() == rng);
}

TEST_CASE("religion faith policy: a state round trip restores live faith keys and score inputs") {
    Scene scene;
    REQUIRE(scene.world.enable_religion(scene.religion));
    scene.set_stance(scene.bride_house, rel::FaithStance::Schism);
    const auto hash = scene.world.compute_hash();
    pat::core::ByteWriter state;
    scene.world.save_state(state);
    pat::core::ByteReader input(state.data());
    const auto restored = World::load_state(input, {}, &scene.religion);
    REQUIRE(restored.has_value());
    CHECK(input.at_end());
    const auto& loaded = restored.value();
    REQUIRE(loaded.religion_enabled());
    CHECK(loaded.compute_hash() == hash);
    CHECK(loaded.find_dynasty_faith(scene.groom_house) == nullptr);
    CHECK(loaded.dynasty_faith(scene.bride_house) == scene.world.dynasty_faith(scene.bride_house));
    const rel::ChurchFaithPolicy church(loaded);
    CHECK(church.faith_of(scene.groom_house) == "orthodox");
    CHECK(church.faith_of(scene.bride_house) == "old_believers");
    CHECK(church.allows(loaded, scene.groom, scene.bride));
    CHECK(rel::mixed_marriage_penalty(loaded, scene.groom_house, scene.bride_house) == 20);
    CHECK(rel::mixed_marriage_penalty(loaded, scene.bride_house, scene.groom_house) == 20);

    const auto original = evaluate_envoy_match(scene.world, scene.marriage, scene.offer());
    const auto replayed = evaluate_envoy_match(loaded, scene.marriage, scene.offer());
    REQUIRE(original.has_value());
    REQUIRE(replayed.has_value());
    CHECK(original->score(MatchSide::Groom) == replayed->score(MatchSide::Groom));
    CHECK(original->score(MatchSide::Bride) == replayed->score(MatchSide::Bride));
    CHECK(loaded.compute_hash() == hash);
}
