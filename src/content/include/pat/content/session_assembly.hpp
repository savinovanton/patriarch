#pragma once

#include "pat/content/m1_scenario.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/demography.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/traits.hpp"
#include "pat/sim/world.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// One assembly of a game session (E13-T07, #372; the shared piece of E30-T10): the systems, the rules and
// the content checks that a Simulation needs, whether it starts a new game, loads a save or runs under
// a tool. simcli and game::load_game both go through here, so "Load" and "New game" cannot drift apart
// (docs/dev/save-format.md 2.4 step 9). Pure data plus functions: no platform, no graphics.

namespace pat::sim {
struct PortfolioRules;
}

namespace pat::sim::game {
struct FoundingRules;
}

namespace pat::content {

struct ScenarioDefinition;
struct ScenarioPeopleSetup;
struct CampaignRules;
struct ScenarioGoalPreset;
namespace detail {
struct CampaignArmy;
}

/// A preset key can differ from its type. Both the offer list and the selected goals use the same mapping.
[[nodiscard]] std::optional<sim::game::Goal> resolve_goal_preset(const ScenarioGoalPreset& preset);

/// What a session is made of besides the World: the loaded content set. Content, not state: nothing here
/// is saved or hashed except content_hash, which a save carries and a load compares.
struct SessionContent {
    /// True for loaded M1 content, which carries an economy rules hash.
    bool has_content = false;
    /// A named roster can carry a player and goal presets without the M1 economy.
    bool roster_goals = false;
    bool dynasty_systems = false;
    bool dynasty_scenario_systems = false;
    bool succession_scenario_systems = false;
    std::string_view succession_scenario_key;
    sim::DemographyRules demography = sim::kDefaultDemography;
    std::shared_ptr<const sim::TraitCatalog> traits;
    std::shared_ptr<const sim::economy::EconomyRules> economy_rules;
    std::shared_ptr<const sim::CourtRules> court_rules = {};
    std::shared_ptr<const sim::religion::ReligionRules> religion_rules = {};
    std::shared_ptr<const sim::EmperorSource> emperor_source = {};
    std::shared_ptr<const sim::MarriageRules> marriage_rules;
    std::shared_ptr<const CampaignRules> campaign = {};
    /// Explicitly bound military content for an opt-in campaign; older profiles keep this empty.
    std::shared_ptr<const detail::CampaignArmy> army = {};
    sim::game::GameRules game_rules = {};
    std::vector<sim::DynastyId> scored = {};
    sim::SuccessionRules succession = sim::SuccessionRules::defaults();
    std::uint64_t replay_id = 0;     ///< the scenario id of replays
    std::uint64_t content_hash = 0;  ///< simulation compatibility hash of the set; 0 = none (demo)

    /// Exact M1 profiles in release order, newest to oldest. Each immutable predecessor
    /// omits one addition (opening defaults, war, collateral households or the campaign revenue rule).
    std::shared_ptr<const SessionContent> legacy_campaign = {};
    [[nodiscard]] std::shared_ptr<const SessionContent> previous_campaign_for(
        std::uint64_t recorded,
        std::uint64_t SessionContent::* identity = &SessionContent::content_hash) const noexcept;

    [[nodiscard]] const sim::game::FoundingRules* founding_rules() const;
    [[nodiscard]] const sim::PortfolioRules* campaign_portfolios() const;

    /// The demo scenario: replay id sim::demo::kScenarioId, no content.
    [[nodiscard]] static SessionContent demo();
    /// A dynasty-mode session with the default rules and no content set.
    [[nodiscard]] static SessionContent dynasty();
    /// The versioned family scenario with negotiation, weddings, regency and succession.
    [[nodiscard]] static SessionContent dynasty_v1();
    /// Fresh observer session for E7-T19 with the E8 systems. Never used to record or resume a game.
    [[nodiscard]] static SessionContent dynasty_calibration(const sim::DemographyRules& rules);
    /// The family fixture with the appointment succession rules.
    [[nodiscard]] static SessionContent succession_v1();
    /// The short succession fixture with player envoys and monthly AI matchmaking.
    [[nodiscard]] static SessionContent succession_v2();
    /// The short succession fixture with house treasuries and active house relations.
    [[nodiscard]] static SessionContent succession_v3();
    /// Returns the precise short-scenario version carried by a save.
    [[nodiscard]] static std::optional<SessionContent> for_succession_scenario(std::string_view scenario_key);
    /// The content of a loaded M1 scenario (copies the shared pointers and the rules, not the World).
    [[nodiscard]] static SessionContent from_scenario(const M1Scenario& scenario);
    /// Copies session metadata and shared ownership from reusable M1 definitions and a fresh world.
    [[nodiscard]] static SessionContent from_m1_world(const M1Definitions& definitions,
                                                      const M1World& initial);

    /// Session rules for a populated manifest, with or without a player. The caller binds the score roster on
    /// player selection.
    [[nodiscard]] static SessionContent from_roster(const ScenarioDefinition& definition,
                                                    const ScenarioPeopleSetup& setup);

    /// Resolve manifest references against the same house IDs used to build the world.
    /// A player outside the list is included by game.score at the time of the snapshot.
    [[nodiscard]] bool bind_score_roster(const ScenarioDefinition& definition,
                                         const ScenarioPeopleSetup& setup);

    /// The succession fixture and other sessions require distinct scenario keys.
    [[nodiscard]] bool matches_succession_scenario(std::string_view scenario_key) const;

    /// M1 runs the full economy. The later succession fixture keeps a house ledger only.
    [[nodiscard]] bool supports_economy_state() const;

    /// A missing tag predates the separate check. All other content checks still apply.
    [[nodiscard]] bool matches_crisis_hash(std::uint64_t saved) const noexcept;
    /// Key 24 is required only for the military profile. Civilian saves predate it.
    [[nodiscard]] bool matches_army_hash(std::uint64_t saved) const noexcept;
    /// An unknown civilian profile gets the general content error, not a missing military key.
    [[nodiscard]] bool army_hash_conflict(std::uint64_t saved_content,
                                          std::uint64_t saved_army) const noexcept;
    /// The installed graph validates military positions and cached routes before session assembly.
    [[nodiscard]] const sim::army::Routes* army_routes() const noexcept;

    /// Why a loaded world does not belong to this content set, empty if it does.
    /// `ignore_hash` is the `--dev` mode: the content hash is not compared.
    [[nodiscard]] std::string save_error(const sim::World& world, bool ignore_hash = false) const;
};

/// Builds a Simulation for `world` with the systems of this content in their fixed order and, for a
/// loaded save, its pending internal commands. Equivalent to starting from `world` and calling
/// restore_state, which is what a load does.
[[nodiscard]] sim::Simulation assemble_session(const SessionContent& content,
                                               sim::World world,
                                               std::vector<sim::Command> pending_internal = {});

}  // namespace pat::content
