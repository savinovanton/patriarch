#include "pat/sim/economy/breakdown.hpp"

#include "pat/sim/ai/utility.hpp"
#include "pat/sim/army/battle_terms.hpp"
#include "pat/sim/army/front_terms.hpp"
#include "pat/sim/army/march_time.hpp"
#include "pat/sim/army/rebel_terms.hpp"
#include "pat/sim/army/siege_terms.hpp"
#include "pat/sim/army/supply_terms.hpp"
#include "pat/sim/army/upkeep_terms.hpp"
#include "pat/sim/game/goal_progress.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/relations_rules.hpp"

#include <algorithm>

namespace pat::sim::economy {

namespace {

// One row per issued term code, ascending by code (checked by a test). Keys are localisation keys.
constexpr auto kTermKeys = std::to_array<TermKey>({
    TermKey{term::kTaxBase, "economy.tax.base"},
    TermKey{term::kTaxPolicy, "economy.tax.policy"},
    TermKey{term::kTaxWealth, "economy.tax.wealth"},
    TermKey{term::kTaxControl, "economy.tax.control"},
    TermKey{term::kTaxLaw, "economy.tax.law"},
    TermKey{term::kTaxLowControl, "economy.tax.low_control"},
    TermKey{term::kTaxAnarchy, "economy.tax.anarchy"},
    TermKey{term::kTaxTotal, "economy.tax.total"},
    TermKey{term::kTaxFaith, "economy.tax.faith"},
    TermKey{term::kTaxLeak, "economy.tax.leak"},
    TermKey{term::kTaxCrownShare, "economy.tax.crown_share"},

    TermKey{term::kMoodBase, "economy.mood.base"},
    TermKey{term::kMoodTaxPressure, "economy.mood.tax_pressure"},
    TermKey{term::kMoodRecruitPressure, "economy.mood.recruit_pressure"},
    TermKey{term::kMoodCoercion, "economy.mood.coercion"},
    TermKey{term::kMoodReligion, "economy.mood.religion"},
    TermKey{term::kMoodWealth, "economy.mood.wealth"},
    TermKey{term::kMoodAdministrator, "economy.mood.administrator"},
    TermKey{term::kMoodEvents, "economy.mood.events"},
    TermKey{term::kMoodStep, "economy.mood.step"},
    TermKey{term::kMoodTarget, "economy.mood.target"},
    TermKey{term::kMoodLimit, "economy.mood.limit"},

    TermKey{term::kGrowthBirth, "economy.growth.birth"},
    TermKey{term::kGrowthDeath, "economy.growth.death"},
    TermKey{term::kGrowthWealth, "economy.growth.wealth"},
    TermKey{term::kGrowthModifier, "economy.growth.modifier"},
    TermKey{term::kGrowthCrowding, "economy.growth.crowding"},
    TermKey{term::kGrowthMigration, "economy.growth.migration"},
    TermKey{term::kGrowthFamine, "economy.growth.famine"},
    TermKey{term::kGrowthNet, "economy.growth.net"},

    TermKey{term::kOutputCapacity, "economy.output.capacity"},
    TermKey{term::kOutputLabour, "economy.output.labour"},
    TermKey{term::kOutputBuildings, "economy.output.buildings"},
    TermKey{term::kOutputControl, "economy.output.control"},
    TermKey{term::kOutputLosses, "economy.output.losses"},
    TermKey{term::kOutputHarvest, "economy.output.harvest"},
    TermKey{term::kOutputLabourWorkforce, "economy.output.labour_workforce"},
    TermKey{term::kOutputLabourMood, "economy.output.labour_mood"},
    TermKey{term::kOutputTotal, "economy.output.total"},
    TermKey{term::kOutputValue, "economy.output.value"},
    TermKey{term::kOutputOwnerShare, "economy.output.owner_share"},
    TermKey{term::kOutputIncome, "economy.output.income"},
    TermKey{term::kOutputBuildingsTotal, "economy.output.buildings_total"},
    TermKey{term::kOutputBuildingsBase, "economy.output.buildings_base"},
    TermKey{term::kOutputBuildingsLimit, "economy.output.buildings_limit"},

    TermKey{term::kConsumptionNeed, "economy.consumption.need"},
    TermKey{term::kConsumptionStock, "economy.consumption.stock"},
    TermKey{term::kConsumptionShortage, "economy.consumption.shortage"},
    TermKey{term::kConsumptionOpening, "economy.consumption.opening"},
    TermKey{term::kConsumptionOutput, "economy.consumption.output"},
    TermKey{term::kConsumptionStockCap, "economy.consumption.stock_cap"},
    TermKey{term::kWealthBase, "economy.wealth.base"},
    TermKey{term::kWealthShortage, "economy.wealth.shortage"},
    TermKey{term::kWealthBuildings, "economy.wealth.buildings"},
    TermKey{term::kWealthTarget, "economy.wealth.target"},
    TermKey{term::kWealthFamineTotal, "economy.wealth.famine_total"},
    TermKey{term::kWealthFamineLimit, "economy.wealth.famine_limit"},

    TermKey{term::kControlAdministrator, "economy.control.administrator"},
    TermKey{term::kControlBuildings, "economy.control.buildings"},
    TermKey{term::kControlUnrest, "economy.control.unrest"},
    TermKey{term::kControlBase, "economy.control.base"},
    TermKey{term::kControlTarget, "economy.control.target"},
    TermKey{term::kControlLimit, "economy.control.limit"},
    TermKey{term::kControlBuildingsTotal, "economy.control.buildings_total"},
    TermKey{term::kControlSteward, "economy.control.steward"},
    TermKey{term::kCorruptionBase, "economy.corruption.base"},
    TermKey{term::kCorruptionIntegrity, "economy.corruption.integrity"},
    TermKey{term::kCorruptionOversight, "economy.corruption.oversight"},
    TermKey{term::kCorruptionLowControl, "economy.corruption.low_control"},
    TermKey{term::kCorruptionTarget, "economy.corruption.target"},
    TermKey{term::kCorruptionLimit, "economy.corruption.limit"},
    TermKey{term::kCorruptionOversightTotal, "economy.corruption.oversight_total"},
    TermKey{term::kCorruptionOversightLimit, "economy.corruption.oversight_limit"},
    TermKey{term::kCorruptionSteward, "economy.corruption.steward"},

    TermKey{term::kRecruitBase, "economy.recruit.base"},
    TermKey{term::kRecruitPolicy, "economy.recruit.policy"},
    TermKey{term::kRecruitControl, "economy.recruit.control"},
    TermKey{term::kRecruitQuota, "economy.recruit.quota"},
    TermKey{term::kRecruitRegen, "economy.recruit.regen"},
    TermKey{term::kRecruitCap, "economy.recruit.cap"},
    TermKey{term::kRecruitAnarchy, "economy.recruit.anarchy"},
    TermKey{term::kRecruitBuildings, "economy.recruit.buildings"},
    TermKey{term::kRecruitBuildingsTotal, "economy.recruit.buildings_total"},
    TermKey{term::kRecruitBuildingsBase, "economy.recruit.buildings_base"},
    TermKey{term::kRecruitBuildingsLimit, "economy.recruit.buildings_limit"},
    TermKey{term::kRecruitCapLimit, "economy.recruit.cap_limit"},

    TermKey{term::kLoanBase, "economy.loan.base"},
    TermKey{term::kLoanHonor, "economy.loan.honor"},
    TermKey{term::kLoanDebt, "economy.loan.debt"},
    TermKey{term::kLoanTotal, "economy.loan.total"},
    TermKey{term::kLoanClamp, "economy.loan.clamp"},

    TermKey{term::kUnrestGroupFirst + 0, "economy.unrest.nobility"},
    TermKey{term::kUnrestGroupFirst + 1, "economy.unrest.clergy"},
    TermKey{term::kUnrestGroupFirst + 2, "economy.unrest.townsfolk"},
    TermKey{term::kUnrestGroupFirst + 3, "economy.unrest.peasants"},
    TermKey{term::kUnrestGroupFirst + 4, "economy.unrest.cossacks"},
    TermKey{term::kUnrestGroupFirst + 5, "economy.unrest.natives"},
    TermKey{term::kUnrestControl, "economy.unrest.control"},
    TermKey{term::kUnrestEvents, "economy.unrest.events"},
    TermKey{term::kUnrestLimit, "economy.unrest.limit"},
    TermKey{term::kUnrestTarget, "economy.unrest.target"},

    TermKey{relations_term::kMediationPower, "relations.term.code_15000"},
    TermKey{relations_term::kMediationBase, "relations.term.code_15001"},
    TermKey{relations_term::kMediationDiplomacy, "relations.term.code_15002"},
    TermKey{relations_term::kMediationRespect, "relations.term.code_15003"},
    TermKey{relations_term::kMediationTraits, "relations.term.code_15004"},
    TermKey{relations_term::kMediationFreshness, "relations.term.code_15005"},
    TermKey{relations_term::kMediationDepth, "relations.term.code_15006"},
    TermKey{relations_term::kUnity, "relations.term.code_15100"},
    TermKey{relations_term::kUnityDrift, "relations.term.code_15101"},
    TermKey{relations_term::kUnityTension, "relations.term.code_15102"},
    TermKey{relations_term::kUnityFeud, "relations.term.code_15103"},
    TermKey{relations_term::kUnityCap, "relations.term.code_15104"},
    TermKey{relations_term::kCooperation, "relations.term.code_15200"},
    TermKey{relations_term::kCooperationBase, "relations.term.code_15201"},
    TermKey{relations_term::kCooperationRivalry, "relations.term.code_15202"},
    TermKey{relations_term::kCooperationFeud, "relations.term.code_15203"},
    TermKey{relations_term::kCooperationTruce, "relations.term.code_15204"},

    TermKey{influence_term::kIncome, "influence.term.code_15300"},
    TermKey{influence_term::kHouse, "influence.term.code_15301"},
    TermKey{influence_term::kRank, "influence.term.code_15302"},
    TermKey{influence_term::kOffices, "influence.term.code_15303"},
    TermKey{influence_term::kFavor, "influence.term.code_15304"},
    TermKey{influence_term::kUnity, "influence.term.code_15305"},
    TermKey{influence_term::kDisgrace, "influence.term.code_15306"},
    TermKey{influence_term::kArrears, "influence.term.code_15307"},
    TermKey{influence_term::kClamp, "influence.term.code_15308"},
    TermKey{influence_term::kLostOverCap, "influence.term.code_15309"},
    TermKey{influence_term::kOverCapDecay, "influence.term.code_15310"},
    TermKey{influence_term::kOfficeFirst + 0, "office.bedchamberman.name"},
    TermKey{influence_term::kOfficeFirst + 1, "office.orderly.name"},
    TermKey{influence_term::kOfficeFirst + 2, "office.tsarevich_tutor.name"},
    TermKey{influence_term::kOfficeFirst + 3, "office.court_steward.name"},
    TermKey{influence_term::kOfficeFirst + 4, "office.voivode.name"},
    TermKey{influence_term::kOfficeFirst + 5, "office.governor.name"},
    TermKey{influence_term::kOfficeFirst + 6, "office.fortress_commandant.name"},
    TermKey{influence_term::kOfficeFirst + 7, "office.guards_colonel.name"},
    TermKey{influence_term::kOfficeFirst + 8, "office.general.name"},
    TermKey{influence_term::kOfficeFirst + 9, "office.ambassadorial_chief.name"},
    TermKey{influence_term::kOfficeFirst + 10, "office.treasurer.name"},
    TermKey{influence_term::kOfficeFirst + 11, "office.duma_boyar.name"},
    TermKey{influence_term::kOfficeFirst + 12, "office.favourite.name"},
    TermKey{influence_term::kOtherOffices, "influence.term.code_15324"},
    TermKey{influence_term::kOfficeClamp, "influence.term.code_15325"},
    TermKey{influence_term::kBalanceFloor, "influence.term.code_15326"},
    TermKey{influence_term::kCap, "influence.term.code_15360"},
    TermKey{influence_term::kCapBase, "influence.term.code_15361"},
    TermKey{influence_term::kCapRank, "influence.term.code_15362"},
    TermKey{influence_term::kCapOffices, "influence.term.code_15363"},

    TermKey{army::battle_term::kPower, "army.battle.power"},
    TermKey{army::battle_term::kInfantry, "army.battle.infantry"},
    TermKey{army::battle_term::kCavalry, "army.battle.cavalry"},
    TermKey{army::battle_term::kArtillery, "army.battle.artillery"},
    TermKey{army::battle_term::kIrregular, "army.battle.irregular"},
    TermKey{army::battle_term::kBase, "army.battle.base"},
    TermKey{army::battle_term::kQuality, "army.battle.quality"},
    TermKey{army::battle_term::kExperience, "army.battle.experience"},
    TermKey{army::battle_term::kMorale, "army.battle.morale"},
    TermKey{army::battle_term::kSupply, "army.battle.supply"},
    TermKey{army::battle_term::kTerrain, "army.battle.terrain"},
    TermKey{army::battle_term::kFortification, "army.battle.fortification"},
    TermKey{army::battle_term::kCommander, "army.battle.commander"},
    TermKey{army::battle_term::kSally, "army.battle.sally"},
    TermKey{army::battle_term::kProbability, "army.battle.probability"},
    TermKey{army::battle_term::kAdvantage, "army.battle.advantage"},
    TermKey{army::battle_term::kSigmoid, "army.battle.sigmoid"},
    TermKey{army::battle_term::kProbabilityClamp, "army.battle.probability_clamp"},
    TermKey{army::battle_term::kLosses, "army.battle.losses"},
    TermKey{army::battle_term::kBaseLoss, "army.battle.base_loss"},
    TermKey{army::battle_term::kAssaultLoss, "army.battle.assault_loss"},
    TermKey{army::battle_term::kInfantryLoss, "army.battle.infantry_loss"},
    TermKey{army::battle_term::kCavalryLoss, "army.battle.cavalry_loss"},
    TermKey{army::battle_term::kArtilleryLoss, "army.battle.artillery_loss"},
    TermKey{army::battle_term::kIrregularLoss, "army.battle.irregular_loss"},

    TermKey{army::supply_term::kLimit, "army.supply.limit"},
    TermKey{army::supply_term::kPeasants, "army.supply.peasants"},
    TermKey{army::supply_term::kTownsfolk, "army.supply.townsfolk"},
    TermKey{army::supply_term::kCossacks, "army.supply.cossacks"},
    TermKey{army::supply_term::kTerrain, "army.supply.terrain"},
    TermKey{army::supply_term::kSeason, "army.supply.season"},
    TermKey{army::supply_term::kRelation, "army.supply.relation"},
    TermKey{army::supply_term::kBuildings, "army.supply.buildings"},
    TermKey{army::supply_term::kNeed, "army.supply.need"},
    TermKey{army::supply_term::kCover, "army.supply.cover"},
    TermKey{army::supply_term::kShortage, "army.supply.shortage"},
    TermKey{army::supply_term::kAttrition, "army.supply.attrition"},
    TermKey{army::supply_term::kDeficit, "army.supply.deficit"},
    TermKey{army::supply_term::kWinter, "army.supply.winter"},
    TermKey{army::supply_term::kDays, "army.supply.days"},

    TermKey{army::march_term::kTotal, "army.march.total"},
    TermKey{army::march_term::kLength, "army.march.length"},
    TermKey{army::march_term::kSpeed, "army.march.speed"},
    TermKey{army::march_term::kTerrain, "army.march.terrain"},
    TermKey{army::march_term::kSeason, "army.march.season"},
    TermKey{army::march_term::kRoad, "army.march.road"},
    TermKey{army::march_term::kRounding, "army.march.rounding"},

    TermKey{army::siege_term::kProgress, "army.siege.progress"},
    TermKey{army::siege_term::kInfantry, "army.siege.infantry"},
    TermKey{army::siege_term::kCavalry, "army.siege.cavalry"},
    TermKey{army::siege_term::kArtillery, "army.siege.artillery"},
    TermKey{army::siege_term::kIrregular, "army.siege.irregular"},
    TermKey{army::siege_term::kDefence, "army.siege.defence"},
    TermKey{army::siege_term::kWalls, "army.siege.walls"},
    TermKey{army::siege_term::kGarrison, "army.siege.garrison"},
    TermKey{army::siege_term::kProgressLimit, "army.siege.progress_limit"},
    TermKey{army::siege_term::kAssault, "army.siege.assault"},
    TermKey{army::siege_term::kAssaultMultiplier, "army.siege.assault_multiplier"},
    TermKey{army::siege_term::kAssaultReady, "army.siege.assault_ready"},

    TermKey{army::upkeep_term::kTotal, "army.upkeep.total"},
    TermKey{army::upkeep_term::kInfantry, "army.upkeep.infantry"},
    TermKey{army::upkeep_term::kCavalry, "army.upkeep.cavalry"},
    TermKey{army::upkeep_term::kArtillery, "army.upkeep.artillery"},
    TermKey{army::upkeep_term::kIrregular, "army.upkeep.irregular"},
    TermKey{army::upkeep_term::kQuality, "army.upkeep.quality"},
    TermKey{army::upkeep_term::kFortresses, "army.upkeep.fortresses"},

    TermKey{army::front_term::kPressure, "army.front.pressure"},
    TermKey{army::front_term::kAggression, "army.front.aggression"},
    TermKey{army::front_term::kNoise, "army.front.noise"},
    TermKey{army::front_term::kDefence, "army.front.defence"},
    TermKey{army::front_term::kDecay, "army.front.decay"},
    TermKey{army::front_term::kClamp, "army.front.clamp"},
    TermKey{army::front_term::kFatigue, "army.front.fatigue"},
    TermKey{army::front_term::kTarget, "army.front.target"},
    TermKey{army::front_term::kFatiguePressure, "army.front.fatigue_pressure"},
    TermKey{army::front_term::kFatigueLosses, "army.front.fatigue_losses"},

    TermKey{army::rebel_term::kSize, "army.rebels.size"},
    TermKey{army::rebel_term::kShare, "army.rebels.share"},
    TermKey{army::rebel_term::kPopulation, "army.rebels.population"},

    TermKey{ai::term::kUtility, "ai.term.code_19000"},
    TermKey{ai::term::kBase, "ai.term.code_19001"},
    TermKey{ai::term::kArchetype, "ai.term.code_19002"},
    TermKey{ai::term::kDifficulty, "ai.term.code_19003"},
    TermKey{ai::term::kBias, "ai.term.code_19004"},
    TermKey{ai::term::kAttention, "ai.term.code_19005"},
    TermKey{ai::term::kLoss, "ai.term.code_19006"},
    TermKey{ai::term::kHold, "ai.term.code_19007"},
    TermKey{ai::term::kNoise, "ai.term.code_19008"},
    TermKey{ai::term::kCandidate, "ai.term.code_19100"},
    TermKey{ai::term::kDomain, "ai.term.code_19101"},
    TermKey{ai::term::kGoal, "ai.term.code_19102"},
    TermKey{ai::term::kRisk, "ai.term.code_19103"},
    TermKey{ai::term::kPlayer, "ai.term.code_19104"},
    TermKey{ai::term::kCandidateAp, "ai.term.code_19105"},
    TermKey{ai::term::kCandidateLoss, "ai.term.code_19106"},
    TermKey{ai::term::kCandidateNoise, "ai.term.code_19107"},
    TermKey{ai::term::kPetitionGap, "ai.term.code_19108"},
    TermKey{ai::term::kPetitionGift, "ai.term.code_19109"},
    TermKey{ai::term::kPetitionInfluence, "ai.term.code_19110"},
    TermKey{ai::term::kBuildCost, "ai.term.code_19111"},
    TermKey{ai::term::kBuildIncome, "ai.term.code_19112"},
    TermKey{ai::term::kBuildMonths, "ai.term.code_19113"},
    TermKey{ai::term::kEventWeight, "ai.term.code_19500"},
    TermKey{ai::term::kEventChance, "ai.term.code_19501"},
    TermKey{ai::term::kEventMultiplier, "ai.term.code_19502"},

    TermKey{game::term::kScore, "game.score.total"},
    TermKey{game::term::kWealth, "game.score.wealth"},
    TermKey{game::term::kOffices, "game.score.offices"},
    TermKey{game::term::kDescendants, "game.score.descendants"},
    TermKey{game::term::kInfluence, "game.score.influence"},
    TermKey{game::term::kFaith, "game.score.faith"},
    TermKey{game::term::kBonuses, "game.score.bonuses"},
    TermKey{game::term::kChanges, "game.score.changes"},
    TermKey{game::term::kClamp, "game.score.clamp"},
    TermKey{game::goal_term::kSurvive, "game.goal.survive"},
    TermKey{game::goal_term::kSurviveTime, "game.goal.survive_time"},
    TermKey{game::goal_term::kPhase, "game.goal.phase"},
    TermKey{game::goal_term::kStability, "game.goal.stability"},
    TermKey{game::goal_term::kLawfulLine, "game.goal.lawful_line"},
    TermKey{game::goal_term::kSurvive + game::goal_term::kRecordedOffset, "game.goal.recorded_survive"},
    TermKey{game::goal_term::kOffice, "game.goal.office"},
    TermKey{game::goal_term::kOfficeMonths, "game.goal.office_months"},
    TermKey{game::goal_term::kOfficeHolder, "game.goal.office_holder"},
    TermKey{game::goal_term::kOffice + game::goal_term::kRecordedOffset, "game.goal.recorded_office"},
    TermKey{game::goal_term::kScore, "game.goal.score"},
    TermKey{game::goal_term::kScoreRank, "game.goal.score_rank"},
    TermKey{game::goal_term::kScoreStreak, "game.goal.score_streak"},
    TermKey{game::goal_term::kScoreComparison, "game.goal.score_comparison"},
    TermKey{game::goal_term::kScore + game::goal_term::kRecordedOffset, "game.goal.recorded_score"},
    TermKey{game::goal_term::kThrone, "game.goal.throne"},
    TermKey{game::goal_term::kThroneMonths, "game.goal.throne_months"},
    TermKey{game::goal_term::kThrone + game::goal_term::kRecordedOffset, "game.goal.recorded_throne"},
    TermKey{game::goal_term::kSandbox, "game.goal.sandbox"},
    TermKey{game::goal_term::kSandbox + game::goal_term::kRecordedOffset, "game.goal.recorded_sandbox"},
});

static_assert(is_sorted_term_table(kTermKeys));

}  // namespace

// ---- Breakdown ---------------------------------------------------------------------------------

void Breakdown::begin(std::uint16_t code, Unit unit, std::int64_t total) noexcept {
    nodes_ = {};
    nodes_[kRootNode] = BreakdownNode{code, kNoNode, unit, total, 0};
    size_ = 1;
    truncated_ = false;
}

NodeIndex Breakdown::add_term(NodeIndex parent,
                              std::uint16_t code,
                              std::int64_t value,
                              std::int32_t factor_permille) noexcept {
    if (size_ == 0 || parent >= size_ || size_ >= kBreakdownCapacity ||
        depth(parent) + 1 >= kBreakdownMaxDepth) {
        truncated_ = true;
        return kNoNode;
    }
    const auto index = static_cast<NodeIndex>(size_);
    nodes_[index] = BreakdownNode{code, parent, nodes_[parent].unit, value, factor_permille};
    ++size_;
    return index;
}

NodeIndex Breakdown::add_step(NodeIndex parent,
                              std::uint16_t code,
                              std::int64_t before,
                              std::int64_t after,
                              std::int32_t factor_permille) noexcept {
    const auto delta = checked_sub(after, before);
    if (!delta) {
        truncated_ = true;
        return kNoNode;
    }
    return add_term(parent, code, *delta, factor_permille);
}

NodeIndex Breakdown::add_remainder(NodeIndex parent, std::uint16_t code) noexcept {
    if (size_ == 0 || parent >= size_) {
        truncated_ = true;
        return kNoNode;
    }
    const auto sum = children_sum(parent);
    const auto rest = sum ? checked_sub(nodes_[parent].value, *sum) : std::nullopt;
    if (!rest) {
        truncated_ = true;
        return kNoNode;
    }
    if (*rest == 0) {
        return kNoNode;
    }
    return add_term(parent, code, *rest);
}

void Breakdown::set_total(std::int64_t total) noexcept {
    if (size_ != 0) {
        nodes_[kRootNode].value = total;
    }
}

bool Breakdown::set_total_from_children() noexcept {
    if (size_ == 0) {
        return false;
    }
    const auto sum = children_sum(kRootNode);
    if (!sum) {
        return false;
    }
    nodes_[kRootNode].value = *sum;
    return true;
}

std::size_t Breakdown::depth(NodeIndex i) const noexcept {
    std::size_t levels = 0;
    while (i != kRootNode && i < size_ && levels < kBreakdownCapacity) {
        i = nodes_[i].parent;
        ++levels;
    }
    return levels;
}

std::size_t Breakdown::child_count(NodeIndex parent) const noexcept {
    std::size_t count = 0;
    for (std::size_t i = 1; i < size_; ++i) {
        if (nodes_[i].parent == parent) {
            ++count;
        }
    }
    return count;
}

std::optional<std::int64_t> Breakdown::children_sum(NodeIndex parent) const noexcept {
    std::int64_t sum = 0;
    for (std::size_t i = 1; i < size_; ++i) {
        if (nodes_[i].parent == parent) {
            const auto next = checked_add(sum, nodes_[i].value);
            if (!next) {
                return std::nullopt;
            }
            sum = *next;
        }
    }
    return sum;
}

NodeIndex Breakdown::find(std::uint16_t code) const noexcept {
    for (std::size_t i = 0; i < size_; ++i) {
        if (nodes_[i].code == code) {
            return static_cast<NodeIndex>(i);
        }
    }
    return kNoNode;
}

bool Breakdown::is_consistent() const noexcept {
    if (size_ == 0 || truncated_) {
        return false;
    }
    for (std::size_t i = 0; i < size_; ++i) {
        const auto index = static_cast<NodeIndex>(i);
        if (child_count(index) == 0) {
            continue;
        }
        const auto sum = children_sum(index);
        if (!sum || *sum != nodes_[i].value) {
            return false;
        }
    }
    return true;
}

bool Breakdown::operator==(const Breakdown& other) const noexcept {
    if (size_ != other.size_ || truncated_ != other.truncated_) {
        return false;
    }
    for (std::size_t i = 0; i < size_; ++i) {
        if (!(nodes_[i] == other.nodes_[i])) {
            return false;
        }
    }
    return true;
}

// ---- term codes --------------------------------------------------------------------------------

std::string_view term_key(std::uint16_t code) noexcept {
    return find_term_key(kTermKeys, code);
}

std::size_t term_code_count() noexcept {
    return kTermKeys.size();
}

std::uint16_t term_code_at(std::size_t i) noexcept {
    return kTermKeys[i].code;
}

}  // namespace pat::sim::economy
