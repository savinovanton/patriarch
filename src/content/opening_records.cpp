#include "pat/content/court_content.hpp"
#include "pat/content/economy_content.hpp"
#include "pat/data/court_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <optional>
#include <utility>

#include "opening_court.hpp"
#include "opening_data.hpp"
#include "opening_economy.hpp"
#include "scenario_opening.hpp"
#include "typed_accessors.hpp"

namespace pat::content::detail {
namespace {

bool court_record(const data::ContentObject* object) {
    return object->object.kind == data::kOfficeAssignKind || object->object.kind == data::kOfficeSeatKind;
}

const sim::OfficeDef& office_type(const data::ContentRegistry& registry,
                                  const sim::CourtRules& rules,
                                  const data::ContentObject& object) {
    const auto& id = value_of<data::RefValue>(object.object.body, "type")->id;
    const auto& office = *registry.find(data::kOfficeKind, id);
    return *rules.find_office(static_cast<sim::court::OfficeTypeId>(i32_of(office, "slot")));
}

std::optional<OpeningCourt::Seat> read_assignment_seat(OpeningCourt::Seat seat,
                                                       const sim::OfficeDef& office,
                                                       const data::ContentObject& object,
                                                       ErrorSink& errors) {
    const auto* field = value_of<data::RulesValue>(object.object.body, "locus");
    const auto* locus = field != nullptr ? &field->value : nullptr;
    if (office.seats.rule == sim::SeatRule::Fixed) {
        if (locus == nullptr) {
            return seat;
        }
        if (locus->kind == data::ValueKind::Int && locus->integer >= 0 &&
            locus->integer <= std::numeric_limits<std::uint32_t>::max()) {
            seat.locus = static_cast<std::uint32_t>(locus->integer);
            return seat;
        }
        errors.fail(object,
                    locus->pos,
                    data::ErrorCode::ScenarioOffice,
                    "a fixed office needs a nonnegative integer locus");
    } else if (locus != nullptr && locus->kind == data::ValueKind::Ref &&
               data::ref_prefix(*locus) == "province") {
        seat.locus = std::string(data::ref_name(*locus));
        return seat;
    } else {
        errors.fail(object,
                    seat.location.diagnostic.pos,
                    data::ErrorCode::ScenarioOffice,
                    "a regional office needs a province:key locus");
    }
    return std::nullopt;
}

}  // namespace

void read_opening_court(const data::ContentRegistry& registry,
                        std::span<const data::ContentObject* const> domains,
                        const ScenarioDefinition& definition,
                        OpeningCourt& court,
                        ErrorSink& errors) {
    if (std::ranges::none_of(domains, court_record)) {
        return;
    }
    if (definition.legacy_demo) {
        for (const auto* object : domains) {
            if (court_record(object)) {
                errors.fail(*object,
                            object->object.pos,
                            data::ErrorCode::ScenarioOffice,
                            "opening court records require a dynasty scenario");
            }
        }
        return;
    }
    auto rules = build_court_rules(registry);
    if (!rules) {
        for (auto& error : rules.error()) {
            errors.add(std::move(error));
        }
        return;
    }
    court.rules = std::move(rules).value();

    for (const auto* object : domains) {
        if (!court_record(object)) {
            continue;
        }
        const bool vacant = object->object.kind == data::kOfficeSeatKind;
        const auto& body = object->object.body;
        const auto& office = office_type(registry, court.rules, *object);
        const auto locus_pos = field_pos(*object, vacant ? "province" : "locus");
        OpeningCourt::Seat seat{office.slot,
                                std::uint32_t{0},
                                {object->root,
                                 registry.root_name(object->root),
                                 object->file,
                                 {locus_pos, data::ErrorCode::ScenarioOffice, {}}}};
        if (vacant) {
            if (office.seats.rule != sim::SeatRule::Listed ||
                office.appointer != sim::OfficeAppointer::Emperor) {
                errors.fail(*object,
                            field_pos(*object, "type"),
                            data::ErrorCode::ScenarioOffice,
                            "office_seat requires a listed office filled by the emperor");
                continue;
            }
            seat.locus = value_of<data::RefValue>(body, "province")->id;
            court.vacancies.push_back(std::move(seat));
            continue;
        }

        const auto& holder = value_of<data::RulesValue>(body, "holder")->value;
        if (holder.kind != data::ValueKind::Ref || data::ref_prefix(holder) != "person") {
            errors.fail(*object,
                        holder.pos,
                        data::ErrorCode::ScenarioReference,
                        "holder must be a person:house.key reference");
            continue;
        }
        auto assignment_seat = read_assignment_seat(std::move(seat), office, *object, errors);
        if (!assignment_seat) {
            continue;
        }
        const auto* exceptional = value_of<bool>(body, "exceptional");
        court.assignments.push_back({std::move(*assignment_seat),
                                     {std::string(data::ref_name(holder)), holder.pos},
                                     exceptional != nullptr && *exceptional});
    }
}

core::Result<std::vector<ProvinceSeed>> opening_provinces(const data::ContentRegistry& registry) {
    using Result = core::Result<std::vector<ProvinceSeed>>;
    const auto* provinces = registry.table("province");
    if (provinces == nullptr) {
        return Result::err({1, "opening economy requires a province table"});
    }

    std::vector<ProvinceSeed> seeds;
    seeds.reserve(provinces->size());
    for (const auto& definition : provinces->objects()) {
        const auto& fields = definition.object.body;
        const auto* kind = value_of<data::RefValue>(fields, "kind");
        if (kind == nullptr) {
            return Result::err({1, std::format("province '{}' is missing its kind", definition.object.id)});
        }
        const auto province_kind = province_kind_from_key(kind->id);
        if (!province_kind) {
            return Result::err({1, std::format("unknown province kind '{}'", kind->id)});
        }
        const auto* owner = value_of<data::RefValue>(fields, "owner");
        seeds.push_back({definition.object.id, definition.id, *province_kind, owner ? owner->id : ""});
    }
    return Result::ok(std::move(seeds));
}

core::Result<sim::DynastyId> opening_crown_account(const OpeningDynasties& dynasties,
                                                   const sim::economy::EconomyRules& rules,
                                                   std::string_view crown) {
    using Result = core::Result<sim::DynastyId>;
    if (rules.crown_account_mode != sim::economy::CrownAccountMode::EmperorDynasty) {
        return Result::ok(sim::DynastyId{});
    }
    const auto found = dynasties.find(crown);
    if (found == dynasties.end()) {
        return Result::err({1, "the shared crown account requires a crown house"});
    }
    return Result::ok(found->second);
}

core::Result<sim::DynastyId> opening_treasury_owner(const OpeningDynasties& dynasties,
                                                    const M1EconomyContent& economy,
                                                    sim::DynastyId crown_dynasty,
                                                    std::string_view key) {
    using Result = core::Result<sim::DynastyId>;
    const auto dynasty = dynasties.find(key);
    if (dynasty == dynasties.end()) {
        return Result::err({1, std::format("cannot initialize treasury of dynasty '{}'", key)});
    }
    if (dynasty->second == crown_dynasty && economy.crown_treasury_kop != 0) {
        return Result::err({1, std::format("crown treasury and dynasty '{}' seed the same account", key)});
    }
    return Result::ok(dynasty->second);
}

void check_opening_links(const ScenarioDefinition& definition,
                         const ScenarioPeopleSetup& roster,
                         ErrorSink& errors) {
    if (!definition.opening) {
        return;
    }
    const auto& opening = *definition.opening;
    if (opening.rules) {
        const auto crown = opening_crown_account(roster.dynasties, *opening.rules, definition.crown);
        if (!crown) {
            auto error = opening.economy_location;
            error.diagnostic.message = crown.error().message;
            errors.add(std::move(error));
            return;
        }
        for (const auto& account : opening.economy.dynasty_treasuries) {
            const auto owner =
                opening_treasury_owner(roster.dynasties, opening.economy, crown.value(), account.first);
            if (!owner) {
                auto error = opening.economy_location;
                error.diagnostic.message = owner.error().message;
                errors.add(std::move(error));
            }
        }
    }
    const auto check_seat = [&](const OpeningCourt::Seat& seat) {
        const auto* region = std::get_if<std::string>(&seat.locus);
        if (region &&
            std::ranges::find(opening.provinces, *region, &ProvinceSeed::key) == opening.provinces.end()) {
            auto error = seat.location;
            error.diagnostic.code = data::ErrorCode::ScenarioReference;
            error.diagnostic.message = std::format("unknown scenario province '{}'", *region);
            errors.add(std::move(error));
        }
    };
    for (const auto& seat : opening.court.vacancies) {
        check_seat(seat);
    }
    for (const auto& assignment : opening.court.assignments) {
        const auto& seat = assignment.seat;
        const auto& holder = assignment.holder;
        check_seat(seat);
        if (!roster.people.contains(holder.key)) {
            auto error = seat.location;
            error.diagnostic = {holder.pos,
                                data::ErrorCode::ScenarioReference,
                                std::format("unknown scenario person '{}'", holder.key)};
            errors.add(std::move(error));
        }
    }
}

}  // namespace pat::content::detail
