#include "pat/content/portfolio_content.hpp"

#include "pat/data/court_schemas.hpp"

#include <algorithm>
#include <format>
#include <map>

#include "typed_accessors.hpp"

namespace pat::content {
namespace {
sim::PortfolioTarget target_of(const data::TypedBlock& b) {
    const auto* v = detail::value_of<data::EnumValue>(b, "target");
    return v ? static_cast<sim::PortfolioTarget>(v->index) : sim::PortfolioTarget::None;
}
class PortfolioBuilder {
public:
    explicit PortfolioBuilder(const data::ContentRegistry& registry)
        : registry_(registry), errors_(registry) {}
    PortfolioRulesResult build() {
        const auto* balance = errors_.single_object(data::kPortfolioBalanceKind);
        if (balance) {
#define PAT_READ(name, value, lo, hi) rules_.name = detail::i32_of(*balance, #name);
            PAT_PORTFOLIO_BALANCE_FIELDS(PAT_READ)
#undef PAT_READ
            detail::read_i32_array(errors_, *balance, balance->object.body, "bands", rules_.bands);
        }
        if (const auto* table = registry_.table(data::kPortfolioKind)) {
            for (const auto& object : table->objects())
                read(object);
        }
        std::ranges::sort(rules_.portfolios, {}, &sim::PortfolioDef::office);
        if (errors_.empty()) {
            if (const auto checked = sim::validate(rules_); !checked)
                report(checked.error(), balance);
        }
        if (!errors_.empty())
            return PortfolioRulesResult::err(errors_.take());
        return PortfolioRulesResult::ok(std::move(rules_));
    }

private:
    const data::ContentRegistry& registry_;
    ErrorSink errors_;
    sim::PortfolioRules rules_;
    sim::PortfolioEffects
    read_effects(const data::ContentObject& object, const data::TypedBlock& body, std::string_view name) {
        sim::PortfolioEffects out;
        if (const auto* map = detail::value_of<data::TypedMap>(body, name)) {
            for (const auto& f : map->entries) {
                const auto it =
                    std::ranges::find(sim::kPortfolioEffects, f.name, &sim::PortfolioEffectDef::key);
                if (it == sim::kPortfolioEffects.end()) {
                    errors_.fail(object, f.pos, std::format("unknown portfolio effect '{}'", f.name));
                    continue;
                }
                out.emplace(it->effect, *f.value.get_if<std::int64_t>());
            }
        }
        return out;
    }
    void read(const data::ContentObject& object) {
        const auto& body = object.object.body;
        sim::PortfolioDef p;
        p.id = object.object.id;
        const auto* office_ref = detail::value_of<data::RefValue>(body, "office");
        const auto* skill_ref = detail::value_of<data::RefValue>(body, "skill");
        const auto* office = office_ref ? registry_.find("office", office_ref->id) : nullptr;
        const auto* skill = skill_ref ? registry_.find("skill", skill_ref->id) : nullptr;
        if (!office || !skill) {
            errors_.fail(object, object.object.pos, "unknown office or skill reference");
            return;
        }
        p.office = static_cast<std::uint8_t>(detail::i32_of(*office, "slot"));
        const auto skill_slot = detail::i32_of(*skill, "slot");
        if (skill_slot < 0 || skill_slot >= static_cast<std::int32_t>(sim::kCourtSkillCount)) {
            errors_.fail(object, detail::field_pos(object, "skill"), "unknown skill slot");
            return;
        }
        p.skill = static_cast<std::uint8_t>(skill_slot);
        p.domain = static_cast<sim::PortfolioDomain>(1U << detail::enum_index_of(object, "domain"));
        p.weight = detail::i32_of(object, "weight");
        p.inertia_months = detail::i32_of(object, "inertia_months");
        const auto office_from = detail::date_of(office->object.body, "from_date");
        const auto office_to = detail::date_of(office->object.body, "to_date");
        p.from_date = detail::date_of(body, "from_date");
        if (p.from_date == sim::kNoDate)
            p.from_date = office_from;
        if ((office_from != sim::kNoDate && p.from_date < office_from) ||
            (office_to != sim::kNoDate && p.from_date != sim::kNoDate && p.from_date > office_to))
            errors_.fail(object,
                         detail::field_pos(object, "from_date"),
                         "portfolio from_date is outside the office date window");
        std::map<std::string, std::uint8_t, std::less<>> indices;
        for (const auto& f : body.fields) {
            if (f.name == "course") {
                if (!indices.emplace(f.label, static_cast<std::uint8_t>(p.courses.size())).second)
                    errors_.fail(object, f.pos, "duplicate course id '" + f.label + "'");
                sim::PortfolioCourseDef c;
                c.id = f.label;
                const auto& b = *f.value.get_if<data::TypedBlock>();
                c.target = target_of(b);
                c.mods = read_effects(object, b, "mods");
                c.favor_per_month_x100 = detail::i32_of(b, "favor_per_month_x100");
                c.noise_x100 = detail::i32_of(b, "noise_x100");
                c.target_opinion = detail::i32_of(b, "target_opinion");
                p.courses.push_back(std::move(c));
            } else if (f.name == "order") {
                const auto& b = *f.value.get_if<data::TypedBlock>();
                sim::PortfolioOrderDef o;
                o.id = f.label;
                o.target = target_of(b);
                o.cooldown_days = detail::i32_of(b, "cooldown_days");
                o.noise_x100 = detail::i32_of(b, "noise_x100");
                o.min_unrest = detail::i32_of(b, "min_unrest");
                if (const auto* ai = detail::value_of<bool>(b, "ai_only"))
                    o.ai_only = *ai;
                if (const auto* cost = detail::block_of(b, "cost")) {
                    o.cost.money_kop = detail::int_of(*cost, "money_kop");
                    o.cost.influence_x100 = detail::i32_of(*cost, "influence_x100");
                    o.cost.favor_x100 = detail::i32_of(*cost, "favor_x100");
                    o.cost.fee_permille = detail::i32_of(*cost, "fee_permille");
                }
                o.effect = read_effects(object, b, "effect");
                p.orders.push_back(std::move(o));
            }
        }
        const auto resolve = [&](std::string_view id, data::SourcePos pos) -> std::uint8_t {
            const auto it = indices.find(id);
            if (it != indices.end())
                return it->second;
            errors_.fail(object, pos, std::format("unknown course '{}'", id));
            return 0;
        };
        p.default_course =
            resolve(detail::text_of(object, "default_course"), detail::field_pos(object, "default_course"));
        std::size_t n = 0;
        for (const auto& f : body.fields) {
            if (f.name != "course")
                continue;
            const auto& b = *f.value.get_if<data::TypedBlock>();
            p.courses[n++].rollback_to = resolve(*detail::value_of<std::string>(b, "rollback_to"),
                                                 detail::key_pos(b, "rollback_to", f.pos));
        }
        rules_.portfolios.push_back(std::move(p));
    }
    void report(const sim::CourtRulesError& error, const data::ContentObject* balance) {
        const data::ContentObject* object = balance;
        auto path = std::string_view(error.field);
        const auto take_index = [&](std::string_view prefix, std::size_t count) -> std::size_t {
            if (!path.starts_with(prefix))
                return count;
            path.remove_prefix(prefix.size());
            std::size_t index = 0;
            while (!path.empty() && path.front() >= '0' && path.front() <= '9') {
                index = index * 10 + static_cast<std::size_t>(path.front() - '0');
                path.remove_prefix(1);
            }
            if (path.starts_with("]"))
                path.remove_prefix(1);
            if (path.starts_with("."))
                path.remove_prefix(1);
            return index;
        };
        const auto index = take_index("portfolios[", rules_.portfolios.size());
        if (index < rules_.portfolios.size())
            object = registry_.find(data::kPortfolioKind, rules_.portfolios[index].id);
        if (!object) {
            errors_.fail_general(error.message);
            return;
        }
        auto pos = object->object.pos;
        const data::TypedBlock* body = &object->object.body;
        for (const auto name : {"course", "order"}) {
            const auto n = take_index(std::string(name) + "[", 1000);
            if (n == 1000)
                continue;
            std::size_t at = 0;
            for (const auto& f : body->fields) {
                if (f.name == name && at++ == n) {
                    pos = f.pos;
                    body = f.value.get_if<data::TypedBlock>();
                    break;
                }
            }
        }
        while (body && !path.empty()) {
            const auto dot = path.find('.');
            const auto name = path.substr(0, dot);
            pos = detail::key_pos(*body, name, pos);
            if (dot == std::string_view::npos)
                break;
            if (const auto* map = detail::value_of<data::TypedMap>(*body, name)) {
                for (const auto& f : map->entries)
                    if (f.name == path.substr(dot + 1))
                        pos = f.pos;
                break;
            }
            body = detail::block_of(*body, name);
            path.remove_prefix(dot + 1);
        }
        errors_.fail(*object, pos, error.field + ": " + error.message);
    }
};
}  // namespace
PortfolioRulesResult build_portfolio_rules(const data::ContentRegistry& registry) {
    return PortfolioBuilder(registry).build();
}
}  // namespace pat::content
