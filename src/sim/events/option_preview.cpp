#include "pat/sim/events/option_preview.hpp"

#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/realm_effects.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <span>
#include <vector>

namespace pat::sim::events {

namespace {

constexpr std::uint32_t kPpmOne = 1'000'000;

RunOptions
read_options(Mode mode, Kind kind, const EventSettings& settings, Scope scope, const SavedSlots& saved) {
    RunOptions options;
    options.mode = mode;
    options.kind = kind;
    options.root = scope;
    options.saved = saved;
    options.max_instr = kind == Kind::Effect ? settings.max_effect_instr : settings.max_trigger_instr;
    options.max_commands = settings.max_commands;
    options.max_state_ops = settings.max_state_ops;
    return options;
}

bool preview_effect(Vm& vm,
                    WorldVmHost& host,
                    const EventSettings& settings,
                    const Program& effect,
                    Scope scope,
                    const SavedSlots& saved,
                    PreviewRecorder& preview) {
    RunOptions options = read_options(Mode::Preview, Kind::Effect, settings, scope, saved);
    options.preview = &preview;
    if (!vm.run(effect, host, options).ok) {
        preview.clear();
        return false;
    }
    return true;
}

PaymentFlow payment_flow(const World& world,
                         DynastyId house,
                         std::span<const PreviewEvent> events,
                         std::span<const std::optional<cmd::PostEventMoney>> payments,
                         std::size_t& pos,
                         bool alternatives = false) {
    std::optional<PaymentFlow> result;
    while (pos < events.size()) {
        const auto& node = events[pos++];
        if (node.type == PreviewEvent::Type::GroupEnd) {
            break;
        }
        PaymentFlow next;
        if (node.type == PreviewEvent::Type::GroupBegin) {
            next = payment_flow(world, house, events, payments, pos, node.group == PreviewGroup::RandomList);
            if (node.group == PreviewGroup::Chance && node.value < kPpmOne) {
                next.alternate({});
            }
        } else if (const auto& money = payments[pos - 1]) {
            next.append(world, house, *money);
        }
        if (!result) {
            result = next;
        } else if (alternatives) {
            result->alternate(next);
        } else {
            result->append(next);
        }
    }
    return result.value_or(PaymentFlow{});
}

economy::Kopecks payment_shortfall(const TriggerEnv& env, std::span<const PreviewEvent> events) {
    // Random scope iterators report one example. It cannot prove a shortfall for the selected scope.
    if (std::ranges::any_of(events, [](const PreviewEvent& node) {
            return node.type == PreviewEvent::Type::IterPick && node.index > 1;
        })) {
        return 0;
    }
    std::vector<std::optional<cmd::PostEventMoney>> payments(events.size());
    std::vector<DynastyId> paying_houses;
    EffectEnv effect_env;
    effect_env.triggers = env;
    std::vector<Command> cmds;
    for (std::size_t i = 0; i < events.size(); ++i) {
        const auto& line = events[i];
        if (line.type != PreviewEvent::Type::Line || line.line_kind != PreviewLineKind::Effect ||
            (line.code != kEffPay && line.code != kEffReceive)) {
            continue;
        }
        cmds.clear();
        if (effect_commands(effect_env, line.code, line.scope, line.args, cmds) != EffectStatus::Issued ||
            cmds.empty()) {
            continue;
        }
        if (const auto* money = std::get_if<cmd::PostEventMoney>(&cmds.front().payload)) {
            payments[i] = *money;
            if (line.code == kEffPay &&
                std::ranges::find(paying_houses, money->dynasty) == paying_houses.end()) {
                paying_houses.push_back(money->dynasty);
            }
        }
    }
    economy::Kopecks largest = 0;
    for (DynastyId house : paying_houses) {
        std::size_t pos = 0;
        const PaymentFlow flow = payment_flow(*env.world, house, events, payments, pos);
        largest = std::max(largest, flow.shortfall(*env.world, house));
    }
    return largest;
}

bool has_pay(const Program& effect) {
    return std::ranges::any_of(
        effect.code, [](const Instr& in) { return static_cast<Op>(in.op) == Op::kEmit && in.a == kEffPay; });
}

bool has_random_test(const Program& program) {
    return std::ranges::any_of(program.code, [](const Instr& in) {
        return static_cast<Op>(in.op) == Op::kRandPermille && in.b == 0;
    });
}

economy::Breakdown accumulator(Vm& vm,
                               WorldVmHost& host,
                               RunOptions options,
                               const Program& program,
                               std::uint16_t code,
                               BreakdownRecorder::Conversion convert = nullptr) {
    BreakdownRecorder recorder(code, code + 1);
    options.kind = Kind::Value;
    options.tracer = &recorder;
    const RunResult r = vm.run(program, host, options);
    if (!r.ok || !r.has_value) {
        return {};
    }
    if (convert == nullptr) {
        return recorder.build(r.fixed());
    }
    const auto unit = code == kEventChance ? economy::Unit::Ppm : economy::Unit::Points;
    return recorder.build(r.fixed(), unit, convert);
}

}  // namespace

std::uint32_t chance_ppm(core::Fixed64 percent) noexcept {
    const std::int64_t raw = std::clamp<std::int64_t>(percent.raw(), 0, 100 * core::Fixed64::one_raw);
    return static_cast<std::uint32_t>((raw * 10'000) >> core::Fixed64::frac_bits);
}

std::uint32_t option_weight(core::Fixed64 value) noexcept {
    const std::int64_t raw = value.raw() >> (core::Fixed64::frac_bits - 8);
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(raw, 0, 1 << 22));
}

std::uint32_t pool_weight(core::Fixed64 value) noexcept {
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(value.raw() >> 16, 0, 1 << 20));
}

economy::Kopecks option_payment_shortfall(const TriggerEnv& env,
                                          const EventSettings& settings,
                                          Vm& vm,
                                          WorldVmHost& host,
                                          const Program& effect,
                                          Scope scope,
                                          const SavedSlots& saved) {
    if (!has_pay(effect) || has_random_test(effect)) {
        return 0;
    }
    PreviewRecorder preview(true);
    return preview_effect(vm, host, settings, effect, scope, saved, preview) && !preview.has_uncertain_scope()
               ? payment_shortfall(env, preview.events())
               : 0;
}

OptionPreview preview_option(const TriggerEnv& env,
                             const Catalog& catalog,
                             const EventSet& set,
                             const EventDef& def,
                             std::size_t index,
                             Scope scope,
                             const SavedSlots& saved) {
    OptionPreview out;
    if (env.world == nullptr || index >= def.options.size()) {
        return out;
    }
    const OptionDef& option = def.options[index];
    Vm vm;
    WorldVmHost host(*env.world, catalog, env);
    const RunOptions trace = read_options(Mode::Trace, Kind::Trigger, set.settings, scope, saved);
    out.visible = !option.visible || vm.run(*option.visible, host, trace).truthy();
    if (!out.visible) {
        return out;
    }

    out.available = true;
    if (option.available) {
        TraceRecorder recorder;
        RunOptions options = trace;
        options.tracer = &recorder;
        out.available = vm.run(*option.available, host, options).truthy();
        out.failed_requirement = recorder.failed_requirement();
        out.uncertain = std::ranges::any_of(recorder.leaves(), [](const TraceLeaf& leaf) {
            return leaf.op == Op::kRandPermille && leaf.v0 > 0 && leaf.v0 < kPpmOne;
        });
    }
    if (option.effect) {
        out.effect_aborted =
            !preview_effect(vm, host, set.settings, *option.effect, scope, saved, out.effects);
        if (out.available && !out.effect_aborted && !out.effects.has_uncertain_scope() &&
            has_pay(*option.effect) && !has_random_test(*option.effect)) {
            out.shortfall = payment_shortfall(env, out.effects.events());
            out.available = out.shortfall == 0;
        }
    }
    if (option.ai_chance) {
        out.ai_weight =
            accumulator(vm, host, trace, *option.ai_chance, kOptionAiWeight, [](Word w) noexcept -> Word {
                return Word{option_weight(fixed_from_word(w))} << 8;
            });
    }
    if (def.weight) {
        RunOptions pool = trace;
        pool.saved = {};
        out.pool_weight = accumulator(vm, host, pool, *def.weight, kPoolWeight, [](Word w) noexcept -> Word {
            return pool_weight(fixed_from_word(w));
        });
    }
    if (def.chance) {
        out.chance = accumulator(vm, host, trace, *def.chance, kEventChance, [](Word w) noexcept -> Word {
            return chance_ppm(fixed_from_word(w));
        });
    } else if (def.mtth_days > 0) {
        const Meta& meta = env.world->event_state().meta;
        const auto recipient = recipient_of(*env.world, scope);
        const auto frequency = set.settings.frequency_applies_to_all || game::is_player(*env.world, recipient)
                                   ? meta.frequency_permille
                                   : kDefaultFrequencyPermille;
        std::array<bool, kPulseKindCount> seen{};
        for (const OnSub& sub : def.on) {
            const OnActionEntry* action = catalog.find_on_action_code(sub.action);
            if (action == nullptr || action->pulse == PulseKind::None ||
                seen[static_cast<std::size_t>(action->pulse)]) {
                continue;
            }
            seen[static_cast<std::size_t>(action->pulse)] = true;
            auto& mtth = out.mtth.emplace_back();
            mtth.pulse = action->pulse;
            (void)event_mtth_probability(
                def,
                set.settings,
                action->pulse,
                frequency,
                [&](const Program& trigger) { return vm.run(trigger, host, trace).truthy(); },
                &mtth.chance);
        }
    }
    return out;
}

OptionPreview preview_option(const TriggerEnv& env,
                             const Catalog& catalog,
                             const EventSet& set,
                             const Instance& instance,
                             std::size_t index) {
    const auto* def = set.find(instance.event_key);
    if (def == nullptr || index >= kMaxEventOptions || index >= def->options.size()) {
        return {};
    }
    auto out = preview_option(env,
                              catalog,
                              set,
                              *def,
                              index,
                              instance.scope,
                              unpack_saved(*def, instance.saved, instance.saved_count));
    if (out.visible && out.uncertain && out.shortfall == 0) {
        out.available = (instance.avail_mask & (1U << index)) != 0;
    }
    return out;
}

}  // namespace pat::sim::events
