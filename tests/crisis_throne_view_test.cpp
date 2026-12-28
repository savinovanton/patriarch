#include "pat/data/content_source.hpp"
#include "pat/game/crisis_throne.hpp"
#include "pat/game/house_succession.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/crisis/throne.hpp"

#include <algorithm>
#include <filesystem>

#include "crisis_plot_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::test::crisis_plot;

const loc::Localizer& strings() {
    static const data::DirectorySource source{std::filesystem::path(PATRIARCH_DATA_DIR)};
    static const auto loaded = loc::load_localization(source);
    REQUIRE(loaded.ok());
    return loaded.localizer;
}

}  // namespace

TEST_CASE("crisis throne view: reigning, appointed heir and vacancy") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.authority_x100 = 6025;
    REQUIRE(f.world.set_crisis_realm(realm));
    f.world.set_character_health(realm.emperor, core::Fixed32::from_int(78));
    f.world.set_dynasty_succession_law(kCrown, SuccessionLaw::Appointment);
    REQUIRE(
        f.world.set_family_succession({.dynasty = kCrown, .designated_heir = f.candidate, .guardian = {}}));

    const auto& loc = strings();
    pat::game::CrisisContext context{loc, f.world, {}, f.content()};
    context.capital = "Москва";
    const auto before = f.world.compute_hash();
    const auto reigning = pat::game::build_throne_view(context);
    REQUIRE(reigning.available);
    const auto* sovereign = std::get_if<ui::ThroneReigning>(&reigning.state);
    REQUIRE(sovereign != nullptr);
    CHECK(sovereign->emperor.id == pat::game::family_id(f.world, realm.emperor));
    CHECK(sovereign->city == context.capital);
    CHECK(sovereign->since == pat::game::format_date(loc, realm.reign_start));
    CHECK(sovereign->health_x100 == 7800);
    CHECK(sovereign->authority_x100 == 6025);
    REQUIRE(reigning.heir.has_value());
    CHECK(reigning.heir->character.id == pat::game::family_id(f.world, f.candidate));
    CHECK(reigning.heir->designated);
    CHECK(reigning.heir->reason == loc.format(pat::game::succession_reason_key(HeirReason::Appointed)));
    CHECK(reigning.law == loc.format(pat::game::succession_law_key(SuccessionLaw::Appointment)));
    CHECK(reigning.press_claims.empty());
    REQUIRE(reigning.claimants.size() == 1);
    CHECK_FALSE(reigning.claimants.front().support.has_value());
    CHECK(f.world.compute_hash() == before);

    realm.emperor = {};
    realm.reign_start = kNoDate;
    realm.phase = realm.max_phase = kCoupWindowPhase;
    realm.interregnum_since = kStart - 10;
    realm.interregnum_until = kStart + 80;
    realm.interregnum_reason = InterregnumReason::Contested;
    REQUIRE(f.world.set_crisis_realm(realm));
    const auto vacant = pat::game::build_throne_view(context);
    const auto* interregnum = std::get_if<ui::ThroneVacant>(&vacant.state);
    REQUIRE(interregnum != nullptr);
    CHECK(interregnum->since == pat::game::format_date(loc, realm.interregnum_since));
    CHECK(interregnum->until == pat::game::format_date(loc, realm.interregnum_until));
    CHECK(interregnum->days_elapsed == 10);
    CHECK(interregnum->days_left == 80);
    CHECK(interregnum->reason == loc.format("ui.crisis.throne.vacancy.contested"));
    CHECK_FALSE(interregnum->note.empty());

    context.rules.crisis = nullptr;
    CHECK_FALSE(pat::game::build_throne_view(context).available);
    context.rules = f.content();
    REQUIRE(f.world.remove_crisis_claim(f.candidate));
    REQUIRE(f.world.set_crisis_realm({}));
    CHECK_FALSE(pat::game::build_throne_view(context).available);
}

TEST_CASE("crisis throne view: ranking and grouped scores come from the claim calculation") {
    Fixture f;
    const auto rival = f.head(kOrganizer);
    REQUIRE(f.world.set_crisis_claim({rival, kOrganizer, ClaimBasis::Force, kStart}));
    f.rules->claims.blood.front() = 100;
    const pat::game::CrisisContext context{strings(), f.world, {}, f.content()};
    const auto view = pat::game::build_throne_view(context);
    REQUIRE(view.claimants.size() == 2);
    CHECK(view.claimants[0].character.id == pat::game::family_id(f.world, f.candidate));
    CHECK(view.claimants[1].character.id == pat::game::family_id(f.world, rival));
    CHECK(view.claimants[0].strength_x100 == 10000);
    CHECK(view.claimants[0].groups.back().contribution_x100 < 0);

    const auto predecessor = throne_predecessor(f.world);
    for (const auto& claimant : view.claimants) {
        const sim::CharacterId id{claimant.character.id.value()};
        const auto strength = claim_strength(f.world, id, predecessor, context.rules);
        CHECK(claimant.strength_x100 == strength.strength_x100);
        std::int32_t sum = 0;
        for (const auto& group : claimant.groups) {
            sum += group.contribution_x100;
            CHECK_FALSE(group.label.empty());
            CHECK_FALSE(group.value.empty());
        }
        CHECK(sum == claimant.strength_x100);
        CHECK(claimant.explanation == pat::game::claim_explanation(context.loc, f.world, id, context.rules));
        CHECK_FALSE(claimant.explanation.terms.empty());
    }
}

TEST_CASE("crisis throne view: claim and support controls follow the current snapshot") {
    Fixture f;
    const auto& loc = strings();
    pat::game::CrisisContext context{loc, f.world, kPlayer, f.content()};
    auto view = pat::game::build_throne_view(context);
    REQUIRE(view.claimants.size() == 1);
    REQUIRE(view.claimants.front().support.has_value());
    CHECK_FALSE(view.claimants.front().withdraw.has_value());
    CHECK(view.claimants.front().support->enabled);
    const auto support_request = view.claimants.front().support->request;
    const auto support = pat::game::crisis_order(context, support_request);
    REQUIRE(support.has_value());
    REQUIRE(f.execute({*support}).applied == 1);

    view = pat::game::build_throne_view(context);
    REQUIRE(view.claimants.size() == 1);
    const auto& claimant = view.claimants.front();
    CHECK(claimant.is_my_support);
    CHECK_FALSE(claimant.support_note.empty());
    REQUIRE(claimant.supporters.size() == 1);
    CHECK(claimant.supporters.front().house == ui::CrisisHouseId(kPlayer.value()));
    REQUIRE(claimant.support.has_value());
    CHECK_FALSE(claimant.support->enabled);
    REQUIRE(claimant.remove_support.has_value());
    CHECK(claimant.remove_support->enabled);

    context.viewer = kCrown;
    view = pat::game::build_throne_view(context);
    REQUIRE(view.claimants.size() == 1);
    REQUIRE(view.claimants.front().withdraw.has_value());
    const auto withdraw = pat::game::crisis_order(context, view.claimants.front().withdraw->request);
    REQUIRE(withdraw.has_value());
    REQUIRE(f.execute({*withdraw}).applied == 1);

    view = pat::game::build_throne_view(context);
    CHECK(view.claimants.empty());
    CHECK(f.world.find_crisis_claim_support(kPlayer) == nullptr);
    const auto id = pat::game::family_id(f.world, f.candidate);
    const auto press =
        std::ranges::find_if(view.press_claims, [id](const auto& row) { return row.character.id == id; });
    REQUIRE(press != view.press_claims.end());
    const auto request = press->options.front().control.request;
    CHECK(request.action == ui::CrisisAction::PressClaim);
    CHECK(request.kind == static_cast<std::uint8_t>(ClaimBasis::Blood));
    CHECK_FALSE(press->options.front().control.enabled);
    CHECK_FALSE(press->options.front().control.reason.empty());
    CHECK_FALSE(pat::game::crisis_order(context, request).has_value());

    auto realm = f.world.crisis().realm;
    realm.phase = realm.max_phase = 1;
    REQUIRE(f.world.set_crisis_realm(realm));
    view = pat::game::build_throne_view(context);
    const auto reopened =
        std::ranges::find_if(view.press_claims, [id](const auto& row) { return row.character.id == id; });
    REQUIRE(reopened != view.press_claims.end());
    CHECK(reopened->options.front().control.enabled);
    CHECK(pat::game::crisis_order(context, request).has_value());

    context.viewer = kPlayer;
    CHECK_FALSE(pat::game::crisis_order(context, support_request).has_value());
    // Older snapshots can contain support for a nominee who has no active claim.
    REQUIRE(f.world.set_crisis_claim_support({kPlayer, f.candidate, kStart}, true));
    view = pat::game::build_throne_view(context);
    REQUIRE(view.stale_support.has_value());
    CHECK(view.stale_support->character.id == id);
    const auto remove = pat::game::crisis_order(context, view.stale_support->remove.request);
    REQUIRE(remove.has_value());
    REQUIRE(f.execute({*remove}).applied == 1);
    CHECK_FALSE(pat::game::build_throne_view(context).stale_support.has_value());
}
