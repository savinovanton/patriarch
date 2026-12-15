#include "pat/sim/court/portfolio_rules.hpp"
#include "pat/sim/rules_check.hpp"

#include <algorithm>
#include <format>
#include <set>
namespace pat::sim {
namespace {
constexpr std::int32_t kStandardOrderInfluenceX100 = 200;
}  // namespace

const PortfolioDef* PortfolioRules::find(std::uint8_t office) const noexcept {
    const auto it = std::ranges::find(portfolios, office, &PortfolioDef::office);
    return it == portfolios.end() ? nullptr : &*it;
}
PortfolioRules PortfolioRules::defaults() {
    PortfolioRules rules;
    {
        PortfolioDef p;
        p.id = "tsarevich_tutor";
        p.office = 3;
        p.skill = 4;
        p.domain = PortfolioDomain::Education;
        p.weight = 8;
        p.inertia_months = 12;
        p.courses.push_back(PortfolioCourseDef{"standard", 0, PortfolioTarget::None, {}, 0, 0, 0});
        p.courses.push_back(PortfolioCourseDef{
            "stewardship", 0, PortfolioTarget::None, {{PortfolioEffect::EducationFocus, 0}}, 0, 0, 0});
        p.courses.push_back(PortfolioCourseDef{
            "martial", 0, PortfolioTarget::None, {{PortfolioEffect::EducationFocus, 2}}, 0, 100, 0});
        p.courses.push_back(PortfolioCourseDef{
            "diplomacy", 0, PortfolioTarget::None, {{PortfolioEffect::EducationFocus, 1}}, 0, 0, 0});
        p.courses.push_back(PortfolioCourseDef{"learning",
                                               0,
                                               PortfolioTarget::None,
                                               {{PortfolioEffect::EducationFocus, 4},
                                                {PortfolioEffect::EducationRatePermille, 1250},
                                                {PortfolioEffect::NobilityOpinionX100, -20}},
                                               0,
                                               0,
                                               0});
        p.orders.push_back(PortfolioOrderDef{"befriend",
                                             PortfolioTarget::Dynasty,
                                             {40000, kStandardOrderInfluenceX100, 0, 0},
                                             360,
                                             200,
                                             0,
                                             false,
                                             {{PortfolioEffect::Opinion, 10}}});
        p.orders.push_back(
            PortfolioOrderDef{"intensive_lessons",
                              PortfolioTarget::None,
                              {30000, kStandardOrderInfluenceX100, 0, 0},
                              180,
                              0,
                              0,
                              false,
                              {{PortfolioEffect::Education, 8}, {PortfolioEffect::Stress, 6}}});
        p.orders.push_back(PortfolioOrderDef{"turn_against",
                                             PortfolioTarget::Dynasty,
                                             {40000, 0, 200, 0},
                                             360,
                                             600,
                                             0,
                                             true,
                                             {{PortfolioEffect::Opinion, -10}}});
        rules.portfolios.push_back(std::move(p));
    }
    {
        PortfolioDef p;
        p.id = "governor";
        p.office = 6;
        p.skill = 0;
        p.domain = PortfolioDomain::Province;
        p.weight = 6;
        p.inertia_months = 6;
        p.from_date = Date::from_ymd(1708, 12, 18);
        p.courses.push_back(PortfolioCourseDef{"standard", 0, PortfolioTarget::None, {}, 0, 0, 0});
        p.courses.push_back(
            PortfolioCourseDef{"tax_collection",
                               0,
                               PortfolioTarget::None,
                               {{PortfolioEffect::TaxShift, 1}, {PortfolioEffect::Control, -2}},
                               50,
                               100,
                               0});
        p.courses.push_back(PortfolioCourseDef{
            "relief", 0, PortfolioTarget::None, {{PortfolioEffect::TaxShift, -1}}, -30, 0, 0});
        p.courses.push_back(PortfolioCourseDef{"firm_hand",
                                               0,
                                               PortfolioTarget::None,
                                               {{PortfolioEffect::Control, 8}, {PortfolioEffect::Mood, -3}},
                                               0,
                                               100,
                                               0});
        p.courses.push_back(PortfolioCourseDef{"feeding",
                                               0,
                                               PortfolioTarget::None,
                                               {{PortfolioEffect::FeedingPermille, 80},
                                                {PortfolioEffect::CorruptionPermille, 50},
                                                {PortfolioEffect::Mood, -2}},
                                               0,
                                               500,
                                               0});
        p.orders.push_back(
            PortfolioOrderDef{"pacify",
                              PortfolioTarget::Province,
                              {50000, kStandardOrderInfluenceX100, 0, 0},
                              365,
                              200,
                              40,
                              false,
                              {{PortfolioEffect::Unrest, -15}, {PortfolioEffect::Control, 5}}});
        p.orders.push_back(PortfolioOrderDef{"inspect_collectors",
                                             PortfolioTarget::Province,
                                             {40000, kStandardOrderInfluenceX100, 0, 0},
                                             270,
                                             0,
                                             0,
                                             false,
                                             {{PortfolioEffect::CorruptionPermille, -50}}});
        rules.portfolios.push_back(std::move(p));
    }
    {
        PortfolioDef p;
        p.id = "treasurer";
        p.office = 11;
        p.skill = 0;
        p.domain = PortfolioDomain::Treasury;
        p.weight = 12;
        p.inertia_months = 6;
        p.courses.push_back(PortfolioCourseDef{"standard", 0, PortfolioTarget::None, {}, 0, 0, 0});
        p.courses.push_back(
            PortfolioCourseDef{"lenient",
                               0,
                               PortfolioTarget::None,
                               {{PortfolioEffect::CrownTaxShift, -1}, {PortfolioEffect::QuotaPermille, 850}},
                               -40,
                               0,
                               0});
        p.courses.push_back(
            PortfolioCourseDef{"strict",
                               0,
                               PortfolioTarget::None,
                               {{PortfolioEffect::CrownTaxShift, 1}, {PortfolioEffect::QuotaPermille, 1150}},
                               60,
                               100,
                               0});
        p.courses.push_back(PortfolioCourseDef{
            "patronage",
            0,
            PortfolioTarget::Dynasty,
            {{PortfolioEffect::LoanRatePermille, 700}, {PortfolioEffect::LoanLimitPermille, 1250}},
            0,
            600,
            0});
        p.courses.push_back(PortfolioCourseDef{
            "squeeze",
            0,
            PortfolioTarget::Dynasty,
            {{PortfolioEffect::LoanRatePermille, 1300}, {PortfolioEffect::LoanLimitPermille, 750}},
            0,
            400,
            -1});
        p.orders.push_back(PortfolioOrderDef{"defer_quota",
                                             PortfolioTarget::Dynasty,
                                             {0, 0, 400, 0},
                                             360,
                                             300,
                                             0,
                                             false,
                                             {{PortfolioEffect::DeferQuotaDays, 30}}});
        p.orders.push_back(PortfolioOrderDef{
            "emergency_loan",
            PortfolioTarget::Dynasty,
            {0, 0, 200, 20},
            270,
            400,
            0,
            false,
            {{PortfolioEffect::LoanKop, 500000}, {PortfolioEffect::LoanRatePermille, 500}}});
        p.orders.push_back(
            PortfolioOrderDef{"audit",
                              PortfolioTarget::Province,
                              {60000, kStandardOrderInfluenceX100, 0, 0},
                              180,
                              100,
                              0,
                              false,
                              {{PortfolioEffect::CorruptionPermille, -50}, {PortfolioEffect::Control, 4}}});
        rules.portfolios.push_back(std::move(p));
    }
    return rules;
}

core::Result<void, CourtRulesError> validate(const PortfolioRules& rules) {
    using Check = core::Result<void, CourtRulesError>;
    const auto fail = [](std::string field, std::string message) {
        return rules_check::fail<CourtRulesError>(std::move(message), std::move(field));
    };
#define PAT_CHECK(name, value, lo, hi)                                                                       \
    PAT_RULES_CHECK(rules_check::in_range<CourtRulesError>(#name, rules.name, lo, hi));
    PAT_PORTFOLIO_BALANCE_FIELDS(PAT_CHECK)
#undef PAT_CHECK
    if (rules.refuse_below >= rules.full_at)
        return fail("refuse_below", "refuse_below must be less than full_at");
    if (rules.bands[0] < 0 || rules.bands[0] >= rules.bands[1] || rules.bands[1] >= rules.bands[2] ||
        rules.bands[2] > 10000)
        return fail("bands", "expected three strictly increasing pressure bands in 0...10000");
    std::set<std::string> ids;
    std::uint8_t previous = 0;
    for (std::size_t i = 0; i < rules.portfolios.size(); ++i) {
        const auto& p = rules.portfolios[i];
        const auto path = std::format("portfolios[{}].", i);
        if (p.office <= previous || p.office > kMaxOfficeTypes)
            return fail(path + "office", "office slots must be unique and ascending in 1...63");
        previous = p.office;
        if (p.id.empty() || !ids.insert(p.id).second)
            return fail(path + "id", "portfolio ids must be nonempty and unique");
        if (p.domain != PortfolioDomain::Treasury && p.domain != PortfolioDomain::Education &&
            p.domain != PortfolioDomain::Province)
            return fail(path + "domain", "unknown portfolio domain");
        if (p.skill >= kCourtSkillCount)
            return fail(path + "skill", "unknown skill slot");
        PAT_RULES_CHECK(rules_check::in_range<CourtRulesError>(path + "weight", p.weight, 0, 10000));
        PAT_RULES_CHECK(
            rules_check::in_range<CourtRulesError>(path + "inertia_months", p.inertia_months, 0, 36));
        if (p.courses.size() < 2 || p.courses.size() > 8)
            return fail(path + "course", "expected 2...8 courses");
        if (p.orders.size() > 4)
            return fail(path + "order", "expected 0...4 orders");
        if (p.default_course >= p.courses.size())
            return fail(path + "default_course", "default_course does not exist");
        const auto effects =
            [&](const PortfolioEffects& values, PortfolioEffectUse use, const std::string& field) -> Check {
            for (const auto& [key, value] : values) {
                const auto it = std::ranges::find(kPortfolioEffects, key, &PortfolioEffectDef::effect);
                if (it == kPortfolioEffects.end() || !(it->domains & static_cast<std::uint8_t>(p.domain)) ||
                    !(it->uses & static_cast<std::uint8_t>(use)))
                    return fail(field, "effect is not permitted for this domain and use");
                PAT_RULES_CHECK(rules_check::in_range<CourtRulesError>(
                    field + "." + std::string(it->key), value, it->min, it->max));
            }
            return Check::ok();
        };
        std::set<std::string> courses;
        for (std::size_t j = 0; j < p.courses.size(); ++j) {
            const auto& c = p.courses[j];
            const auto field = path + std::format("course[{}].", j);
            if (c.id.empty() || !courses.insert(c.id).second)
                return fail(field + "id", "course ids must be nonempty and unique");
            const bool targeted = c.target == PortfolioTarget::Dynasty;
            if (c.target != PortfolioTarget::None && (!targeted || p.domain != PortfolioDomain::Treasury))
                return fail(field + "target", "course target is not permitted for this domain");
            if (c.target_opinion != 0 && !targeted)
                return fail(field + "target_opinion", "target opinion requires dynasty target");
            if ((c.mods.contains(PortfolioEffect::LoanRatePermille) ||
                 c.mods.contains(PortfolioEffect::LoanLimitPermille)) &&
                !targeted)
                return fail(field + "target", "loan modifiers require dynasty target");
            PAT_RULES_CHECK(rules_check::in_range<CourtRulesError>(
                field + "favor_per_month_x100", c.favor_per_month_x100, -10000, 10000));
            PAT_RULES_CHECK(
                rules_check::in_range<CourtRulesError>(field + "noise_x100", c.noise_x100, 0, 1000000));
            PAT_RULES_CHECK(rules_check::in_range<CourtRulesError>(
                field + "target_opinion", c.target_opinion, -100, 100));
            PAT_RULES_CHECK(effects(c.mods, PortfolioEffectUse::Course, field + "mods"));
            auto at = static_cast<std::uint8_t>(j);
            for (int step = 0; at != p.default_course || step == 0; ++step) {
                if (at >= p.courses.size() || step >= 3)
                    return fail(field + "rollback_to", "rollback must reach default within three steps");
                const auto next = p.courses[at].rollback_to;
                if (at == p.default_course) {
                    if (next != at)
                        return fail(field + "rollback_to", "default course must roll back to itself");
                    break;
                }
                at = next;
            }
        }
        std::set<std::string> orders;
        for (std::size_t j = 0; j < p.orders.size(); ++j) {
            const auto& o = p.orders[j];
            const auto field = path + std::format("order[{}].", j);
            if (o.id.empty() || !orders.insert(o.id).second)
                return fail(field + "id", "order ids must be nonempty and unique");
            bool target_ok = false;
            switch (p.domain) {
                case PortfolioDomain::Treasury:
                    target_ok = o.target == PortfolioTarget::Dynasty || o.target == PortfolioTarget::Province;
                    break;
                case PortfolioDomain::Education:
                    target_ok = o.target == PortfolioTarget::None || o.target == PortfolioTarget::Dynasty;
                    break;
                case PortfolioDomain::Province:
                    target_ok = o.target == PortfolioTarget::Province;
                    break;
            }
            if (!target_ok)
                return fail(field + "target", "order target is not permitted for this domain");
            for (const auto& [effect, value] : o.effect) {
                (void)value;
                const auto expected =
                    effect == PortfolioEffect::LoanKop || effect == PortfolioEffect::LoanRatePermille ||
                            effect == PortfolioEffect::DeferQuotaDays || effect == PortfolioEffect::Opinion
                        ? PortfolioTarget::Dynasty
                    : effect == PortfolioEffect::Education || effect == PortfolioEffect::Stress
                        ? PortfolioTarget::None
                        : PortfolioTarget::Province;
                if (o.target != expected)
                    return fail(field + "target", "order target disagrees with effect target_kind");
            }
            if (o.effect.empty())
                return fail(field + "effect", "order requires an effect");
            PAT_RULES_CHECK(effects(o.effect, PortfolioEffectUse::Order, field + "effect"));
            PAT_RULES_CHECK(rules_check::in_range<CourtRulesError>(
                field + "cost.money_kop", o.cost.money_kop, 0, 100000000));
            PAT_RULES_CHECK(rules_check::in_range<CourtRulesError>(
                field + "cost.influence_x100", o.cost.influence_x100, 0, 10000));
            PAT_RULES_CHECK(rules_check::in_range<CourtRulesError>(
                field + "cost.favor_x100", o.cost.favor_x100, 0, 10000));
            PAT_RULES_CHECK(rules_check::in_range<CourtRulesError>(
                field + "cost.fee_permille", o.cost.fee_permille, 0, 1000));
            PAT_RULES_CHECK(
                rules_check::in_range<CourtRulesError>(field + "cooldown_days", o.cooldown_days, 1, 36500));
            PAT_RULES_CHECK(
                rules_check::in_range<CourtRulesError>(field + "noise_x100", o.noise_x100, 0, 1000000));
            PAT_RULES_CHECK(
                rules_check::in_range<CourtRulesError>(field + "min_unrest", o.min_unrest, 0, 100));
            if (o.min_unrest != 0 && o.target != PortfolioTarget::Province)
                return fail(field + "min_unrest", "unrest condition requires province target");
            if (o.cost.fee_permille != 0 && !o.effect.contains(PortfolioEffect::LoanKop))
                return fail(field + "cost.fee_permille", "fee requires a loan effect");
        }
    }
    return Check::ok();
}
}  // namespace pat::sim
