#include "pat/sim/religion/commands.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/religion/shares.hpp"
#include "pat/sim/religion/text.hpp"

#include <algorithm>

namespace pat::sim::religion {
namespace {
using Verdict = core::Result<void, CommandError>;

const ReligionRules& rules_for(const CommandContent& content) {
    if (content.religion != nullptr)
        return *content.religion;
    static const auto defaults = ReligionRules::defaults();
    return defaults;
}

Verdict validate_internal(const World& world, DynastyId actor, const CommandContent& content) {
    if (actor.valid())
        return deny(Denial::NotAuthorized, Rejection::NotAuthorized);
    if (!world.religion_enabled() || world.religion_rules_hash() != rules_for(content).hash())
        return deny(Denial::Disabled, Rejection::InvalidState);
    return Verdict::ok();
}
}  // namespace

Verdict deny(Denial code, Rejection reason) {
    const auto value = static_cast<std::uint16_t>(code);
    return Verdict::err({reason, text_key(kDenialTexts, value).data(), value});
}

Verdict validate_command(const World& world,
                         DynastyId actor,
                         const cmd::AdjustFaithShare& c,
                         const CommandContent& content) {
    if (auto result = validate_internal(world, actor, content); !result)
        return result;
    const auto& rules = rules_for(content);
    if (!world.exists(c.province))
        return deny(Denial::BadValue, Rejection::UnknownEntity);
    if (std::ranges::find(rules.faiths, c.faith, &FaithDef::id) == rules.faiths.end())
        return deny(Denial::UnknownFaith, Rejection::InvalidArgument);
    if (text_key(kReasonTexts, c.reason).empty() ||
        !can_adjust_faith_share(world, rules, c.province, c.faith, c.delta_pm))
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    return Verdict::ok();
}

void apply_command(World& world, const cmd::AdjustFaithShare& c, const CommandContent& content) {
    PAT_VERIFY(apply_faith_share_adjustment(world, rules_for(content), c.province, c.faith, c.delta_pm));
}

}  // namespace pat::sim::religion
