#include "pat/game/action_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/relations_commands.hpp"

#include <array>
#include <filesystem>

#include "marriage_test_fixture.hpp"
#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::game;
using namespace pat::sim;

struct EnvoyScene : pat::test::marriage::Scene {
    MarriageRules rules = MarriageRules::defaults();
    CommandContent content{.marriage = &rules};
    Command envoy{groom_house, cmd::SendMarriageEnvoy{groom, bride, 1}};

    EnvoyScene() {
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
        REQUIRE(world.enable_economy());
    }
};

}  // namespace

TEST_CASE("action view: family actions share the exact refusal wording and ignore unknown codes") {
    const auto& loc = pat::test::ui_localizer();
    CHECK(feud_denial_key(FeudDenial::None).empty());
    CHECK(feud_denial_key(static_cast<FeudDenial>(255)).empty());
    for (const auto type : {CommandType::MediateFeud, CommandType::GiftToMember}) {
        CommandError error{
            Rejection::InvalidState, "", static_cast<std::uint16_t>(FeudDenial::NotEnoughInfluence)};
        CHECK(command_rejection_explanation(loc, type, error).label ==
              loc.format("relations.denial.not_enough_influence"));
        error.code += 256;
        CHECK(command_rejection_explanation(loc, type, error).label == loc.format("ui.reason.invalid_state"));
    }
}

TEST_CASE("action view: command refusals use localized reasons and keep an authoritative retry date") {
    const auto& loc = pat::test::ui_localizer();
    const auto retry_on = Date::from_ymd(1703, 5, 23);
    const auto collision = static_cast<std::uint16_t>(MarriageDenial::InsufficientFunds);
    const std::array reasons{
        std::pair{Rejection::None, "ui.reason.unavailable"},
        std::pair{Rejection::UnknownEntity, "ui.reason.unknown_entity"},
        std::pair{Rejection::NotAuthorized, "ui.reason.not_authorized"},
        std::pair{Rejection::InvalidArgument, "ui.reason.invalid_argument"},
        std::pair{Rejection::InvalidState, "ui.reason.invalid_state"},
    };
    for (const auto& [rejection, key] : reasons) {
        const auto reason = command_rejection_explanation(
            loc, CommandType::AdjustRelation, {rejection, "internal diagnostic", collision, retry_on});
        CHECK(reason.tone == ui::TipTone::Warning);
        CHECK(reason.label == loc.format(key));
        CHECK(reason.label.find("internal diagnostic") == std::string::npos);
        REQUIRE(reason.lines.size() == 1);
        CHECK(reason.lines.front() ==
              loc.format("ui.reason.retry_on", {loc::Arg("date", format_date(loc, retry_on))}));
    }
}

TEST_CASE("action view: envoy denials preserve the domain reason and the supplied cost terms") {
    EnvoyScene scene;
    const auto& loc = pat::test::ui_localizer();
    const auto payer = economy::AccountRef::of(scene.groom_house);
    const auto cost = envoy_cost(scene.rules, true);
    REQUIRE(scene.world.set_initial_treasury(payer, cost - 1));
    const auto verdict = validate(scene.world, scene.envoy, scene.content);
    REQUIRE_FALSE(verdict.has_value());

    const auto type = type_of(scene.envoy);
    const auto reason = command_rejection_explanation(loc, type, verdict.error());
    CHECK(reason.label == loc.format("marriage.denial.insufficient_funds"));
    CHECK(reason.lines.empty());

    const std::array parts{CostPart{loc.format("marriage.envoy.total"), cost}};
    const auto shortage = shortage_explanation(loc, parts, scene.world.treasury(payer));
    CHECK(command_rejection_explanation(loc, type, verdict.error(), &shortage) == shortage);

    const auto absent = scene.world.family().next_negotiation_id;
    const Command reply{scene.bride_house, cmd::RespondMarriage{absent}};
    const Command withdrawal{scene.groom_house, cmd::WithdrawMarriageEnvoy{absent}};
    for (const Command* action : {&withdrawal, &reply}) {
        const auto missing = validate(scene.world, *action, scene.content);
        REQUIRE_FALSE(missing.has_value());
        CHECK(command_rejection_explanation(loc, type_of(*action), missing.error(), &shortage).label ==
              loc.format("marriage.denial.negotiation_not_found"));
    }
}

TEST_CASE("action view: envoy receipt uses the posted payment and a matching pending negotiation") {
    EnvoyScene scene;
    const auto& loc = pat::test::ui_localizer();
    const auto payer = economy::AccountRef::of(scene.groom_house);
    const auto cost = envoy_cost(scene.rules, true);
    constexpr economy::Kopecks remaining = 92453;
    REQUIRE(scene.world.set_initial_treasury(payer, cost + remaining));

    const auto id = scene.world.family().next_negotiation_id;
    CHECK_FALSE(marriage_envoy_receipt(loc, scene.world, scene.envoy, id).has_value());
    REQUIRE(validate(scene.world, scene.envoy, scene.content).has_value());
    apply(scene.world, scene.envoy, scene.content);
    const auto* row = scene.world.find_family_negotiation(id);
    REQUIRE(row != nullptr);
    const auto account = scene.world.resolve_account(payer);
    REQUIRE(account.has_value());
    CHECK(scene.world.economy().accounts.open_line(*account, economy::LedgerCode::MarriageEnvoy) == -cost);
    CHECK(row->cost_kop == cost);
    CHECK(scene.world.treasury(payer) == remaining);
    CHECK_FALSE(scene.world.characters().spouse[scene.groom.index()].valid());

    const auto receipt = marriage_envoy_receipt(loc, scene.world, scene.envoy, id);
    REQUIRE(receipt.has_value());
    CHECK(receipt->title == loc.format("ui.action.envoy.sent"));
    CHECK(receipt->summary.find(character_display_name(scene.world, scene.groom)) != std::string::npos);
    CHECK(receipt->summary.find(character_display_name(scene.world, scene.bride)) != std::string::npos);
    CHECK(receipt->money.find(format_money(loc, cost)) != std::string::npos);
    CHECK(receipt->money.find(format_money(loc, remaining)) != std::string::npos);
    CHECK(receipt->detail == loc.format("marriage.negotiation.pending"));

    const Command different{scene.bride_house, scene.envoy.payload};
    CHECK_FALSE(marriage_envoy_receipt(loc, scene.world, different, id).has_value());
    const Command invalid_actor{DynastyId{}, scene.envoy.payload};
    CHECK_FALSE(marriage_envoy_receipt(loc, scene.world, invalid_actor, id).has_value());
    CHECK_FALSE(
        marriage_envoy_receipt(loc, scene.world, scene.envoy, scene.world.family().next_negotiation_id)
            .has_value());
    const Command withdrawal{scene.groom_house, cmd::WithdrawMarriageEnvoy{id}};
    REQUIRE(validate(scene.world, withdrawal, scene.content).has_value());
    apply(scene.world, withdrawal, scene.content);
    CHECK_FALSE(marriage_envoy_receipt(loc, scene.world, scene.envoy, id).has_value());
}

TEST_CASE("action view: an envoy naming the bride first receives a receipt for the recorded couple") {
    EnvoyScene scene;
    const auto& loc = pat::test::ui_localizer();
    const auto payer = economy::AccountRef::of(scene.groom_house);
    REQUIRE(scene.world.set_initial_treasury(payer, envoy_cost(scene.rules, true)));
    const Command reversed{scene.groom_house, cmd::SendMarriageEnvoy{scene.bride, scene.groom, 1}};
    const auto id = scene.world.family().next_negotiation_id;
    REQUIRE(validate(scene.world, reversed, scene.content).has_value());
    apply(scene.world, reversed, scene.content);

    const auto* row = scene.world.find_family_negotiation(id);
    REQUIRE(row != nullptr);
    CHECK(row->groom == scene.groom);
    CHECK(row->bride == scene.bride);
    const auto receipt = marriage_envoy_receipt(loc, scene.world, reversed, id);
    REQUIRE(receipt.has_value());
    CHECK(receipt->summary ==
          loc.format("ui.action.envoy.couple",
                     {loc::Arg("groom", character_display_name(scene.world, scene.groom)),
                      loc::Arg("bride", character_display_name(scene.world, scene.bride))}));
}

TEST_CASE("action view: English teaser localization covers envoy feedback") {
    EnvoyScene scene;
    const std::filesystem::path data_path{PATRIARCH_DATA_DIR};
    data::DirectorySource base(data_path);
    data::DirectorySource teaser(data_path.parent_path() / "apps" / "spike" / "teaser-data");
    const data::ContentSource* roots[] = {&base, &teaser};
    auto localization = loc::load_localization(roots, {.chain = {"en", "ru"}});
    REQUIRE(localization.ok());
    const auto& loc = localization.localizer;

    const auto denied = validate(scene.world, scene.envoy, scene.content);
    REQUIRE_FALSE(denied.has_value());
    CHECK(command_rejection_explanation(loc, type_of(scene.envoy), denied.error()).label ==
          "Insufficient funds");
    const auto cost = envoy_cost(scene.rules, true);
    REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::of(scene.groom_house), cost + 55));
    const auto id = scene.world.family().next_negotiation_id;
    REQUIRE(validate(scene.world, scene.envoy, scene.content).has_value());
    apply(scene.world, scene.envoy, scene.content);
    const auto receipt = marriage_envoy_receipt(loc, scene.world, scene.envoy, id);
    REQUIRE(receipt.has_value());
    CHECK(receipt->title == "Envoy sent");
    CHECK(receipt->money.find("0.55") != std::string::npos);
    CHECK(receipt->detail == "Awaiting a reply");
}
