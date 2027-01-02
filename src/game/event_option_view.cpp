#include "pat/game/event_option_view.hpp"

#include "pat/core/detail/wide_math.hpp"
#include "pat/data/content_registry.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/ai/text.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/events/ai.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/crisis.hpp"
#include "pat/sim/events/realm_effects.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <string_view>
#include <vector>

namespace pat::game {

namespace {

namespace ev = sim::events;
using loc::Arg;
using sim::economy::Kopecks;
using sim::economy::Unit;
using ui::Explanation;

using Arguments = std::map<std::string, std::string, std::less<>>;

std::string format(const loc::Localizer& loc, std::string_view key, const Arguments& args) {
    std::vector<Arg> bindings;
    bindings.reserve(args.size());
    for (const auto& [name, value] : args) {
        bindings.emplace_back(name, value);
    }
    return loc.format(key, bindings);
}

std::string number(const loc::Localizer& loc, ev::Word word, bool with_sign = false) {
    // At most four decimal places, rounded in integer arithmetic before putting the sign back.
    const std::uint64_t raw = core::detail::abs_u64(word);
    constexpr auto one = static_cast<std::uint64_t>(core::Fixed64::one_raw);
    const auto scaled =
        static_cast<std::int64_t>((raw / one) * 10'000 + ((raw % one) * 10'000 + one / 2) / one);
    return format_decimal(loc, word < 0 ? -scaled : scaled, 4, with_sign);
}

std::string percent(const loc::Localizer& loc, std::int64_t ppm) {
    return loc.format("ui.fmt.percent", {Arg("value", format_decimal(loc, ppm, 4))});
}

std::string_view compare_suffix(ev::Op op, bool negate) {
    switch (op) {
        case ev::Op::kGe:
            return negate ? "lt" : "ge";
        case ev::Op::kGt:
            return negate ? "le" : "gt";
        case ev::Op::kLe:
            return negate ? "gt" : "le";
        case ev::Op::kLt:
            return negate ? "ge" : "lt";
        case ev::Op::kEq:
            return negate ? "ne" : "eq";
        case ev::Op::kNe:
            return negate ? "eq" : "ne";
        default:
            return {};
    }
}

bool private_ai_entry(ev::NameSpace space, std::uint16_t code) {
    if (space == ev::NameSpace::Effect) {
        return code == ev::kEffSetAiTier || code == ev::kEffAddAiGoalBias;
    }
    return (space == ev::NameSpace::Predicate || space == ev::NameSpace::Value) &&
           ((code >= ev::kTrigHasAiGoal && code <= ev::kValAiAttention) || code == ev::kTrigAiCommittedTo);
}

bool reads_private_ai(const ev::Program& program) {
    return std::ranges::any_of(program.code, [](const ev::Instr& instruction) {
        const auto op = static_cast<ev::Op>(instruction.op);
        return (op == ev::Op::kPred && private_ai_entry(ev::NameSpace::Predicate, instruction.a)) ||
               (op == ev::Op::kLoad && private_ai_entry(ev::NameSpace::Value, instruction.a));
    });
}

struct Formatter {
    const loc::Localizer& loc;
    const ev::TriggerEnv& env;
    const ev::Catalog& catalog;
    const ev::EventSet& set;
    const EventOptionNames& names;
    std::optional<Kopecks> first_money;
    bool historical_anchor = false;

    std::string scope_name(ev::Scope scope) const {
        if (scope.empty()) {
            return loc.format("tooltip.event.no_target");
        }
        if (names.scope_name) {
            auto name = names.scope_name(scope);
            if (!name.empty()) {
                return name;
            }
        }
        const std::string key = "tooltip.event.scope." + std::string(ev::scope_kind_name(scope.kind));
        return loc.format(loc.resolves(key) ? key : "tooltip.event.scope.other", {Arg("id", scope.id)});
    }

    std::string named_key(const ev::ArgSpec& spec, ev::Word arg) const {
        const auto key = static_cast<std::uint64_t>(arg);
        if (spec.ref_kind == "event") {
            if (const auto* event = set.find(key); event != nullptr && loc.resolves(event->title_key)) {
                return loc.format(event->title_key, names.text_args);
            }
        }
        if (const auto* modifier = set.find_modifier(key);
            modifier != nullptr && (spec.ref_kind == "event_modifier" || spec.name == "modifier") &&
            loc.resolves(modifier->tooltip_key)) {
            return loc.format(modifier->tooltip_key);
        }
        const auto name = set.name_of_key(key);
        return name.empty() ? loc.format("tooltip.event.no_target") : std::string(name);
    }

    std::string reference(const ev::ArgSpec& spec, ev::Word arg) const {
        if (spec.ref_kind == "office") {
            if (const auto* office = ev::office_type_of(env, ev::int_from_word(arg))) {
                const auto name = loc.resolves(office->name_key) ? loc.format(office->name_key) : office->id;
                return loc.format("tooltip.trigger.has_office.type", {Arg("name", name)});
            }
            return {};
        }
        const auto id = core::StringId{static_cast<std::uint32_t>(ev::int_from_word(arg))};
        if (names.registry != nullptr && id.index() < names.registry->ids().size()) {
            const auto name = names.registry->ids().view(id);
            const auto key = spec.ref_kind + "." + std::string(name) + ".name";
            return loc.resolves(key) ? loc.format(key) : std::string(name);
        }
        return loc.format("tooltip.event.scope.other", {Arg("id", id.value())});
    }

    std::string enumeration(std::string_view group, std::string_view value) const {
        std::string_view religion_prefix;
        if (group == "faith")
            religion_prefix = "rel.faith.";
        else if (group == "stance" && (value == "support" || value == "schism"))
            religion_prefix = "rel.stance.";
        else if (group == "form")
            religion_prefix = "rel.head.";
        else if (group == "level" && (value == "tolerance" || value == "normal" || value == "persecution"))
            religion_prefix = "rel.policy.";
        else if (group == "field" &&
                 (value == "authority" || value == "unity" || value == "dependence" || value == "veto_heat"))
            religion_prefix = "tooltip.event.religion.field.";
        if (!religion_prefix.empty()) {
            const std::string key = std::string(religion_prefix) + std::string(value);
            if (loc.resolves(key))
                return loc.format(key);
        }
        if (group == "goal" || group == "archetype") {
            const auto label = [&]<typename Keys, typename Name>(const Keys& keys, Name name) {
                const auto found = std::find(keys.begin(), keys.end(), value);
                const auto key = found == keys.end()
                                     ? std::string_view{}
                                     : name(static_cast<std::uint8_t>(found - keys.begin() + 1));
                return !key.empty() && loc.resolves(key) ? loc.format(key)
                                                         : loc.format("tooltip.event.no_target");
            };
            if (group == "goal") {
                return label(sim::ai::kGoalKeys, [](std::uint8_t index) {
                    return sim::ai::goal_key(static_cast<sim::ai::GoalKind>(index));
                });
            }
            return label(sim::ai::kArchetypeKeys, [](std::uint8_t index) {
                return sim::ai::archetype_key(static_cast<sim::ai::Archetype>(index));
            });
        }
        if (group == "skill" || group == "focus" || group == "kind") {
            const std::string key = "ui.skill." + std::string(value);
            if (loc.resolves(key)) {
                return loc.format(key);
            }
        }
        // A guard regiment and the court bodyguard share the same script token.
        if (group == "tag" && value == "guard" && loc.resolves("tooltip.event.enum.tag.guard"))
            return loc.format("tooltip.event.enum.tag.guard");
        const std::string key = "tooltip.event.enum." + std::string(value);
        return loc.resolves(key) ? loc.format(key) : std::string(value);
    }

    std::string argument(const ev::ArgSpec& spec, ev::Word arg) const {
        switch (spec.kind) {
            case ev::ArgKind::Number:
                return number(loc, arg);
            case ev::ArgKind::Bool:
                return loc.format(arg == 0 ? "tooltip.event.no" : "tooltip.event.yes");
            case ev::ArgKind::Scope:
                return scope_name(ev::Scope::from_word(arg));
            case ev::ArgKind::Name:
                return named_key(spec, arg);
            case ev::ArgKind::Ref:
                return reference(spec, arg);
            case ev::ArgKind::Enum: {
                const auto index = static_cast<std::size_t>(ev::int_from_word(arg));
                return index < spec.enum_values.size() ? enumeration(spec.name, spec.enum_values[index])
                                                       : loc.format("tooltip.event.no_target");
            }
            case ev::ArgKind::Date:
                return format_date(loc, sim::Date::from_days(ev::int_from_word(arg)));
            case ev::ArgKind::Duration:
                return days(ev::int_from_word(arg));
        }
        return {};
    }

    Arguments arguments(const ev::CatalogEntry& entry, std::span<const ev::Word> values) const {
        Arguments args;
        if (!entry.suffixes.empty() && !values.empty()) {
            const auto index = static_cast<std::size_t>(ev::int_from_word(values.front()));
            if (index < entry.suffixes.size()) {
                const auto group = entry.code == ev::kValAiGoalUtility        ? "goal"
                                   : entry.code == ev::kValStabilityComponent ? "component"
                                                                              : "kind";
                args["kind"] = enumeration(group, entry.suffixes[index]);
            }
            values = values.subspan(1);
        }
        for (std::size_t i = 0; i < entry.args.size(); ++i) {
            const auto& spec = entry.args[i];
            args[spec.name] = argument(spec, ev::effect_arg(values, i));
        }
        return args;
    }

    std::string days(std::int32_t n) const { return loc.format("tooltip.event.days", {Arg("n", n)}); }

    std::string requirement(const ev::TraceLeaf& leaf) const {
        if (leaf.op == ev::Op::kRandPermille) {
            const auto ppm = std::clamp<std::int64_t>(leaf.v0, 0, 1'000'000);
            const Arguments args{{"percent", format_decimal(loc, ppm, 4)}};
            return format(loc, "tooltip.trigger.random_chance.fail", args);
        }
        const bool predicate = leaf.op == ev::Op::kPred;
        const auto space = predicate ? ev::NameSpace::Predicate : ev::NameSpace::Value;
        const auto code = leaf.source_op == ev::Op::kLoadVar
                              ? (leaf.code != 0 ? ev::kValGlobalVariable : ev::kValVariable)
                              : leaf.code;
        const auto* entry = catalog.find_code(space, code);
        if (entry == nullptr || (!names.developer_mode && private_ai_entry(space, code))) {
            return loc.format("tooltip.event.unavailable");
        }
        Arguments args = arguments(*entry, std::span(leaf.args).first(leaf.argc));
        if (predicate && leaf.negated) {
            return loc.format(ev::kTooltipRequiredKey,
                              {Arg("text", format(loc, ev::tooltip_not_key(*entry), args))});
        }
        if (!predicate) {
            const auto suffix = compare_suffix(leaf.op, leaf.negated);
            if (suffix.empty()) {
                return loc.format("tooltip.event.unavailable");
            }
            const auto value_text = [&](ev::Word value) {
                if (entry->code == ev::kValDate) {
                    return format_date(loc, sim::Date::from_days(ev::int_from_word(value)));
                }
                if (entry->code == ev::kValAiDifficulty) {
                    const auto difficulty = ev::whole_argument(value, 1, sim::ai::kLastDifficulty);
                    const auto key =
                        difficulty ? sim::ai::difficulty_key(static_cast<sim::ai::Difficulty>(*difficulty))
                                   : std::string_view{};
                    return !key.empty() && loc.resolves(key) ? loc.format(key) : number(loc, value);
                }
                return number(loc, value);
            };
            if (entry->code == ev::kValAiDifficulty &&
                !ev::whole_argument(leaf.v0, 1, sim::ai::kLastDifficulty)) {
                return loc.format("tooltip.event.unavailable");
            }
            args["need"] = loc.format(std::string(ev::kTooltipComparePrefix) + std::string(suffix),
                                      {Arg("value", value_text(leaf.v1))});
            args["have"] = value_text(leaf.v0);
        }
        return format(loc, ev::tooltip_fail_key(*entry), args);
    }

    Explanation effect_line(const ev::PreviewEvent& line, ev::Scope here, bool unconditional) {
        if (line.hidden) {
            return {};
        }
        const auto space =
            line.line_kind == ev::PreviewLineKind::State ? ev::NameSpace::StateOp : ev::NameSpace::Effect;
        const auto* entry = catalog.find_code(space, line.code);
        if (entry == nullptr || (!names.developer_mode && private_ai_entry(space, line.code))) {
            return {};
        }
        Arguments args = arguments(*entry, line.args);
        if (line.code == ev::kEffSetAiTier || line.code == ev::kEffAddAiGoalBias) {
            const std::size_t duration_arg = line.code == ev::kEffSetAiTier ? 1 : 2;
            args["days"] = days(ev::int_from_word(ev::effect_arg(line.args, duration_arg)));
            if (line.code == ev::kEffAddAiGoalBias) {
                args["value"] = number(loc, ev::effect_arg(line.args, 1), true);
            }
        }
        const auto key = ev::tooltip_key(*entry);
        if (space == ev::NameSpace::StateOp) {
            if (line.code == ev::kStTriggerEvent) {
                const auto delay = ev::state_duration_days(set.settings, line.args, 1);
                const std::string message =
                    delay == 0
                        ? format(loc, key, args)
                        : loc.format(key + ".delayed", {Arg("id", args["id"]), Arg("duration", days(delay))});
                return {message, "", line.scope != here ? scope_name(line.scope) : "", {}};
            }
        } else {
            ev::EffectEnv effect_env;
            effect_env.triggers = env;
            effect_env.player_choice = true;
            effect_env.historical_anchor = historical_anchor;
            std::vector<sim::Command> issued;
            const auto status = ev::effect_commands(effect_env, line.code, line.scope, line.args, issued);
            if (status != ev::EffectStatus::Issued && status != ev::EffectStatus::Stub) {
                return {};
            }
            if (line.code == ev::kEffCreatePerson && status == ev::EffectStatus::Issued) {
                args["age"] = number(loc, ev::word_from_int(ev::int_from_word(ev::effect_arg(line.args, 1))));
            }
            for (const auto& command : issued) {
                apply_arguments(command.payload, args, unconditional);
            }
            if (status == ev::EffectStatus::Stub) {
                return {format(loc, key, args), "", loc.format("tooltip.event.effect_pending"), {}};
            }
        }
        return {format(loc, key, args), "", line.scope != here ? scope_name(line.scope) : "", {}};
    }

    void apply_arguments(const sim::CommandPayload& payload, Arguments& args, bool unconditional) {
        const auto points = [&](std::string_view name, core::Fixed32 delta) {
            args[std::string(name)] = number(loc, ev::word_from_fixed32(delta), true);
        };
        if (const auto* money = std::get_if<sim::cmd::PostEventMoney>(&payload)) {
            const bool pays = money->ledger == sim::economy::LedgerCode::EventExpense;
            args["value"] = format_money(loc, money->amount_kop);
            if (unconditional && !first_money) {
                first_money = pays ? -money->amount_kop : money->amount_kop;
            }
        } else if (const auto* gift = std::get_if<sim::cmd::GiftToMember>(&payload)) {
            args["amount"] = gift->pay == sim::FeudPayment::Money ? format_money(loc, gift->amount)
                                                                  : format_decimal(loc, gift->amount, 2);
        } else if (const auto* honor = std::get_if<sim::cmd::AdjustHonorWithReason>(&payload)) {
            args["value"] = number(loc, ev::word_from_int(honor->delta), true);
        } else if (const auto* unity = std::get_if<sim::cmd::AdjustUnity>(&payload)) {
            points("value", unity->delta);
        } else if (const auto* prestige = std::get_if<sim::cmd::AdjustPrestige>(&payload)) {
            points("value", prestige->delta);
        } else if (const auto* opinion = std::get_if<sim::cmd::AdjustOpinion>(&payload)) {
            points("value", opinion->delta);
        } else if (const auto* skill = std::get_if<sim::cmd::AdjustSkill>(&payload)) {
            points("delta", skill->delta);
        } else if (const auto* health = std::get_if<sim::cmd::AdjustHealth>(&payload)) {
            points("delta", health->delta);
        } else if (const auto* stress = std::get_if<sim::cmd::AdjustStress>(&payload)) {
            points("delta", stress->delta);
        } else if (const auto* unrest = std::get_if<sim::cmd::AdjustProvinceUnrest>(&payload)) {
            points("value", unrest->delta);
        } else if (const auto* control = std::get_if<sim::cmd::AdjustProvinceControl>(&payload)) {
            points("value", control->delta);
        } else if (const auto* mood = std::get_if<sim::cmd::AdjustGroupMood>(&payload)) {
            points("delta", mood->delta);
        } else if (const auto* death = std::get_if<sim::cmd::PlanDeath>(&payload)) {
            args["date"] = format_date(loc, death->date);
        } else if (const auto* recruits = std::get_if<sim::cmd::ConscriptRecruits>(&payload)) {
            args["count"] = loc.format("ui.fmt.number", {Arg("n", recruits->count)});
        }
    }

    std::vector<Explanation> terms(std::span<const ev::PreviewEvent> events,
                                   std::size_t& pos,
                                   ev::Scope here,
                                   const ev::PreviewEvent* group = nullptr,
                                   bool unconditional = true) {
        std::vector<Explanation> out;
        Explanation element;
        const bool each = group != nullptr && group->group == ev::PreviewGroup::Each;
        std::optional<std::uint32_t> random_pick;
        std::size_t elements = 0;
        const auto flush_element = [&] {
            if (!element.terms.empty()) {
                ++elements;
                if (elements <= 3) {
                    out.push_back(std::move(element));
                }
            }
            element = {};
        };
        while (pos < events.size()) {
            const ev::PreviewEvent& node = events[pos++];
            if (node.type == ev::PreviewEvent::Type::GroupEnd) {
                break;
            }
            if (node.type == ev::PreviewEvent::Type::IterPick) {
                random_pick = node.index;
                continue;
            }
            if (node.type == ev::PreviewEvent::Type::Element) {
                flush_element();
                here = node.scope;
                element.label = scope_name(here);
                continue;
            }

            Explanation term;
            if (node.type == ev::PreviewEvent::Type::Line) {
                term = effect_line(node, here, unconditional && !random_pick);
            } else {
                const bool can_skip =
                    (node.group == ev::PreviewGroup::Chance || node.group == ev::PreviewGroup::Branch) &&
                    node.value < 1'000'000;
                auto children = terms(events, pos, here, &node, unconditional && !can_skip && !random_pick);
                if (node.group == ev::PreviewGroup::Each) {
                    if (!children.empty()) {
                        term = std::move(children.front());
                    }
                } else {
                    term.terms = std::move(children);
                }
                switch (node.group) {
                    case ev::PreviewGroup::RandomList:
                        term.label = loc.format("tooltip.event.random_list");
                        break;
                    case ev::PreviewGroup::Chance:
                    case ev::PreviewGroup::Branch:
                        term.label =
                            loc.format("tooltip.event.chance", {Arg("value", percent(loc, node.value))});
                        if (term.terms.empty() && node.group == ev::PreviewGroup::Branch) {
                            term.lines.push_back(loc.format("tooltip.event.no_effect"));
                        }
                        break;
                    case ev::PreviewGroup::Each:
                        break;
                }
                if (term.terms.empty() && term.lines.empty()) {
                    term = {};
                }
            }
            if (!term.label.empty()) {
                (each && !element.label.empty() ? element.terms : out).push_back(std::move(term));
            }
        }
        if (each) {
            flush_element();
            if (elements > 0) {
                Explanation summary;
                summary.label = loc.format("tooltip.event.each_summary");
                const std::size_t candidates = random_pick ? *random_pick : elements;
                summary.value = loc.format(random_pick ? "tooltip.event.one_of" : "tooltip.event.each",
                                           {Arg("n", candidates)});
                summary.terms = std::move(out);
                if (random_pick) {
                    summary.note = loc.format("tooltip.event.sample");
                } else if (elements > summary.terms.size()) {
                    summary.note =
                        loc.format("tooltip.event.more", {Arg("n", elements - summary.terms.size())});
                }
                out.push_back(std::move(summary));
            }
        }
        return out;
    }

    Explanation breakdown(const sim::economy::Breakdown& tree, std::string_view key) const {
        BreakdownTooltip options;
        options.total_label_key = {};
        options.probability = tree.root().unit == Unit::Ppm;
        const auto root = tree.root().code;
        options.label = [&](const sim::economy::BreakdownNode& node) {
            if (node.code == root) {
                return loc.format(key);
            }
            if (node.code == root + 1) {
                return loc.format("tooltip.event.base");
            }
            if (root == ev::kMtthChance) {
                return loc.format(node.code == root + 2 ? "tooltip.event.modifier"
                                                        : "tooltip.event.frequency");
            }
            return loc.format("tooltip.event.step", {Arg("n", node.code)});
        };
        return breakdown_explanation(loc, tree, options);
    }
};

}  // namespace

std::optional<ui::EventOptionView> explain_option(const loc::Localizer& loc,
                                                  const ev::TriggerEnv& env,
                                                  const ev::Catalog& catalog,
                                                  const ev::EventSet& set,
                                                  const ev::Instance& instance,
                                                  std::size_t index,
                                                  const EventOptionNames& names) {
    const auto preview = ev::preview_option(env, catalog, set, instance, index);
    if (!preview.visible) {
        return std::nullopt;
    }
    const auto& def = *set.find(instance.event_key);
    const auto& option = def.options[index];
    Formatter formatter{loc, env, catalog, set, names, {}, def.anchor};
    ui::EventOptionView view;
    ev::Vm speaker_vm;
    const auto speaker = names.entity ? event_speaker(env, catalog, def, instance, speaker_vm) : ev::Scope{};
    const auto entity_args = event_text_args(def, instance, names.entity, speaker);
    // UI convenience path; the shared binding builder and fixed-buffer Localizer remain allocation-free.
    std::vector<Arg> text_args(names.text_args.begin(), names.text_args.end());
    text_args.insert(text_args.end(), entity_args.begin(), entity_args.end());
    view.title = loc.format(option.text_key, text_args);
    view.available = preview.available;
    if (!preview.available) {
        if (preview.shortfall > 0) {
            view.unavailable_reason =
                loc.format("ui.tip.shortage.title", {Arg("amount", format_money(loc, preview.shortfall))});
        } else if (preview.failed_requirement && !preview.uncertain) {
            view.unavailable_reason = formatter.requirement(*preview.failed_requirement);
        } else {
            view.unavailable_reason =
                loc.format(preview.uncertain ? "tooltip.event.chance_failed" : "tooltip.event.unavailable");
        }
        view.consequences.tone = ui::TipTone::Warning;
        view.consequences.lines.push_back(view.unavailable_reason);
    }
    std::size_t pos = 0;
    view.consequences.terms = formatter.terms(preview.effects.events(), pos, instance.scope);
    if (preview.effect_aborted) {
        view.consequences.lines.push_back(loc.format("tooltip.event.preview_unavailable"));
    }
    if (preview.effects.has_uncertain_scope()) {
        view.consequences.lines.push_back(loc.format("tooltip.event.uncertain_scope"));
    }
    const auto can_disclose = [&](const std::optional<ev::Program>& program) {
        return names.developer_mode || !program || !reads_private_ai(*program);
    };
    if (!preview.ai_weight.empty() && can_disclose(option.ai_chance)) {
        view.consequences.terms.push_back(formatter.breakdown(preview.ai_weight, "tooltip.event.ai_weight"));
    }
    if (!preview.pool_weight.empty() && can_disclose(def.weight)) {
        view.consequences.terms.push_back(
            formatter.breakdown(preview.pool_weight, "tooltip.event.pool_weight"));
    }
    if (!preview.chance.empty() && can_disclose(def.chance)) {
        view.consequences.terms.push_back(formatter.breakdown(preview.chance, "tooltip.event.firing_chance"));
    }
    constexpr std::array<std::string_view, ev::kPulseKindCount> pulse_label{"",
                                                                            "tooltip.event.pulse.daily",
                                                                            "tooltip.event.pulse.monthly",
                                                                            "tooltip.event.pulse.quarterly",
                                                                            "tooltip.event.pulse.yearly"};
    if (names.developer_mode || std::ranges::none_of(def.mtth_modifiers, [](const auto& modifier) {
            return reads_private_ai(modifier.trigger);
        })) {
        for (const auto& mtth : preview.mtth) {
            auto term = formatter.breakdown(mtth.chance, pulse_label[static_cast<std::size_t>(mtth.pulse)]);
            term.note = loc.format("tooltip.event.mtth", {Arg("duration", formatter.days(def.mtth_days))});
            view.consequences.terms.push_back(std::move(term));
        }
    }
    if (!view.consequences.lines.empty() || !view.consequences.terms.empty()) {
        view.consequences.label = loc.format("tooltip.event.consequences");
    }
    if (!option.detail_key.empty()) {
        view.detail = loc.format(option.detail_key, text_args);
    } else if (formatter.first_money && !preview.effects.has_uncertain_scope()) {
        view.detail = format_money(loc, *formatter.first_money, true);
    }
    return view;
}

}  // namespace pat::game
