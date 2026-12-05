#include "pat/game/event_text.hpp"

#include "pat/sim/world.hpp"

#include <algorithm>

namespace pat::game {
namespace ev = sim::events;

loc::Entity event_entity(const sim::World& world,
                         const data::ContentRegistry& registry,
                         const sim::NamePools& pools,
                         ev::Scope scope) {
    const auto text = [&](core::StringId id) -> std::string_view {
        return id.valid() && id.index() < registry.ids().size() ? registry.ids().view(id)
                                                                : std::string_view{};
    };
    loc::Entity entity;
    if (scope.kind == ev::ScopeKind::Character && world.exists(sim::CharacterId(scope.id))) {
        const auto& people = world.characters();
        const auto i = scope.id;
        const auto dynasty = people.dynasty[i];
        const auto father = people.father[i];
        const auto keys = sim::person_name_keys(
            pools,
            text(people.name[i]),
            world.exists(father) ? text(people.name[father.index()]) : std::string_view{},
            world.exists(dynasty) ? text(world.dynasties().name[dynasty.index()]) : std::string_view{},
            people.sex[i]);
        entity.first = keys.given;
        entity.patronymic = keys.patronymic;
        entity.surname = keys.surname;
        entity.sex =
            people.sex[i] == sim::Sex::Female ? loc::GrammaticalSex::Female : loc::GrammaticalSex::Male;
    } else if (scope.kind == ev::ScopeKind::Dynasty && world.exists(sim::DynastyId(scope.id))) {
        const auto* object = registry.find("dynasty", text(world.dynasties().name[scope.id]));
        if (object != nullptr) {
            if (const auto* field = object->object.body.find("name_key"))
                if (const auto* key = field->get_if<std::string>())
                    entity.name = *key;
        }
    } else if (scope.kind == ev::ScopeKind::Province && world.exists(sim::ProvinceId(scope.id))) {
        const auto* object = registry.find("province", text(world.provinces().name[scope.id]));
        if (object != nullptr) {
            if (const auto* field = object->object.body.find("name_key"))
                if (const auto* key = field->get_if<std::string>())
                    entity.name = *key;
        }
    }
    return entity;
}

ev::Scope event_speaker(const ev::TriggerEnv& env,
                        const ev::Catalog& catalog,
                        const ev::EventDef& event,
                        const ev::Instance& instance,
                        ev::Vm& vm) {
    if (!event.speaker)
        return instance.scope;
    if (env.world == nullptr)
        return {};
    ev::WorldVmHost host(*env.world, catalog, env);
    ev::RunOptions options;
    options.mode = ev::Mode::Preview;
    options.kind = ev::Kind::Value;
    options.root = instance.scope;
    options.saved = ev::unpack_saved(event, instance.saved, instance.saved_count);
    const auto result = vm.run(*event.speaker, host, options);
    return result.ok && result.has_value ? ev::Scope::from_word(result.value) : ev::Scope{};
}

EventTextArgs event_text_args(const ev::EventDef& event,
                              const ev::Instance& instance,
                              const EventEntityResolver& resolve,
                              ev::Scope speaker) {
    EventTextArgs args;
    if (!resolve)
        return args;
    args.emplace_back("root", resolve(instance.scope));
    args.emplace_back("actor", resolve(instance.scope));
    const auto saved = ev::unpack_saved(event, instance.saved, instance.saved_count);
    if (speaker.empty() && !event.speaker)
        speaker = instance.scope;
    args.emplace_back("speaker", resolve(speaker));
    const auto count = std::min(event.saved_names.size(), saved.size());
    for (std::size_t i = 0; i < count; ++i)
        if (!saved[i].empty())
            args.emplace_back(event.saved_names[i], resolve(saved[i]));
    return args;
}

}  // namespace pat::game
