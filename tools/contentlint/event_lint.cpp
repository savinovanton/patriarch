#include "event_lint.hpp"

#include "pat/content/event_content.hpp"
#include "pat/sim/events/option_preview.hpp"
#include "pat/sim/events/vm.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <map>
#include <set>
#include <utility>

namespace pat::contentlint {
namespace {

namespace ev = sim::events;
using Graph = std::vector<std::vector<std::size_t>>;

struct Route {
    std::size_t event;
    std::size_t remaining;
};

// Iterative Kosaraju: a long author-supplied chain must not consume the C++ call stack.
std::vector<std::vector<std::size_t>> components(const Graph& graph) {
    Graph reverse(graph.size());
    for (std::size_t i = 0; i < graph.size(); ++i)
        for (const auto next : graph[i])
            reverse[next].push_back(i);
    std::vector<bool> seen(graph.size());
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < graph.size(); ++i) {
        if (seen[i])
            continue;
        std::vector<std::pair<std::size_t, std::size_t>> stack{{i, 0}};
        seen[i] = true;
        while (!stack.empty()) {
            auto& [node, edge] = stack.back();
            if (edge == graph[node].size()) {
                order.push_back(node);
                stack.pop_back();
            } else {
                const auto next = graph[node][edge++];
                if (!seen[next]) {
                    seen[next] = true;
                    stack.emplace_back(next, 0);
                }
            }
        }
    }
    std::fill(seen.begin(), seen.end(), false);
    std::vector<std::vector<std::size_t>> result;
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        if (seen[*it])
            continue;
        auto& group = result.emplace_back();
        std::vector<std::size_t> stack{*it};
        seen[*it] = true;
        while (!stack.empty()) {
            const auto node = stack.back();
            stack.pop_back();
            group.push_back(node);
            for (const auto next : reverse[node]) {
                if (!seen[next]) {
                    seen[next] = true;
                    stack.push_back(next);
                }
            }
        }
    }
    return result;
}

bool changes_state(const std::optional<ev::Program>& program) {
    return program && std::ranges::any_of(program->code, [](const auto& instruction) {
               return instruction.op == static_cast<std::uint16_t>(ev::Op::kEmit) ||
                      instruction.op == static_cast<std::uint16_t>(ev::Op::kState);
           });
}

// Only evaluate programs whose result cannot depend on world state or a random draw.
// Keep arithmetic in the VM so fixed-point rounding and saturation match runtime.
class ConstantHost final : public ev::VmHost {
public:
    ev::Scope transition(ev::Scope, std::uint16_t) override { return {}; }
    ev::Word load(ev::Scope, std::uint16_t, std::span<const ev::Word>) override { return 0; }
    ev::Word load_var(ev::Scope, bool, std::uint64_t) override { return 0; }
    bool predicate(ev::Scope, std::uint16_t, std::span<const ev::Word>) override { return false; }
    bool list(ev::Scope, std::uint16_t, std::uint32_t, std::vector<ev::Scope>&) override { return false; }
    core::Pcg32& rng() override { return rng_; }

private:
    core::Pcg32 rng_{0, 0};
};

bool provably_zero_chance(const ev::OptionDef& option, ev::Vm& vm, ConstantHost& host) {
    if (!option.ai_chance)
        return false;  // E11: an omitted ai_chance has weight 10.
    for (const auto& instruction : option.ai_chance->code) {
        switch (static_cast<ev::Op>(instruction.op)) {
            case ev::Op::kNop:
            case ev::Op::kPushInt:
            case ev::Op::kPushConst:
            case ev::Op::kPushBool:
            case ev::Op::kDup:
            case ev::Op::kDrop:
            case ev::Op::kSwap:
            case ev::Op::kAdd:
            case ev::Op::kSub:
            case ev::Op::kMul:
            case ev::Op::kDiv:
            case ev::Op::kNeg:
            case ev::Op::kMin:
            case ev::Op::kMax:
            case ev::Op::kClamp:
            case ev::Op::kTrunc:
            case ev::Op::kStep:
            case ev::Op::kRet:
                break;
            default:
                return false;
        }
    }
    ev::RunOptions options;
    options.kind = ev::Kind::Value;
    const auto result = vm.run(*option.ai_chance, host, options);
    return result.ok && result.has_value && ev::option_weight(result.fixed()) == 0;
}

const data::Value* entry_value(const data::Value& block, std::string_view key) {
    for (const auto& entry : block.entries)
        if (entry.key == key)
            return &entry.value;
    return nullptr;
}

// Type checking, reference resolution and numeric conversion remain the compiler's responsibility.
// This traversal only preserves the structure and positions of already compiled rules.
template <class Visitor>
void visit_rules(const data::Value& root, Visitor&& visitor) {
    std::vector<const data::Value*> stack{&root};
    while (!stack.empty()) {
        const auto* value = stack.back();
        stack.pop_back();
        for (const auto& entry : value->entries) {
            visitor(entry, value == &root);
            stack.push_back(&entry.value);
        }
        for (const auto& item : value->items)
            stack.push_back(&item);
    }
}

data::SourcePos
field_position(const data::TypedBlock& block, std::string_view name, data::SourcePos fallback) {
    for (const auto& field : block.fields)
        if (field.name == name)
            return field.pos;
    return fallback;
}

}  // namespace

void lint_events(const data::ContentRegistry& registry,
                 const loc::Localizer& localizer,
                 const Options& options,
                 std::vector<Finding>& findings,
                 std::vector<data::LoadError>& errors,
                 std::set<std::string>& used_keys) {
    const auto* table = registry.table("event");
    const auto* modifiers = registry.table("event_modifier");
    const auto* settings = registry.table("event_settings");
    if ((!table || table->empty()) && (!modifiers || modifiers->empty()) && (!settings || settings->empty()))
        return;

    ev::Catalog catalog = ev::Catalog::standard();
    std::map<std::string, std::map<std::string, ev::ScopeKind, std::less<>>, std::less<>> text_scopes;
    std::map<std::string, std::vector<std::string>, std::less<>> text_scope_collisions;
    content::EventBuildOptions build_options;
    build_options.text_scope = [&](std::string_view event, std::string_view name, ev::ScopeKind kind) {
        // Match runtime argument lookup: built-in bindings precede saved scopes.
        if (!text_scopes[std::string(event)].try_emplace(std::string(name), kind).second)
            text_scope_collisions[std::string(event)].emplace_back(name);
    };
    build_options.has_loc_key = [&](std::string_view key) {
        used_keys.emplace(key);
        return localizer.resolves(key);
    };
    build_options.has_image = [&](std::string_view pool) {
        // E26 image pools are not present in M1: the category is the image pool contract.
        constexpr std::string_view categories[]{
            "court", "war", "church", "crisis", "death", "finance", "family", "economy", "general"};
        const auto key = std::format("ui.event.category.{}", pool);
        const bool localized = localizer.resolves(key);
        if (localized)
            used_keys.insert(key);
        return std::ranges::find(categories, pool) != std::end(categories) || localized;
    };
    auto compiled = content::build_event_set(registry, catalog, build_options);
    if (!compiled) {
        errors = std::move(compiled.error());
        return;
    }
    const auto& events = compiled.value().events;
    ev::Vm constant_vm;
    ConstantHost constant_host;
    Graph graph(events.size()), immediate(events.size());
    std::map<std::string, std::size_t, std::less<>> indices;
    for (std::size_t i = 0; i < events.size(); ++i)
        indices.emplace(events[i].id, i);
    std::vector<bool> terminal(events.size());
    std::vector<Route> routes;
    Graph waiters(events.size());
    const auto languages = localizer.chain();
    std::map<std::string, std::string, std::less<>> text_owners;
    std::set<std::string> missing_forms;

    for (std::size_t i = 0; i < events.size(); ++i) {
        const auto& event = events[i];
        const auto category_key = std::format("ui.event.category.{}", event.category);
        if (localizer.resolves(category_key))
            used_keys.insert(category_key);
        const auto& object = *registry.find("event", event.id);
        const auto& body = object.object.body;
        const auto object_pos = object.object.pos;
        auto emit = [&](std::string code,
                        std::string message,
                        data::SourcePos pos,
                        Severity severity = Severity::Error) {
            std::string file = registry.root_name(object.root);
            if (!file.empty() && file.back() != '/' && file.back() != '\\')
                file += '/';
            file += object.file;
            std::ranges::replace(file, '\\', '/');
            findings.push_back({severity,
                                std::move(file),
                                pos.line,
                                pos.column,
                                std::move(code),
                                std::format("event '{}': {}", event.id, message)});
        };
        if (const auto collisions = text_scope_collisions.find(event.id);
            collisions != text_scope_collisions.end())
            for (const auto& name : collisions->second)
                emit("LC025",
                     std::format("saved scope '{}' is shadowed by a built-in localization binding", name),
                     field_position(body, "immediate", object_pos),
                     Severity::Warning);
        if (event.display == ev::Display::Modal && event.type != ev::EventType::Hidden) {
            if (event.options.size() < 2 && !event.single_option)
                emit("EL204", "a modal event needs two options or single_option = yes", object_pos);
            if (event.options.size() > 3)
                emit("EL206", "a modal event has at most three options (#498)", object_pos);
        }
        if (event.review == ev::ReviewStatus::Draft)
            emit("EL211",
                 "review = draft; only the owner may mark texts reviewed",
                 field_position(body, "review", object_pos),
                 options.release ? Severity::Error : Severity::Warning);
        // Be conservative about player predicates even inside boolean/scope blocks: deciding
        // whether those imply player-only delivery requires a full trigger analysis.
        bool mentions_player = false;
        if (const auto* trigger = body.find("trigger")) {
            if (const auto* rules = trigger->get_if<data::RulesValue>()) {
                std::vector<std::pair<const data::Value*, bool>> pending{{&rules->value, false}};
                while (!pending.empty()) {
                    const auto [value, negated] = pending.back();
                    pending.pop_back();
                    for (const auto& entry : value->entries) {
                        if ((entry.key == "is_player_controlled" ||
                             entry.key.ends_with(".is_player_controlled")) &&
                            entry.value.kind == data::ValueKind::Bool &&
                            (entry.value.integer != 0) != negated)
                            mentions_player = true;
                        pending.emplace_back(&entry.value, negated != (entry.key == "not"));
                    }
                }
            }
        }
        if (event.type != ev::EventType::Hidden && !event.options.empty() && !mentions_player &&
            std::ranges::all_of(event.options, [&](const auto& option) {
                return provably_zero_chance(option, constant_vm, constant_host);
            }))
            emit("EL225",
                 "every option has a provably zero ai_chance for AI dynasties",
                 object_pos,
                 Severity::Warning);
        terminal[i] = event.once != ev::OnceMode::None || event.cooldown_days > 0;

        std::set<std::string> required_flags;
        std::set<std::string> absent_flags;
        if (const auto* trigger = body.find("trigger")) {
            if (const auto* rules = trigger->get_if<data::RulesValue>()) {
                for (const auto& entry : rules->value.entries) {
                    if (entry.key == "has_flag")
                        required_flags.insert(entry.value.text);
                    else if (entry.key == "not" && entry.value.entries.size() == 1 &&
                             entry.value.entries.front().key == "has_flag")
                        absent_flags.insert(entry.value.entries.front().value.text);
                }
            }
        }

        auto inspect_rule = [&](const data::RulesValue& rules, std::vector<std::size_t>& required) {
            visit_rules(rules.value, [&](const data::Entry& entry, bool direct) {
                // A direct change to a required flag in this scope is an authoring exit.
                if (direct && (entry.key == "remove_flag" || entry.key == "set_flag")) {
                    const auto* name = entry.value.kind == data::ValueKind::Block
                                           ? entry_value(entry.value, "name")
                                           : &entry.value;
                    const auto& flags = entry.key == "remove_flag" ? required_flags : absent_flags;
                    if (name && flags.contains(name->text))
                        terminal[i] = true;
                }
                if (entry.key == "transfer_throne" && !event.anchor) {
                    emit("EL223",
                         "transfer_throne is only available in a historical anchor",
                         entry.pos,
                         Severity::Warning);
                }
                if ((entry.key == "spawn_insurgents" || entry.key == "set_front_state") && !event.anchor) {
                    emit("EL226",
                         std::format("{} is only available in a historical anchor", entry.key),
                         entry.pos);
                }
                if (entry.key == "die") {
                    const auto* cause = entry.value.kind == data::ValueKind::Block
                                            ? entry_value(entry.value, "cause")
                                            : &entry.value;
                    if (cause && cause->text == "execution")
                        emit("EL224",
                             "execution needs owner review of the consequence and age restrictions",
                             entry.pos,
                             Severity::Warning);
                }
                std::int64_t limit = 0;
                if (entry.key == "change_honor")
                    limit = sim::kMaxHonor - sim::kMinHonor;
                else if (entry.key == "change_unity")
                    limit = sim::kScaleMax.to_int();
                else if (entry.key == "change_opinion")
                    limit = sim::kSignedScaleMax.to_int() * 2;
                if (limit != 0) {
                    const auto* value = &entry.value;
                    if (value->kind == data::ValueKind::Block)
                        value = entry_value(*value, "value");
                    core::Fixed64 number;
                    if (value &&
                        (value->kind == data::ValueKind::Int || value->kind == data::ValueKind::Decimal) &&
                        data::decimal_to_fixed(value->integer, value->scale, number) &&
                        (number > core::Fixed64::from_int(limit) || number < core::Fixed64::from_int(-limit)))
                        emit("EL207",
                             std::format("{} literal delta exceeds the domain span {}", entry.key, limit),
                             entry.pos,
                             Severity::Warning);
                }
                if (entry.key != "trigger_event")
                    return;
                const auto* id = entry.value.kind == data::ValueKind::Block ? entry_value(entry.value, "id")
                                                                            : &entry.value;
                if (!id)
                    return;
                const auto found = indices.find(id->text);
                if (found == indices.end())
                    return;
                graph[i].push_back(found->second);
                if (direct)
                    required.push_back(found->second);
                bool delayed = false;
                for (const auto name : {"days", "months", "years"}) {
                    const auto* duration = entry_value(entry.value, name);
                    if (!duration)
                        continue;
                    // A computed duration may be positive. Literal days are truncated as in the VM.
                    core::Fixed64 number;
                    if ((duration->kind != data::ValueKind::Int &&
                         duration->kind != data::ValueKind::Decimal) ||
                        (data::decimal_to_fixed(duration->integer, duration->scale, number) &&
                         number.to_int() > 0)) {
                        delayed = true;
                        break;
                    }
                }
                if (!delayed)
                    immediate[i].push_back(found->second);
            });
        };
        std::vector<std::size_t> common_targets;
        for (const auto& field : body.fields) {
            if (field.name == "immediate" || field.name == "after") {
                if (const auto* rules = field.value.get_if<data::RulesValue>())
                    inspect_rule(*rules, common_targets);
            }
        }
        auto add_route = [&](const std::vector<std::size_t>& option_targets) {
            const auto remaining = common_targets.size() + option_targets.size();
            if (remaining == 0) {
                terminal[i] = true;
                return;
            }
            const auto route = routes.size();
            routes.push_back({i, remaining});
            for (const auto target : common_targets)
                waiters[target].push_back(route);
            for (const auto target : option_targets)
                waiters[target].push_back(route);
        };
        if (event.options.empty())
            add_route({});

        auto check_text = [&](const std::string& key, data::SourcePos pos) {
            if (key.empty()) {
                emit("EL209", "empty localization key", pos);
                return;
            }
            const auto [it, inserted] = text_owners.emplace(key, event.id);
            if (!inserted && it->second != event.id)
                emit("EL208",
                     std::format("localization key '{}' also belongs to event '{}'", key, it->second),
                     pos,
                     Severity::Warning);
            for (const auto& language_name : languages) {
                for (const auto& use : localizer.parameter_uses(language_name, key)) {
                    const bool entity =
                        use.kind == loc::ParameterKind::Name || use.kind == loc::ParameterKind::Sex;
                    if (!entity)
                        continue;
                    const auto& scopes = text_scopes.at(event.id);
                    const auto scope = scopes.find(use.name);
                    if (scope == scopes.end()) {
                        emit("LC024",
                             std::format("message '{}' uses unbound entity '{}'", key, use.name),
                             pos);
                        continue;
                    }
                    if (use.kind != loc::ParameterKind::Name || use.form == loc::NameCase::Nom)
                        continue;
                    // A character can have any authored given name, patronymic or family. Check the
                    // candidate pool, rather than inventing forms from the current demo population.
                    const auto kind = scope->second;
                    const bool person = kind == ev::ScopeKind::Character;
                    const auto check_kind = [&](std::string_view kind,
                                                std::span<const std::string_view> fields) {
                        const auto* candidates = registry.table(kind);
                        if (candidates == nullptr)
                            return;
                        for (const auto& candidate : candidates->objects()) {
                            for (const auto field_name : fields) {
                                const auto* field = candidate.object.body.find(field_name);
                                const auto* name_key =
                                    field == nullptr ? nullptr : field->get_if<std::string>();
                                if (name_key == nullptr || name_key->empty())
                                    continue;
                                for (const auto form : {loc::NameCase::Nom,
                                                        loc::NameCase::Gen,
                                                        loc::NameCase::Dat,
                                                        loc::NameCase::Acc,
                                                        loc::NameCase::Ins,
                                                        loc::NameCase::Prep}) {
                                    if (localizer.has_name_form(language_name, *name_key, form))
                                        continue;
                                    const auto identity = language_name + "." + *name_key + "." +
                                                          std::string(loc::name_case_key(form));
                                    if (!missing_forms.insert(identity).second)
                                        continue;
                                    std::string file =
                                        registry.root_name(candidate.root) + "/" + candidate.file;
                                    std::ranges::replace(file, '\\', '/');
                                    findings.push_back({Severity::Error,
                                                        std::move(file),
                                                        field->pos.line,
                                                        field->pos.column,
                                                        "LC023",
                                                        std::format("name '{}' in '{}' lacks '{}' (used by "
                                                                    "message '{}' in event '{}')",
                                                                    *name_key,
                                                                    language_name,
                                                                    loc::name_case_key(form),
                                                                    key,
                                                                    event.id)});
                                }
                            }
                        }
                    };
                    constexpr std::string_view given[]{
                        "name_key", "patronymic_son_key", "patronymic_daughter_key"};
                    constexpr std::string_view surname[]{"male_key", "female_key"};
                    constexpr std::string_view name[]{"name_key"};
                    if (person) {
                        check_kind("given_name", given);
                        check_kind("surname", surname);
                    } else if (kind == ev::ScopeKind::Dynasty) {
                        check_kind("dynasty", name);
                    } else if (kind == ev::ScopeKind::Province) {
                        check_kind("province", name);
                    }
                }
            }
            // Avoid formatting parameterized messages without arguments.
            const auto language = std::ranges::find_if(
                languages, [&](const auto& candidate) { return localizer.contains(candidate, key); });
            if (language != languages.end() && localizer.parameters(*language, key).empty()) {
                const auto text = localizer.format(key);
                if (text.find_first_not_of(" \t\r\n") == std::string::npos)
                    emit("EL209", std::format("localization key '{}' has empty text", key), pos);
            }
        };
        if (event.type != ev::EventType::Hidden && event.display != ev::Display::Silent) {
            check_text(event.title_key, field_position(body, "title", object_pos));
            check_text(event.desc_key, field_position(body, "desc", object_pos));
            if (!event.subtitle_key.empty())
                check_text(event.subtitle_key, field_position(body, "subtitle", object_pos));
            if (!event.quote_key.empty())
                check_text(event.quote_key, field_position(body, "quote", object_pos));
        }
        for (const auto& field : body.fields) {
            if (field.name != "option")
                continue;
            const auto* block = field.value.get_if<data::TypedBlock>();
            if (!block)
                continue;
            std::vector<std::size_t> option_targets;
            if (const auto* effect = block->find("effect")) {
                if (const auto* rules = effect->get_if<data::RulesValue>())
                    inspect_rule(*rules, option_targets);
            }
            add_route(option_targets);
            const auto option = std::ranges::find(event.options, field.label, &ev::OptionDef::name);
            if (option == event.options.end())
                continue;
            if (!option->neutral && !changes_state(option->effect))
                emit("EL205",
                     std::format("option '{}' has no effects; use neutral = yes explicitly", field.label),
                     field.pos,
                     Severity::Warning);
            check_text(option->text_key, field_position(*block, "text", field.pos));
            if (!option->detail_key.empty())
                check_text(option->detail_key, field_position(*block, "detail", field.pos));
        }
    }

    auto graph_finding = [&](std::size_t index, std::string code, std::string message) {
        const auto& object = *registry.find("event", events[index].id);
        std::string file = registry.root_name(object.root) + "/" + object.file;
        std::ranges::replace(file, '\\', '/');
        findings.push_back({Severity::Error,
                            std::move(file),
                            object.object.pos.line,
                            object.object.pos.column,
                            std::move(code),
                            std::format("event '{}': {}", events[index].id, message)});
    };
    std::set<std::uint16_t> active_actions;
    for (const auto& action : catalog.on_actions())
        if (!action.dormant && !action.reserved)
            active_actions.insert(action.code);
    std::vector<bool> reachable(events.size());
    std::vector<std::size_t> pending;
    for (std::size_t i = 0; i < events.size(); ++i)
        if (std::ranges::any_of(events[i].on,
                                [&](const auto& sub) { return active_actions.contains(sub.action); })) {
            reachable[i] = true;
            pending.push_back(i);
        }
    while (!pending.empty()) {
        const auto node = pending.back();
        pending.pop_back();
        for (const auto next : graph[node])
            if (!reachable[next]) {
                reachable[next] = true;
                pending.push_back(next);
            }
    }
    for (std::size_t i = 0; i < events.size(); ++i)
        if (!reachable[i])
            graph_finding(i, "EL201", "unreachable from on-actions or pulses through trigger_event");

    std::vector<bool> cycle_reported(events.size());
    for (const auto& group : components(immediate)) {
        const auto node = group.front();
        if (group.size() > 1 || std::ranges::find(immediate[node], node) != immediate[node].end())
            for (const auto member : group) {
                graph_finding(member, "EL203", "trigger_event cycle without a delay");
                cycle_reported[member] = true;
            }
    }
    // Any option can provide an exit, but every required target along that route must terminate.
    for (std::size_t i = 0; i < graph.size(); ++i)
        if (terminal[i])
            pending.push_back(i);
    while (!pending.empty()) {
        const auto node = pending.back();
        pending.pop_back();
        for (const auto index : waiters[node]) {
            auto& route = routes[index];
            if (--route.remaining == 0 && !terminal[route.event]) {
                terminal[route.event] = true;
                pending.push_back(route.event);
            }
        }
    }
    for (const auto& group : components(graph)) {
        const auto node = group.front();
        const bool cyclic = group.size() > 1 || std::ranges::find(graph[node], node) != graph[node].end();
        if (cyclic)
            for (const auto member : group)
                if (!terminal[member] && !cycle_reported[member])
                    graph_finding(member,
                                  "EL203",
                                  "closed delayed trigger_event cycle without an exit, once or cooldown");
    }
}

}  // namespace pat::contentlint
