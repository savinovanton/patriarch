#include "pat/content/opening_crisis.hpp"

#include "pat/content/scenario_content.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/stance.hpp"
#include "pat/sim/crisis_rules.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {
namespace {

namespace crisis = sim::crisis;
using Result = core::Result<std::optional<OpeningCrisis>>;
using detail::block_of;
using detail::key_pos;
using detail::list_of;
using detail::value_of;

std::optional<std::int32_t>
integer_in(const data::TypedBlock& block, std::string_view key, std::int32_t low, std::int32_t high) {
    const auto* value = value_of<std::int64_t>(block, key);
    if (value == nullptr || *value < low || *value > high) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(*value);
}

Result invalid(const ScenarioDomainObject& row, data::SourcePos pos, std::string message) {
    return Result::err({1, std::format("{}:{}:{}: {}", row.file, pos.line, pos.column, message)});
}

std::uint8_t initial_suspicion_band(std::int32_t value, const crisis::CrisisBalance& balance) {
    const std::array thresholds{
        balance.suspicion_band_low, balance.suspicion_band_mid, balance.suspicion_band_high};
    return static_cast<std::uint8_t>(std::ranges::count_if(
        thresholds, [value](std::int32_t threshold) { return value >= threshold * 100; }));
}

}  // namespace

Result read_opening_crisis(const ScenarioDefinition& definition,
                           const ScenarioPeopleSetup& setup,
                           const crisis::CrisisRules& rules) {
    const auto is_crisis = [](const ScenarioDomainObject& row) {
        return row.object.kind == data::kScenarioCrisisKind;
    };
    const auto& domains = definition.domain_objects;
    const auto first = std::ranges::find_if(domains, is_crisis);
    if (first == domains.end()) {
        return Result::ok(std::nullopt);
    }
    if (const auto extra = std::find_if(first + 1, domains.end(), is_crisis); extra != domains.end()) {
        return invalid(*extra, extra->object.pos, "a scenario may declare only one scenario_crisis object");
    }

    const auto& body = first->object.body;
    const auto pos = first->object.pos;
    constexpr auto max_points = crisis::kMaxPointsX100;
    const auto stability = integer_in(body, "stability_x100", 0, max_points);
    const auto authority = integer_in(body, "authority_x100", 0, max_points);
    constexpr auto max_years = 2 * sim::kSaneDateLimit / 365 + 1;
    const auto protect_years = integer_in(body, "protect_years", 0, max_years);
    const auto band = integer_in(body, "band", 0, crisis::kMaxStabilityBand);
    const auto phase = integer_in(body, "phase", 0, crisis::kMaxPhase);
    const auto* at_war = value_of<bool>(body, "at_war");
    if (!stability || !authority || !band || !phase || !at_war) {
        return invalid(*first, pos, "invalid realm values in scenario_crisis");
    }

    const auto& world = setup.world;
    const auto crown = setup.dynasties.find(definition.crown);
    const auto emperor = setup.people.find(definition.emperor);
    if (crown == setup.dynasties.end() || emperor == setup.people.end() || !world.exists(crown->second) ||
        !world.is_alive(emperor->second) ||
        world.characters().dynasty[emperor->second.index()] != crown->second) {
        return invalid(*first, pos, "scenario_crisis requires a living manifest emperor of the crown house");
    }
    const auto start = definition.start_date;
    if (!protect_years) {
        return invalid(
            *first, key_pos(body, "protect_years", pos), "opening protection duration is out of range");
    }
    if (!sim::is_sane_date(start)) {
        return invalid(*first, pos, "opening crisis start date is out of range");
    }
    const auto protection =
        *protect_years == 0 ? sim::kNoDate : sim::date_plus_months(start, 12 * *protect_years);
    if (!sim::is_sane_date_or_none(protection)) {
        return invalid(
            *first, key_pos(body, "protect_years", pos), "opening protection date is out of range");
    }

    OpeningCrisis opening;
    auto& realm = opening.realm;
    realm.enabled = 1;
    realm.throne_house = realm.line_house = crown->second;
    realm.emperor = emperor->second;
    realm.reign_start = realm.phase_since = start;
    realm.protect_until = protection;
    realm.stability_x100 = *stability;
    realm.authority_x100 = *authority;
    realm.band = static_cast<std::uint8_t>(*band);
    realm.phase = realm.max_phase = static_cast<std::uint8_t>(*phase);
    realm.flags = *at_war ? crisis::kRealmAtWar : 0;

    const auto* components = block_of(body, "components_x100");
    const auto components_pos = key_pos(body, "components_x100", pos);
    if (!components) {
        return invalid(*first, components_pos, "missing opening stability components");
    }
    static_assert(data::kOpeningCrisisComponentKeys.size() == crisis::kStabilitySlots);
    for (std::size_t i = 0; i < data::kOpeningCrisisComponentKeys.size(); ++i) {
        const auto key = data::kOpeningCrisisComponentKeys[i];
        const auto amount =
            integer_in(*components, key, -max_points, i == crisis::kLegacySlot ? 0 : max_points);
        if (!amount) {
            return invalid(*first,
                           key_pos(*components, key, components_pos),
                           std::format("invalid opening stability component '{}'", key));
        }
        realm.contrib_x100[i] = *amount;
    }
    if (crisis::stability_total(rules.balance, realm.contrib_x100) != realm.stability_x100) {
        return invalid(
            *first,
            components_pos,
            "opening stability must equal the balance base plus its components, clamped to 0..10000");
    }
    realm.target_x100 = realm.contrib_x100;

    const auto* projects = block_of(body, "projects");
    const auto projects_pos = key_pos(body, "projects", pos);
    if (!projects) {
        return invalid(*first, projects_pos, "missing opening agenda projects");
    }
    constexpr std::array project_kinds{
        crisis::ProjectKind::War, crisis::ProjectKind::Taxes, crisis::ProjectKind::Purges};
    static_assert(data::kOpeningCrisisProjectKeys.size() == project_kinds.size());
    for (std::size_t i = 0; i < project_kinds.size(); ++i) {
        const auto key = data::kOpeningCrisisProjectKeys[i];
        const auto* project = rules.find_project(project_kinds[i]);
        const auto level =
            project ? integer_in(*projects,
                                 key,
                                 std::max<std::int32_t>(project->level_min, crisis::kMinAgendaLevel),
                                 std::min<std::int32_t>(project->level_max, crisis::kMaxAgendaLevel))
                    : std::nullopt;
        if (!level) {
            return invalid(*first,
                           key_pos(*projects, key, projects_pos),
                           std::format("opening level for project '{}' is outside the crisis rules", key));
        }
        realm.agenda[i] = {project->slot, static_cast<std::int8_t>(*level), start, 0};
    }

    if (const auto* stances = list_of(body, "stances")) {
        if (stances->size() > crisis::kMaxStances) {
            return invalid(*first, key_pos(body, "stances", pos), "too many opening stance rows");
        }
        for (const auto& entry : *stances) {
            const auto* row = entry.get_if<data::TypedBlock>();
            const auto* ref = row ? value_of<data::RefValue>(*row, "house") : nullptr;
            const auto found =
                ref && ref->kind == "dynasty" ? setup.dynasties.find(ref->id) : setup.dynasties.end();
            if (found == setup.dynasties.end() || !world.exists(found->second) ||
                world.dynasty_extinct(found->second)) {
                return invalid(*first, entry.pos, "an opening stance must name a living scenario house");
            }
            const auto house = found->second;
            if (std::ranges::find(opening.stances, house, &crisis::StanceRow::dynasty) !=
                opening.stances.end()) {
                return invalid(
                    *first, entry.pos, std::format("duplicate opening stance for house '{}'", ref->id));
            }
            const auto loyalty = integer_in(*row, "loyalty_x100", -max_points, max_points);
            const auto suspicion = row->find("suspicion_x100")
                                       ? integer_in(*row, "suspicion_x100", 0, max_points)
                                       : std::optional<std::int32_t>{0};
            if (!loyalty || !suspicion) {
                return invalid(*first, entry.pos, "opening loyalty or suspicion is out of range");
            }
            opening.stances.push_back({house,
                                       crisis::starting_stance(world, rules.balance, house, *loyalty),
                                       *loyalty,
                                       start,
                                       sim::kNoDate});
            if (*suspicion != 0) {
                opening.suspicions.push_back(
                    {house, *suspicion, initial_suspicion_band(*suspicion, rules.balance), start});
            }
        }
    }
    return Result::ok(std::move(opening));
}

}  // namespace pat::content
