#include "pat/data/content_source.hpp"
#include "pat/game/crisis_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/court/portfolio_rules.hpp"
#include "pat/sim/crisis/agenda_math.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/succession_rules.hpp"

#include <algorithm>
#include <array>
#include <filesystem>

#include "crisis_plot_fixture.hpp"
#include "world_fixture.hpp"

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

TEST_CASE("crisis realm view: stability is the recorded receipt with optional current inputs") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.contrib_x100 = {800, 850, 900, 750, 675, 850, 975, 0, -500};
    realm.target_x100 = {-100, 200, 300, 400, 500, 600, 700, 800, -250};
    realm.stability_x100 = stability_total(f.rules->balance, realm.contrib_x100);
    realm.stability_delta_x100 = 325;
    realm.reason.front() = static_cast<std::uint16_t>(StabilityReason::TaxesHeavy);
    REQUIRE(f.world.set_crisis_realm(realm));

    pat::game::CrisisContext context{strings(), f.world, {}, f.content()};
    const auto economy_rules = economy::EconomyRules::defaults();
    const auto succession = SuccessionRules::defaults();
    context.rules.economy = &economy_rules;
    const auto before = f.world.compute_hash();
    const auto receipt = pat::game::build_realm_state_view(context);
    REQUIRE(receipt.available);
    CHECK(receipt.stability_x100 == realm.stability_x100);
    CHECK(receipt.delta_month_x100 == realm.stability_delta_x100);
    CHECK(receipt.base_x100 == f.rules->balance.stability_base * 100);
    CHECK(receipt.legacy_x100 == realm.contrib_x100[kLegacySlot]);
    CHECK(receipt.clamp_x100 < 0);
    CHECK(receipt.components.front().reason ==
          context.loc.format(stability_reason_key(StabilityReason::TaxesHeavy)));
    CHECK_FALSE(receipt.stability.terms.empty());
    const auto weights = f.rules->component_weights();
    auto sum = receipt.base_x100 + receipt.legacy_x100 + receipt.clamp_x100;
    for (std::size_t i = 0; i < receipt.components.size(); ++i) {
        const auto& row = receipt.components[i];
        sum += row.contribution_x100;
        CHECK(row.contribution_x100 == realm.contrib_x100[i]);
        CHECK(row.target_x100 == realm.target_x100[i]);
        CHECK(row.weight_pm == weights[i]);
        CHECK_FALSE(row.input_x100.has_value());
    }
    CHECK(sum == receipt.stability_x100);

    context.rules.succession = &succession;
    const auto aggregates =
        collect_realm_aggregates(f.world, *f.rules, economy_rules, succession, nullptr, context.rules.court);
    const auto projection = calculate_stability(realm, *f.rules, aggregates);
    REQUIRE(projection.stability_x100 != receipt.stability_x100);
    REQUIRE(projection.reason.front() != realm.reason.front());
    const auto detailed = pat::game::build_realm_state_view(context);
    CHECK(detailed.stability == receipt.stability);
    CHECK(detailed.components.front().reason == receipt.components.front().reason);
    for (std::size_t i = 0; i < detailed.components.size(); ++i) {
        CHECK(detailed.components[i].input_x100 == projection.input_x100[i]);
        CHECK_FALSE(detailed.components[i].input.terms.empty());
    }
    CHECK(f.world.compute_hash() == before);
}

TEST_CASE("crisis realm view: phase conditions follow the current realm and threshold boundaries") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    auto& balance = f.rules->balance;
    balance.phases_p3_split_court = balance.components_court_base;
    realm.stability_x100 = balance.phases_p3_enter * 100;
    realm.max_phase = kCoupWindowPhase;
    realm.phase = 2;
    realm.phase_since = kStart - 12;
    realm.illness = Illness::Unwell;
    realm.illness_since = kStart;
    realm.protect_until = kStart + 1;
    REQUIRE(f.world.set_crisis_realm(realm));

    const pat::game::CrisisContext context{strings(), f.world, {}, f.content()};
    auto view = pat::game::build_realm_state_view(context);
    CHECK(view.phase == realm.phase);
    CHECK(view.max_phase == realm.max_phase);
    CHECK(view.days_in_phase == 12);
    CHECK_FALSE(view.window_open);
    CHECK_FALSE(view.conditions[0].met);
    CHECK_FALSE(view.conditions[1].met);
    CHECK_FALSE(view.conditions[2].met);
    CHECK_FALSE(view.conditions[3].met);
    CHECK(view.conditions[4].met);
    CHECK(view.protected_now == f.world.mortality_shielded(realm.emperor, kStart));
    CHECK(view.protected_until == pat::game::format_date(context.loc, realm.protect_until));

    ++balance.components_court_base;
    --realm.stability_x100;
    realm.phase = kCoupWindowPhase;
    realm.flags = kRealmSovereignAway;
    realm.illness = Illness::Grave;
    realm.protect_until = kStart;
    REQUIRE(f.world.set_crisis_realm(realm));
    view = pat::game::build_realm_state_view(context);
    CHECK(view.window_open);
    CHECK(view.conditions[0].met);
    CHECK(view.conditions[1].met);
    CHECK_FALSE(view.conditions[2].met);
    CHECK(view.conditions[3].met);
    CHECK_FALSE(view.conditions[4].met);
    CHECK_FALSE(view.protected_now);

    realm.emperor = {};
    realm.reign_start = kNoDate;
    realm.interregnum_since = kStart;
    realm.interregnum_until = kStart + 80;
    realm.interregnum_reason = InterregnumReason::Contested;
    realm.flags = 0;
    realm.illness = Illness::Healthy;
    realm.illness_since = kNoDate;
    realm.protect_until = kNoDate;
    REQUIRE(f.world.set_crisis_realm(realm));
    view = pat::game::build_realm_state_view(context);
    CHECK(view.conditions[2].met);
}

TEST_CASE("crisis realm view: only the active viewer receives personal suspicion") {
    Fixture f;
    pat::test::start_game(f.world, kPlayer);
    REQUIRE(f.world.set_crisis_suspicion({kOrganizer, 6000, 2, kStart}));
    pat::game::CrisisContext context{strings(), f.world, kPlayer, f.content()};
    auto view = pat::game::build_realm_state_view(context);
    REQUIRE(view.my_suspicion.has_value());
    CHECK(view.my_suspicion->value_x100 == 0);
    CHECK(view.my_suspicion->band == 0);
    CHECK_FALSE(view.my_suspicion->monthly_delta_x100.has_value());
    CHECK(view.my_suspicion->monthly.terms.empty());

    const auto suspicion = suspicion_after(f.world, kPlayer, 4125, f.rules->balance).row;
    REQUIRE(f.world.set_crisis_suspicion(suspicion));
    const auto portfolios = PortfolioRules::defaults();
    context.portfolios = &portfolios;
    view = pat::game::build_realm_state_view(context);
    REQUIRE(view.my_suspicion.has_value());
    CHECK(view.my_suspicion->value_x100 == suspicion.value_x100);
    CHECK(view.my_suspicion->band == suspicion.band);
    const auto delta = monthly_suspicion(f.world, kPlayer, *f.rules, context.rules.court, portfolios);
    CHECK(view.my_suspicion->monthly_delta_x100 == delta);
    CHECK_FALSE(view.my_suspicion->monthly.terms.empty());

    context.viewer = {};
    view = pat::game::build_realm_state_view(context);
    CHECK(view.available);
    CHECK_FALSE(view.my_suspicion.has_value());
    context.viewer = kOrganizer;
    CHECK_FALSE(pat::game::build_realm_state_view(context).my_suspicion.has_value());
}

TEST_CASE("crisis realm view: agenda shows recorded status and deterministic factors") {
    Fixture f;
    REQUIRE(f.world.set_crisis_suspicion({kOrganizer, 6000, 2, kStart}));
    auto realm = f.world.crisis().realm;
    realm.agenda_date = kStart;
    realm.agenda_noise_pm = 2;
    realm.agenda[1] = {static_cast<std::uint8_t>(ProjectKind::War), 2, date_plus_months(kStart, -3), 0};
    REQUIRE(f.world.set_crisis_realm(realm));

    const pat::game::CrisisContext context{strings(), f.world, kPlayer, f.content()};
    const auto raised = pat::game::build_realm_state_view(context);
    CHECK(raised.agenda[0].assigned);
    CHECK(raised.agenda[0].level == realm.agenda[1].level);
    CHECK(raised.agenda[0].months == 3);
    CHECK(raised.agenda[0].upkeep_kop == project_upkeep(*f.rules, ProjectKind::War, realm.agenda[1].level));
    CHECK_FALSE(raised.agenda[1].assigned);

    realm.agenda_noise_pm = -3;
    REQUIRE(f.world.set_crisis_realm(realm));
    const auto lowered = pat::game::build_realm_state_view(context);
    std::array<economy::Breakdown, kProjectCount> causes;
    (void)calculate_agenda(f.world, *f.rules, 0, &causes);
    for (std::size_t i = 0; i < 2; ++i) {
        auto expected = pat::game::crisis_explanation(context.loc, causes[i]);
        expected.note = context.loc.format("ui.crisis.realm.baseline");
        auto* noise = pat::game::explanation_term(expected, causes[i], causes[i].find(16503));
        REQUIRE(noise != nullptr);
        noise->value.clear();
        noise->note = context.loc.format("ui.crisis.realm.raises");
        CHECK(raised.agenda[i].factors == expected);
        noise->note = context.loc.format("ui.crisis.realm.lowers");
        CHECK(lowered.agenda[i].factors == expected);
    }
    const auto& purges = raised.agenda.back().factors;
    CHECK(purges.value.empty());
    const auto need_label = context.loc.format(term_key(16501));
    for (const auto& term : purges.terms) {
        if (term.label == need_label)
            CHECK(term.value.empty());
    }
}

TEST_CASE("crisis stability map: recorded stability and bound province palette") {
    Fixture f;
    const auto empty = f.world.create_province(core::StringId(10), kCrown, core::Fixed32::zero());
    const auto populated = f.world.create_province(core::StringId(11), kPlayer, core::Fixed32::from_int(1));
    const std::array<ProvinceId, 4> mapping{{{}, populated, empty, {}}};
    pat::game::CrisisContext context{strings(), f.world, kPlayer, f.content()};
    const auto before = f.world.compute_hash();
    const auto view = pat::game::build_stability_map_view(context, 4, mapping);
    REQUIRE(view.available);
    const auto& realm = f.world.crisis().realm;
    CHECK(view.stability_x100 == realm.stability_x100);
    CHECK(view.band_name == context.loc.format(band_key(realm.band)));
    CHECK(view.colours == pat::game::unrest_palette(f.world, 4, mapping));
    REQUIRE(view.colours.size() == 5);
    CHECK(view.colours[1] != view.colours[2]);
    CHECK(f.world.compute_hash() == before);

    context.rules.crisis = nullptr;
    CHECK_FALSE(pat::game::build_realm_state_view(context).available);
    CHECK_FALSE(pat::game::build_stability_map_view(context, 4, mapping).available);
    context.rules = f.content();
    REQUIRE(f.world.remove_crisis_claim(f.candidate));
    REQUIRE(f.world.set_crisis_realm({}));
    CHECK_FALSE(pat::game::build_realm_state_view(context).available);
    CHECK_FALSE(pat::game::build_stability_map_view(context, 4, mapping).available);
}

TEST_CASE("crisis bulletin: only a player's urgent news offers to read the entire visible prefix") {
    Fixture f;
    pat::test::start_game(f.world, kPlayer);
    const events::EventSet set;
    pat::game::CrisisContext context{strings(), f.world, kPlayer, f.content()};
    context.names.events = &set;
    events::JournalEntry message;
    message.date = kStart;
    message.kind = events::JournalKind::Notify;
    message.key = events::event_key("journal.emperor_grave");
    message.urgency = static_cast<std::uint8_t>(events::Urgency::Critical);
    message.recipient = kOrganizer;
    const auto foreign = f.world.append_event_journal(message);
    REQUIRE(foreign.has_value());
    CHECK(pat::game::build_crisis_bulletin(context).rows.empty());
    message.recipient = kPlayer;
    message.kind = events::JournalKind::Rumor;
    REQUIRE(f.world.append_event_journal(message).has_value());
    CHECK(pat::game::build_crisis_bulletin(context).rows.empty());
    message.kind = events::JournalKind::Notify;
    message.key = events::event_key("chronicle.crisis.window");
    REQUIRE(f.world.append_event_journal(message).has_value());
    message.urgency = static_cast<std::uint8_t>(events::Urgency::Info);
    message.key = events::event_key("chronicle.crisis.calm");
    const auto newest = f.world.append_event_journal(message);
    REQUIRE(newest.has_value());
    const auto bulletin = pat::game::build_crisis_bulletin(context);
    REQUIRE(bulletin.rows.size() == 3);
    CHECK(bulletin.through == *newest);
    CHECK(bulletin.rows.front().critical);
    CHECK(bulletin.rows.front().text == context.loc.format("chronicle.crisis.window"));
    CHECK_FALSE(bulletin.rows[1].critical);
    CHECK_FALSE(bulletin.rows.back().critical);
    CHECK(bulletin.rows.back().text == context.loc.format("chronicle.crisis.calm"));
    context.viewer = kOrganizer;
    CHECK(pat::game::build_crisis_bulletin(context).rows.empty());
    context.viewer = kPlayer;
    ui::CrisisRequest read;
    read.action = ui::CrisisAction::Acknowledge;
    read.sequence = bulletin.through;
    const auto order = pat::game::crisis_order(context, read);
    REQUIRE(order.has_value());
    REQUIRE(f.execute({*order}).applied == 1);
    CHECK_FALSE(events::autopause_pending(f.world));
    CHECK(pat::game::build_crisis_bulletin(context).rows.empty());
    // Another house's entries are private even when the player acknowledges the whole prefix.
    CHECK(events::player_journal(f.world, kOrganizer).empty());
    const auto& journal = f.world.event_state().journal;
    const auto untouched = std::ranges::find(journal, *foreign, &events::JournalEntry::seq);
    REQUIRE(untouched != journal.end());
    CHECK(untouched->recipient == kOrganizer);
    CHECK_FALSE(untouched->read());
    CHECK(events::player_journal(f.world, kPlayer, {.unread_only = true}).empty());
}
