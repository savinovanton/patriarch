#include "pat/sim/marriage_score.hpp"

#include "pat/sim/dynasty_relation.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/religion/faith_policy.hpp"
#include "pat/sim/visibility.hpp"

#include <algorithm>
#include <cstdlib>

namespace pat::sim {

ScoreTerm weakest_score_term(const std::array<std::int32_t, kScoreTermCount>& terms) noexcept {
    std::size_t weakest = 0;
    for (std::size_t i = 1; i < kScoreTermCount; ++i) {
        if (terms[i] < terms[weakest]) {
            weakest = i;
        }
    }
    return static_cast<ScoreTerm>(weakest);
}

namespace {

using economy::Breakdown;
using economy::Kopecks;
using economy::NodeIndex;
using economy::Unit;

constexpr std::int64_t kHundredRoublesKop = 10'000;
constexpr std::int32_t kMaxOpinionPoints = 100;
constexpr std::int32_t kMaxRelationPoints = 100;

[[nodiscard]] constexpr std::int32_t
clamp_i32(std::int64_t value, std::int64_t lo, std::int64_t hi) noexcept {
    return static_cast<std::int32_t>(std::clamp(value, lo, hi));
}

/// value x permille / 1000, truncated toward zero. Callers keep value and permille within the ranges
/// the rules validate, so the product cannot overflow.
[[nodiscard]] constexpr std::int32_t scale_permille(std::int64_t value, std::int64_t permille) noexcept {
    return static_cast<std::int32_t>(value * permille / 1000);
}

[[nodiscard]] constexpr std::int32_t whole(core::Fixed32 value) noexcept {
    return static_cast<std::int32_t>(value.to_int());
}

/// The terms that vary with the members, even when their house facts stay the same.
void update_member_terms(const MarriageRules& rules,
                         const MatchParty& groom,
                         const MatchParty& bride,
                         MatchSide side,
                         AcceptScore& result) {
    const MarriageScoreRules& r = rules.score;
    const bool groom_side = side == MatchSide::Groom;
    const MatchParty& other = groom_side ? bride : groom;

    // 5 member_quality: the person the house takes in (health, fertility of the bride, skills).
    result.health_part = scale_permille(other.health - r.health_neutral, r.health_weight_permille);
    result.fertility_part =
        groom_side ? scale_permille(other.fertility - r.fertility_neutral, r.fertility_weight_permille) : 0;
    result.skills_part = scale_permille(other.skills - r.skills_neutral, r.skills_weight_permille);
    result.terms[static_cast<std::size_t>(ScoreTerm::MemberQuality)] =
        result.health_part + result.fertility_part + result.skills_part;

    // 6 age_gap: a penalty per year of the gap above the free years (counted up to a cap).
    const std::int32_t gap = std::abs(groom.age - bride.age);
    const std::int32_t excess =
        clamp_i32(static_cast<std::int64_t>(gap) - r.age_gap_free_years, 0, r.age_gap_years_cap);
    result.terms[static_cast<std::size_t>(ScoreTerm::AgeGap)] = -r.age_gap_penalty * excess;
}

void finalize_score(const MarriageRules& rules, AcceptScore& result) {
    result.score = result.sum_of_terms();
    result.threshold = rules.score.accept_threshold;
    result.accepted = result.score >= result.threshold;
    result.refusal_code = 0;
    if (!result.accepted) {
        result.refusal_code = score_term_code(weakest_score_term(result.terms));
    }
}

/// accept_score of the match seen from `side` (specification section 8.4).
[[nodiscard]] AcceptScore compute_score(const MarriageRules& rules,
                                        const MatchParty& groom,
                                        const MatchParty& bride,
                                        Kopecks dowry_kop,
                                        const MatchContext& context,
                                        MatchSide side) {
    const MarriageScoreRules& r = rules.score;
    const bool groom_side = side == MatchSide::Groom;
    const MatchParty& own = groom_side ? groom : bride;
    const MatchParty& other = groom_side ? bride : groom;
    const auto side_index = static_cast<std::size_t>(side);

    AcceptScore result;
    auto& t = result.terms;

    // 0 honor_gap: the honor of the other house against the own one, clamped, x weight.
    const std::int32_t honor_gap =
        clamp_i32(static_cast<std::int64_t>(other.honor) - own.honor, -r.honor_gap_limit, r.honor_gap_limit);
    t[static_cast<std::size_t>(ScoreTerm::HonorGap)] = scale_permille(honor_gap, r.honor_weight_permille);

    // 1 rank_gap: a penalty for every rank the own house stands above the other.
    t[static_cast<std::size_t>(ScoreTerm::RankGap)] =
        -r.rank_step_penalty * std::max(0, own.rank - other.rank);

    // 2 dowry: the groom's house receives it (+), the bride's house pays it (-); inside a corridor.
    const Kopecks dowry = std::clamp<Kopecks>(dowry_kop, 0, economy::kMaxPostingKop);
    const std::int32_t dowry_points =
        clamp_i32(dowry * r.dowry_points_per_100rub / kHundredRoublesKop, 0, r.dowry_points_cap);
    t[static_cast<std::size_t>(ScoreTerm::Dowry)] = groom_side ? dowry_points : -dowry_points;

    // 3 relation of the two houses.
    t[static_cast<std::size_t>(ScoreTerm::Relation)] = scale_permille(
        clamp_i32(context.relation, -kMaxRelationPoints, kMaxRelationPoints), r.relation_weight_permille);

    // 4 opinion of the head of the answering house about the proposing house.
    t[static_cast<std::size_t>(ScoreTerm::OpinionOfProposer)] =
        scale_permille(own.opinion_of_proposer, r.opinion_weight_permille);

    update_member_terms(rules, groom, bride, side, result);

    // 7 external: the hooks of E12/E15 and E31 (0 in M1), both inside their corridors.
    result.political_gain_part =
        clamp_i32(context.political_gain[side_index], -r.political_gain_cap, r.political_gain_cap);
    result.faith_part = -clamp_i32(context.faith_penalty[side_index], 0, r.faith_penalty_cap);
    t[static_cast<std::size_t>(ScoreTerm::External)] = result.political_gain_part + result.faith_part;

    finalize_score(rules, result);
    return result;
}

// One row per issued code, ascending by code (checked by a test). Keys are localisation keys.
constexpr std::array kMarriageTermKeys{
    economy::TermKey{marriage_term::kAcceptScore, "marriage.score.total"},
    economy::TermKey{marriage_term::kHonorGap, "marriage.score.honor_gap"},
    economy::TermKey{marriage_term::kRankGap, "marriage.score.rank_gap"},
    economy::TermKey{marriage_term::kDowry, "marriage.score.dowry"},
    economy::TermKey{marriage_term::kRelation, "marriage.score.relation"},
    economy::TermKey{marriage_term::kOpinionOfProposer, "marriage.score.opinion_of_proposer"},
    economy::TermKey{marriage_term::kMemberQuality, "marriage.score.member_quality"},
    economy::TermKey{marriage_term::kAgeGap, "marriage.score.age_gap"},
    economy::TermKey{marriage_term::kExternal, "marriage.score.external"},
    economy::TermKey{marriage_term::kPoliticalGain, "marriage.score.political_gain"},
    economy::TermKey{marriage_term::kHealth, "marriage.score.health"},
    economy::TermKey{marriage_term::kFertility, "marriage.score.fertility"},
    economy::TermKey{marriage_term::kSkills, "marriage.score.skills"},
    economy::TermKey{marriage_term::kFaithPenalty, "marriage.score.faith_penalty"},
    economy::TermKey{marriage_term::kRelationOpinionMean, "marriage.relation.opinion_mean"},
    economy::TermKey{marriage_term::kRelationMarriageTies, "marriage.relation.marriage_ties"},
    economy::TermKey{marriage_term::kRelationLimit, "marriage.relation.limit"},
    economy::TermKey{marriage_term::kEnvoyTotal, "marriage.envoy.total"},
    economy::TermKey{marriage_term::kEnvoyRoad, "marriage.envoy.road"},
    economy::TermKey{marriage_term::kEnvoyGifts, "marriage.envoy.gifts"},
    economy::TermKey{marriage_term::kEnvoyDispensation, "marriage.envoy.dispensation"},
    economy::TermKey{marriage_term::kDowryTotal, "marriage.dowry.total"},
    economy::TermKey{marriage_term::kDowryBase, "marriage.dowry.base"},
    economy::TermKey{marriage_term::kDowryHonor, "marriage.dowry.honor"},
    economy::TermKey{marriage_term::kDowryWidowClaim, "marriage.dowry.widow_claim"},
    economy::TermKey{marriage_term::kDowryLimit, "marriage.dowry.limit"},
};

static_assert(economy::is_sorted_term_table(kMarriageTermKeys));

struct MatchParties {
    MatchParty groom;
    MatchParty bride;
};

std::optional<MatchParties> prepare_match_parties(const World& world,
                                                  const MarriageRules& rules,
                                                  CharacterId groom,
                                                  CharacterId bride,
                                                  DynastyId initiator) {
    const auto groom_party = prepare_match_party(world, rules, groom, initiator);
    const auto bride_party = prepare_match_party(world, rules, bride, initiator);
    if (!groom_party || !bride_party) {
        return std::nullopt;
    }
    return MatchParties{*groom_party, *bride_party};
}

}  // namespace

MatchContext make_match_context(const World& world,
                                const MarriageRules& rules,
                                DynastyId groom_house,
                                DynastyId bride_house,
                                DynastyId initiator) {
    MatchContext context;
    context.initiator = initiator;
    if (!world.dynasty_mode() || groom_house == bride_house || !world.exists(groom_house) ||
        !world.exists(bride_house)) {
        return context;
    }

    context.relation = dynasty_relation(world, groom_house, bride_house, rules);
    const auto& source = rules.match_context_source;
    if (source.political_gain != nullptr) {
        context.political_gain = {
            source.political_gain(world, groom_house, bride_house),
            source.political_gain(world, bride_house, groom_house),
        };
    }

    auto faith_penalty = source.faith_penalty;
    if (faith_penalty == nullptr && world.religion_enabled()) {
        faith_penalty = religion::mixed_marriage_penalty;
    }
    if (faith_penalty != nullptr) {
        context.faith_penalty = {
            faith_penalty(world, groom_house, bride_house),
            faith_penalty(world, bride_house, groom_house),
        };
    }
    return context;
}

std::string_view marriage_term_key(std::uint16_t code) noexcept {
    return economy::find_term_key(kMarriageTermKeys, code);
}

std::int32_t AcceptScore::sum_of_terms() const noexcept {
    std::int32_t sum = 0;
    for (const std::int32_t term : terms) {
        sum += term;
    }
    return sum;
}

std::int32_t AcceptScore::public_sum() const noexcept {
    std::int32_t sum = 0;
    for (std::size_t i = 0; i < kScoreTermCount; ++i) {
        if (is_public_term(static_cast<ScoreTerm>(i))) {
            sum += terms[i];
        }
    }
    return sum;
}

std::optional<MatchHouse>
prepare_match_house(const World& world, const MarriageRules& rules, DynastyId house, DynastyId initiator) {
    if (!world.exists(house)) {
        return std::nullopt;
    }
    MatchHouse facts;
    facts.house = house;
    facts.honor = world.dynasties().honor[house.index()];
    facts.rank = honor_rank(rules, facts.honor);
    if (initiator.valid() && house != initiator) {
        const CharacterId own_head = family_acting_head(world, house);
        const CharacterId proposer_head = family_acting_head(world, initiator);
        if (own_head.valid() && proposer_head.valid()) {
            facts.opinion_of_proposer = clamp_i32(
                whole(world.get_opinion(own_head, proposer_head)), -kMaxOpinionPoints, kMaxOpinionPoints);
        }
    }
    return facts;
}

std::optional<MatchParty>
prepare_match_party(const World& world, CharacterId person, const MatchHouse& house, std::int32_t age) {
    if (!world.is_alive(person) || !world.exists(house.house)) {
        return std::nullopt;
    }
    const auto& characters = world.characters();
    const auto index = person.index();
    if (characters.dynasty[index] != house.house) {
        return std::nullopt;
    }
    MatchParty party;
    party.person = person;
    party.house = house.house;
    party.honor = house.honor;
    party.rank = house.rank;
    party.opinion_of_proposer = house.opinion_of_proposer;
    party.age = age;
    party.health = clamp_i32(whole(characters.health[index]), 0, 100);
    party.fertility = clamp_i32(whole(characters.fertility[index]), 0, 100);
    std::int32_t skills = 0;
    for (const auto& skill : characters.skills[index]) {
        skills += whole(skill);
    }
    party.skills = clamp_i32(skills, 0, 100);
    return party;
}

std::optional<MatchParty>
prepare_match_party(const World& world, const MarriageRules& rules, CharacterId person, DynastyId initiator) {
    if (!world.is_alive(person)) {
        return std::nullopt;
    }
    const auto& people = world.characters();
    const auto house = prepare_match_house(world, rules, people.dynasty[person.index()], initiator);
    if (!house) {
        return std::nullopt;
    }
    return prepare_match_party(
        world, person, *house, age_years(people.birth_date[person.index()], world.today()));
}

MatchEvaluation evaluate_prepared_match(const MarriageRules& rules,
                                        const MatchParty& groom,
                                        const MatchParty& bride,
                                        Kopecks dowry_kop,
                                        const MatchContext& context) {
    MatchEvaluation evaluation;
    evaluation.groom = groom;
    evaluation.bride = bride;
    evaluation.dowry_kop = std::max<Kopecks>(dowry_kop, 0);
    evaluation.context = context;
    for (const MatchSide side : {MatchSide::Groom, MatchSide::Bride}) {
        evaluation.scores[static_cast<std::size_t>(side)] =
            compute_score(rules, evaluation.groom, evaluation.bride, evaluation.dowry_kop, context, side);
    }
    return evaluation;
}

AcceptScore reevaluate_match_score(const MarriageRules& rules,
                                   const AcceptScore& base,
                                   const MatchParty& groom,
                                   const MatchParty& bride,
                                   MatchSide side) {
    AcceptScore score = base;
    update_member_terms(rules, groom, bride, side, score);
    finalize_score(rules, score);
    return score;
}

MatchEvaluation reevaluate_match_members(const MarriageRules& rules,
                                         const MatchEvaluation& base,
                                         const MatchParty& groom,
                                         const MatchParty& bride) {
    MatchEvaluation evaluation = base;
    evaluation.groom = groom;
    evaluation.bride = bride;
    for (const MatchSide side : {MatchSide::Groom, MatchSide::Bride}) {
        const auto index = static_cast<std::size_t>(side);
        evaluation.scores[index] = reevaluate_match_score(rules, base.scores[index], groom, bride, side);
    }
    return evaluation;
}

std::optional<MatchEvaluation> evaluate_match(const World& world,
                                              const MarriageRules& rules,
                                              CharacterId groom,
                                              CharacterId bride,
                                              Kopecks dowry_kop,
                                              const MatchContext& context) {
    const auto parties = prepare_match_parties(world, rules, groom, bride, context.initiator);
    if (!parties) {
        return std::nullopt;
    }
    return evaluate_prepared_match(rules, parties->groom, parties->bride, dowry_kop, context);
}

std::optional<MatchEvaluation>
evaluate_envoy_match(const World& world, const MarriageRules& rules, const family::Negotiation& row) {
    return evaluate_match(world,
                          rules,
                          row.groom,
                          row.bride,
                          row.dowry_kop,
                          make_match_context(world, rules, row.groom_house, row.bride_house, row.initiator));
}

std::optional<AcceptScore> evaluate_envoy_side(const World& world,
                                               const MarriageRules& rules,
                                               const family::Negotiation& row,
                                               MatchSide side) {
    const auto parties = prepare_match_parties(world, rules, row.groom, row.bride, row.initiator);
    if (!parties) {
        return std::nullopt;
    }
    return compute_score(rules,
                         parties->groom,
                         parties->bride,
                         row.dowry_kop,
                         make_match_context(world, rules, row.groom_house, row.bride_house, row.initiator),
                         side);
}

EnvoyScoreQuery::EnvoyScoreQuery(const World& world,
                                 const MarriageRules& rules,
                                 CharacterId member,
                                 bool public_estimate)
    : world_(world), rules_(rules), public_estimate_(public_estimate) {
    if (world_.is_alive(member)) {
        const auto& people = world_.characters();
        side_ = people.sex[member.index()] == Sex::Male ? MatchSide::Groom : MatchSide::Bride;
        proposer_ = prepare_match_party(world_, rules_, member, people.dynasty[member.index()]);
    }
}

std::optional<EnvoyScores> EnvoyScoreQuery::evaluate(const family::Negotiation& terms,
                                                     bool predict_response) {
    const bool proposes_groom = side_ == MatchSide::Groom;
    if (!proposer_ || terms.initiator != proposer_->house ||
        (proposes_groom ? terms.groom : terms.bride) != proposer_->person) {
        return std::nullopt;
    }
    const auto candidate = proposes_groom ? terms.bride : terms.groom;
    if (!world_.is_alive(candidate)) {
        return std::nullopt;
    }
    const auto& people = world_.characters();
    const auto house = people.dynasty[candidate.index()];
    if (terms.groom_house != (proposes_groom ? proposer_->house : house) ||
        terms.bride_house != (proposes_groom ? house : proposer_->house)) {
        return std::nullopt;
    }
    auto found = std::ranges::find(houses_, house, [](const auto& facts) { return facts.candidate.house; });
    if (found == houses_.end()) {
        const auto candidate_house = prepare_match_house(world_, rules_, house, terms.initiator);
        if (!candidate_house) {
            return std::nullopt;
        }
        const auto context =
            make_match_context(world_, rules_, terms.groom_house, terms.bride_house, terms.initiator);
        houses_.push_back({*candidate_house, context});
        found = houses_.end() - 1;
    }
    const auto age = age_years(people.birth_date[candidate.index()], world_.today());
    auto party = prepare_match_party(world_, candidate, found->candidate, age);
    if (!party) {
        return std::nullopt;
    }
    if (public_estimate_) {
        // The domain still decides eligibility and quotes the actual dowry. Its prediction cannot
        // disclose another family's private opinion, exact skills, fertility or health.
        party->opinion_of_proposer = 0;
        party->health = rules_.score.health_neutral;
        party->fertility = rules_.score.fertility_neutral;
        party->skills = 0;
        for (auto value : people.skills[candidate.index()]) {
            party->skills += skill_band(value) * kSkillBandWidth;
        }
    }
    const auto& groom = proposes_groom ? *proposer_ : *party;
    const auto& bride = proposes_groom ? *party : *proposer_;
    const auto dowry = std::max<economy::Kopecks>(terms.dowry_kop, 0);
    if (quoted_house_ != house || quoted_dowry_ != dowry) {
        quoted_house_ = house;
        quoted_dowry_ = dowry;
        proposer_score_.reset();
        responder_score_.reset();
    }
    const auto score = [&](MatchSide side, std::optional<AcceptScore>& base) {
        if (base)
            return reevaluate_match_score(rules_, *base, groom, bride, side);
        base = compute_score(rules_, groom, bride, dowry, found->context, side);
        return *base;
    };
    EnvoyScores scores;
    scores.match_value = score(side_, proposer_score_).score;
    if (public_estimate_ || predict_response) {
        const auto responder = proposes_groom ? MatchSide::Bride : MatchSide::Groom;
        const auto response = score(responder, responder_score_);
        if (public_estimate_) {
            scores.forecast = forecast_of(rules_, response);
        } else {
            scores.would_accept = response.accepted;
        }
    }
    return scores;
}

const AcceptScore& accept_score(const MatchEvaluation& evaluation, MatchSide side, Breakdown* explain) {
    const AcceptScore& score = evaluation.score(side);
    if (explain != nullptr) {
        explain_accept_score(score, *explain);
    }
    return score;
}

void explain_accept_score(const AcceptScore& score, Breakdown& explain) {
    constexpr std::int64_t scale = core::Fixed32::one_raw;
    explain.begin(marriage_term::kAcceptScore, Unit::Points, score.score * scale);
    for (std::size_t i = 0; i < kScoreTermCount; ++i) {
        const auto term = static_cast<ScoreTerm>(i);
        const NodeIndex node =
            explain.add_term(economy::kRootNode, score_term_code(term), score.terms[i] * scale);
        if (node == economy::kNoNode) {
            continue;
        }
        if (term == ScoreTerm::MemberQuality) {
            static_cast<void>(explain.add_term(node, marriage_term::kHealth, score.health_part * scale));
            static_cast<void>(
                explain.add_term(node, marriage_term::kFertility, score.fertility_part * scale));
            static_cast<void>(explain.add_term(node, marriage_term::kSkills, score.skills_part * scale));
        } else if (term == ScoreTerm::External) {
            static_cast<void>(
                explain.add_term(node, marriage_term::kPoliticalGain, score.political_gain_part * scale));
            static_cast<void>(explain.add_term(node, marriage_term::kFaithPenalty, score.faith_part * scale));
        }
    }
}

Forecast forecast_of(const MarriageRules& rules, const AcceptScore& score) noexcept {
    return forecast_from_public_score(rules, score.public_sum(), score.threshold);
}

Forecast forecast_from_public_score(const MarriageRules& rules,
                                    std::int32_t public_score,
                                    std::int32_t threshold) noexcept {
    if (public_score >= threshold + rules.score.forecast_margin) {
        return Forecast::Likely;
    }
    if (public_score < threshold - rules.score.forecast_margin) {
        return Forecast::Unlikely;
    }
    return Forecast::Unclear;
}

TermBounds term_bounds(const MarriageRules& rules, ScoreTerm term) noexcept {
    const MarriageScoreRules& r = rules.score;
    switch (term) {
        case ScoreTerm::HonorGap: {
            const std::int32_t limit = scale_permille(r.honor_gap_limit, r.honor_weight_permille);
            return {-limit, limit};
        }
        case ScoreTerm::RankGap:
            return {-r.rank_step_penalty * static_cast<std::int32_t>(kMarriageRankCount - 1), 0};
        case ScoreTerm::Dowry:
            return {-r.dowry_points_cap, r.dowry_points_cap};
        case ScoreTerm::Relation: {
            const std::int32_t limit = scale_permille(kMaxRelationPoints, r.relation_weight_permille);
            return {-limit, limit};
        }
        case ScoreTerm::OpinionOfProposer: {
            const std::int32_t limit = scale_permille(kMaxOpinionPoints, r.opinion_weight_permille);
            return {-limit, limit};
        }
        case ScoreTerm::MemberQuality: {
            // Health and fertility 0...100 and the sum of the skills 0...100 (parts truncate toward zero).
            TermBounds bounds;
            bounds.min = scale_permille(-r.health_neutral, r.health_weight_permille) +
                         scale_permille(-r.fertility_neutral, r.fertility_weight_permille) +
                         scale_permille(-r.skills_neutral, r.skills_weight_permille);
            bounds.max = scale_permille(100 - r.health_neutral, r.health_weight_permille) +
                         scale_permille(100 - r.fertility_neutral, r.fertility_weight_permille) +
                         scale_permille(100 - r.skills_neutral, r.skills_weight_permille);
            return bounds;
        }
        case ScoreTerm::AgeGap:
            return {-r.age_gap_penalty * r.age_gap_years_cap, 0};
        case ScoreTerm::External:
            return {-r.political_gain_cap - r.faith_penalty_cap, r.political_gain_cap};
    }
    return {};
}

TermBounds score_bounds(const MarriageRules& rules) noexcept {
    TermBounds total;
    for (std::size_t i = 0; i < kScoreTermCount; ++i) {
        const TermBounds bounds = term_bounds(rules, static_cast<ScoreTerm>(i));
        total.min += bounds.min;
        total.max += bounds.max;
    }
    return total;
}

Kopecks
standard_dowry(const World& world, const MarriageRules& rules, DynastyId bride_house, Breakdown* explain) {
    const MarriageMoneyRules& m = rules.money;
    const std::int32_t honor = world.exists(bride_house) ? world.dynasties().honor[bride_house.index()] : 0;
    const Kopecks surcharge = static_cast<Kopecks>(std::max(0, honor)) * m.dowry_per_honor_kop;
    const Kopecks dowry = std::clamp<Kopecks>(m.dowry_base_kop + surcharge, m.dowry_min_kop, m.dowry_max_kop);
    if (explain != nullptr) {
        explain->begin(marriage_term::kDowryTotal, Unit::Kopecks, dowry);
        static_cast<void>(explain->add_term(economy::kRootNode, marriage_term::kDowryBase, m.dowry_base_kop));
        static_cast<void>(explain->add_term(economy::kRootNode, marriage_term::kDowryHonor, surcharge));
        static_cast<void>(explain->add_remainder(economy::kRootNode, marriage_term::kDowryLimit));
    }
    return dowry;
}

std::optional<WidowDowry>
widow_dowry(const World& world, CharacterId bride, DynastyId groom_house, Breakdown* explain) {
    return widow_dowry(world.family_marriage_of(bride), bride, groom_house, explain);
}

std::optional<WidowDowry>
widow_dowry(const family::Marriage* latest, CharacterId bride, DynastyId groom_house, Breakdown* explain) {
    if (latest == nullptr || latest->bride != bride || latest->state != family::MarriageState::Widowed) {
        return std::nullopt;
    }
    const Kopecks amount = latest->groom_house == groom_house
                               ? 0
                               : std::clamp<Kopecks>(latest->claim_kop, 0, economy::kMaxPostingKop);
    if (explain != nullptr) {
        explain->begin(marriage_term::kDowryTotal, Unit::Kopecks, amount);
        static_cast<void>(
            explain->add_term(economy::kRootNode, marriage_term::kDowryWidowClaim, latest->claim_kop));
        static_cast<void>(explain->add_remainder(economy::kRootNode, marriage_term::kDowryLimit));
    }
    return WidowDowry{amount, latest->groom_house, latest->id};
}

Kopecks envoy_cost(const MarriageRules& rules, bool dispensation, Breakdown* explain) {
    const MarriageMoneyRules& m = rules.money;
    const Kopecks fee = dispensation ? m.dispensation_fee_kop : 0;
    const Kopecks cost = m.envoy_road_kop + m.envoy_gifts_kop + fee;
    if (explain != nullptr) {
        explain->begin(marriage_term::kEnvoyTotal, Unit::Kopecks, cost);
        static_cast<void>(explain->add_term(economy::kRootNode, marriage_term::kEnvoyRoad, m.envoy_road_kop));
        static_cast<void>(
            explain->add_term(economy::kRootNode, marriage_term::kEnvoyGifts, m.envoy_gifts_kop));
        static_cast<void>(explain->add_term(economy::kRootNode, marriage_term::kEnvoyDispensation, fee));
    }
    return cost;
}

}  // namespace pat::sim
