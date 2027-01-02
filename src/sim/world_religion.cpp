// Opt-in, World-owned religion tables and their derived transition index.
#include "pat/sim/religion/shares.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "sorted_rows.hpp"

namespace pat::sim {
namespace {
bool metric(std::int32_t value) {
    return value >= 0 && value <= 10000;
}
std::uint8_t official_faith(const religion::ValidationContext& context) {
    const auto official =
        std::ranges::find(context.status, static_cast<std::uint8_t>(religion::FaithStatus::Official));
    return official == context.status.end() ? 0
                                            : static_cast<std::uint8_t>(official - context.status.begin());
}

using TransitionKey = std::pair<Date, DynastyId>;

std::optional<TransitionKey> transition_key(const religion::DynastyFaithRow& row) {
    if (row.pending_target == 0)
        return std::nullopt;
    return TransitionKey{row.pending_due, row.dynasty};
}

std::vector<TransitionKey> build_religion_transitions(std::span<const religion::DynastyFaithRow> rows) {
    std::vector<TransitionKey> transitions;
    for (const auto& row : rows)
        if (const auto key = transition_key(row))
            transitions.push_back(*key);
    std::ranges::sort(transitions);
    return transitions;
}
}  // namespace

bool World::religion_faith_exists(std::uint8_t faith) const {
    return faith > 0 && faith <= religion::kMaxFaiths && religion_context_.status[faith] != 0;
}

bool World::init_religion_context(const religion::ReligionRules& rules, std::uint8_t default_faith) {
    if (!religion::validate(rules))
        return false;

    religion::ValidationContext context;
    context.keys.resize(rules.faiths.size() + 1);
    context.marriage_mixed_penalty = rules.marriage_mixed_penalty;
    for (const auto& faith : rules.faiths) {
        context.keys[faith.id] = faith.key;
        context.mixed_marriage[faith.id] = faith.mixed_marriage;
        context.status[faith.id] = static_cast<std::uint8_t>(faith.status);
        const auto first = std::ranges::find(rules.faiths, faith.family, &religion::FaithDef::family);
        context.family[faith.id] = first->id;
    }
    const auto official = official_faith(context);
    if (religion_enabled() && religion_.meta.official_faith != official)
        return false;
    if (default_faith == 0 && !religion_enabled())
        default_faith = official;
    if (default_faith == 0 || default_faith > religion::kMaxFaiths || context.status[default_faith] == 0)
        return false;

    context.favor_baseline_x100 = rules.favor_baseline_support * 100;
    context.schism_cap_x100 = rules.favor_schism_cap * 100;
    religion::ProvinceFaithRow implicit;
    implicit.faith[0] = default_faith;
    implicit.share_pm[0] = 1000;
    context.default_band = religion::faith_share_band(implicit, rules);
    context.rules_hash = rules.hash();
    religion_context_ = context;
    return true;
}

bool World::enable_religion(const religion::ReligionRules& rules, std::uint8_t default_faith) {
    if (!dynasty_mode() || religion_enabled() || !is_sane_date(today()) ||
        !init_religion_context(rules, default_faith)) {
        return false;
    }
    const auto official = official_faith(religion_context_);
    religion_.meta.enabled = 1;
    religion_.meta.official_faith = official;
    religion_.meta.default_faith = default_faith == 0 ? official : default_faith;
    return true;
}

bool World::set_religion_meta(const religion::ReligionMeta& meta) {
    const auto& old = religion_.meta;
    if (!religion_enabled() || meta.enabled != old.enabled || meta.official_faith != old.official_faith ||
        meta.default_faith != old.default_faith || meta.log_seq != old.log_seq || meta.ob_avg_pm > 1000 ||
        meta.stance_changes < old.stance_changes || meta.councils < old.councils ||
        meta.vetoes < old.vetoes) {
        return false;
    }
    religion_.meta = meta;
    return true;
}

const char* World::religion_church_problem(const religion::ChurchState& r) const {
    if (!detail::enum_in(r.head_form, 1, 3) || !detail::enum_in(r.agenda, 1, 3) ||
        !detail::enum_in(r.policy, 0, 2) || !detail::enum_in(r.council_stage, 0, 1) ||
        !detail::enum_in(r.council_form, 2, 3)) {
        return "REL: invalid Church enum";
    }
    if (!metric(r.authority_x100) || !metric(r.unity_x100) || !metric(r.dependence_x100) ||
        !metric(r.veto_heat_x100) || !metric(r.conflict_sent_x100) || r.wealth_kop < 0 ||
        r.council_pressure_x100 < 0 || r.council_support_x100 < 0) {
        return "REL: invalid Church metric";
    }
    for (Date date : {r.head_since,
                      r.agenda_since,
                      r.policy_locked_until,
                      r.council_opened,
                      r.council_due,
                      r.council_ready}) {
        if (!is_sane_date_or_none(date))
            return "REL: invalid Church date";
    }
    if ((r.head_since != kNoDate && r.head_since > today()) ||
        (r.agenda_since != kNoDate && r.agenda_since > today()))
        return "REL: future Church history";
    if (r.council_stage == religion::CouncilStage::Convened) {
        if (r.head_form != religion::HeadForm::Locum || !is_sane_date(r.council_opened) ||
            !is_sane_date(r.council_due) || r.council_opened > today() || r.council_due <= r.council_opened) {
            return "REL: invalid open Council";
        }
    } else if (r.council_opened != kNoDate || r.council_due != kNoDate) {
        return "REL: closed Council has pending dates";
    }
    return nullptr;
}

bool World::set_church_state(const religion::ChurchState& row) {
    if (!religion_enabled() || religion_church_problem(row) != nullptr)
        return false;
    religion_.church = row;
    return true;
}

const char* World::religion_dynasty_problem(const religion::DynastyFaithRow& r) const {
    if (!exists(r.dynasty) || dynasty_extinct(r.dynasty))
        return "REL: unknown or extinct dynasty";
    if (!religion_faith_exists(r.faith) || !detail::enum_in(r.stance, 1, 2))
        return "REL: invalid house faith or stance";
    const bool support = r.stance == religion::FaithStance::Support;
    if (support ? r.faith != religion_.meta.official_faith
                : (religion_context_.status[r.faith] !=
                       static_cast<std::uint8_t>(religion::FaithStatus::Persecuted) ||
                   religion_context_.family[r.faith] !=
                       religion_context_.family[religion_.meta.official_faith])) {
        return "REL: house faith and stance disagree";
    }
    if (!metric(r.favor_x100) || (!support && r.favor_x100 > religion_context_.schism_cap_x100) ||
        r.month_gain_x100 < 0 || r.council_donated > 1 || r.sub != 0 || r.hidden != 0 ||
        r.locked_until != kNoDate) {
        return "REL: invalid house metric or M2 field";
    }
    for (Date date : {r.since, r.cooldown_until, r.pending_since, r.pending_due, r.donate_ready}) {
        if (!is_sane_date_or_none(date))
            return "REL: invalid house date";
    }
    if (r.since != kNoDate && r.since > today())
        return "REL: future house stance";
    if (r.pending_target == 0) {
        if (r.pending_since != kNoDate || r.pending_due != kNoDate)
            return "REL: transition dates without target";
    } else if (r.pending_target > 2 || r.pending_target == static_cast<std::uint8_t>(r.stance) ||
               !is_sane_date(r.pending_since) || !is_sane_date(r.pending_due) || r.pending_since > today() ||
               r.pending_due <= r.pending_since) {
        return "REL: invalid house transition";
    }
    // Duration and the five-year post-completion cooldown are command rules (T08): a cancelled
    // transition uses a different duration and cannot be distinguished from the current row alone.
    return nullptr;
}

bool World::set_dynasty_faith(const religion::DynastyFaithRow& row) {
    if (!religion_enabled() || religion_dynasty_problem(row) != nullptr)
        return false;
    // Only the first deviation allocates a row; once materialized a house keeps its row.
    const auto* old = find_dynasty_faith(row.dynasty);
    if (old == nullptr && row == dynasty_faith(row.dynasty)) {
        return true;
    }
    const auto previous_key = old ? transition_key(*old) : std::nullopt;
    const auto key = transition_key(row);
    detail::replace_row(religion_.dynasties, row, &religion::DynastyFaithRow::dynasty);
    if (key != previous_key) {
        if (previous_key)
            detail::erase_sorted(religion_transitions_, *previous_key);
        if (key)
            detail::insert_sorted(religion_transitions_, *key);
    }
    return true;
}
bool World::erase_dynasty_faith(DynastyId dynasty) {
    if (!religion_enabled())
        return false;
    const auto* old = find_dynasty_faith(dynasty);
    if (old == nullptr)
        return false;
    if (const auto key = transition_key(*old))
        detail::erase_sorted(religion_transitions_, *key);
    return detail::erase_row(religion_.dynasties, dynasty, &religion::DynastyFaithRow::dynasty);
}

void World::rebuild_religion_transitions() {
    religion_transitions_ = build_religion_transitions(religion_.dynasties);
}

const religion::DynastyFaithRow* World::find_dynasty_faith(DynastyId dynasty) const {
    return detail::find_row(religion_.dynasties, dynasty, &religion::DynastyFaithRow::dynasty);
}
religion::DynastyFaithRow World::dynasty_faith(DynastyId dynasty) const {
    religion::DynastyFaithRow row;
    row.dynasty = dynasty;
    if (!religion_enabled() || !exists(dynasty) || dynasty_extinct(dynasty)) {
        return row;
    }
    if (const auto* found = find_dynasty_faith(dynasty)) {
        return *found;
    }
    row.faith = religion_.meta.official_faith;
    row.favor_x100 = religion_context_.favor_baseline_x100;
    return row;
}

const char* World::religion_province_problem(const religion::ProvinceFaithRow& r) const {
    if (!exists(r.province) || r.flags != 0)
        return "REL: unknown province or reserved flags";
    std::uint32_t sum = 0;
    bool empty = false;
    std::uint8_t previous = 0;
    for (std::size_t i = 0; i < r.faith.size(); ++i) {
        const auto faith = r.faith[i];
        if (faith == religion::kEmptyFaith) {
            empty = true;
            if (r.share_pm[i] != 0 || r.carry[i] != 0)
                return "REL: occupied empty faith slot";
        } else {
            if (empty || !religion_faith_exists(faith) || faith <= previous || r.carry[i] <= -1000 ||
                r.carry[i] >= 1000) {
                return "REL: invalid faith slot or carry";
            }
            previous = faith;
        }
        sum += r.share_pm[i];
    }
    return sum == 1000 ? nullptr : "REL: faith shares do not sum to 1000";
}
bool World::religion_default_province(const religion::ProvinceFaithRow& r) const {
    if (!std::ranges::all_of(r.carry, [](auto v) { return v == 0; })) {
        return false;
    }
    for (std::size_t i = 0; i < r.faith.size(); ++i) {
        if (r.faith[i] == religion_.meta.default_faith && r.share_pm[i] == 1000) {
            return true;  // Other occupied slots may have zero share; there is no state to retain.
        }
    }
    return false;
}
bool World::set_province_faith(const religion::ProvinceFaithRow& row) {
    if (!religion_enabled() || religion_province_problem(row) != nullptr)
        return false;
    if (religion_default_province(row)) {
        (void)erase_province_faith(row.province);
    } else {
        detail::replace_row(religion_.provinces, row, &religion::ProvinceFaithRow::province);
    }
    return true;
}
bool World::erase_province_faith(ProvinceId province) {
    return religion_enabled() &&
           detail::erase_row(religion_.provinces, province, &religion::ProvinceFaithRow::province);
}
const religion::ProvinceFaithRow* World::find_province_faith(ProvinceId province) const {
    return detail::find_row(religion_.provinces, province, &religion::ProvinceFaithRow::province);
}
religion::ProvinceFaithRow World::province_faith(ProvinceId province) const {
    religion::ProvinceFaithRow row;
    row.province = province;
    if (!religion_enabled() || !exists(province)) {
        return row;
    }
    if (const auto* found = find_province_faith(province)) {
        return *found;
    }
    row.faith[0] = religion_.meta.default_faith;
    row.share_pm[0] = 1000;
    row.band = religion_context_.default_band;
    return row;
}

const char* World::religion_log_problem(const religion::LogEntry& row) const {
    if (!is_sane_date(row.date) || row.date > today() || !detail::enum_in(row.kind, 1, 13))
        return "REL: invalid log date or kind";
    switch (row.kind) {
        case religion::LogKind::AiStance:
            if (row.a < 21701 || row.a > 21705)
                return "REL: invalid AI stance term";
            [[fallthrough]];
        case religion::LogKind::StanceStarted:
        case religion::LogKind::StanceCancelled:
        case religion::LogKind::StanceApplied:
        case religion::LogKind::Donation:
        case religion::LogKind::FavorBand:
            if (!exists(DynastyId(row.subject)))
                return "REL: unknown log dynasty";
            break;
        case religion::LogKind::ShareBand:
            if (!exists(ProvinceId(row.subject)))
                return "REL: unknown log province";
            break;
        default:
            if (row.subject != 0)
                return "REL: nonzero Church log subject";
    }
    return nullptr;
}
std::optional<std::uint32_t> World::append_religion_log(religion::LogEntry row) {
    if (!religion_enabled() || religion_.meta.log_seq >= detail::kMaxCounter - 1)
        return std::nullopt;
    if (row.date == kNoDate)
        row.date = today();
    if (religion_log_problem(row) != nullptr ||
        (!religion_.log.empty() && row.date < religion_.log.back().date))
        return std::nullopt;
    auto next = religion_.meta.log_seq + 1;
    const auto seq = detail::append_ring(religion_.log, religion::kMaxLogEntries, next, row);
    religion_.meta.log_seq = *seq;
    return seq;
}

void World::check_religion_tables(std::vector<std::string>& bad) const {
    if (!religion_enabled()) {
        if (religion_ != religion::State{} || religion_context_ != religion::ValidationContext{} ||
            !religion_transitions_.empty())
            bad.emplace_back("REL: state while disabled");
        return;
    }
    if (!dynasty_mode() || !religion_faith_exists(religion_.meta.official_faith) ||
        religion_.meta.official_faith != official_faith(religion_context_) ||
        !religion_faith_exists(religion_.meta.default_faith) || religion_.meta.ob_avg_pm > 1000)
        bad.emplace_back("REL: invalid metadata or context");
    if (const auto* p = religion_church_problem(religion_.church))
        bad.emplace_back(p);
    if (!detail::ordered_unique(religion_.dynasties, &religion::DynastyFaithRow::dynasty) ||
        !detail::ordered_unique(religion_.provinces, &religion::ProvinceFaithRow::province))
        bad.emplace_back("REL: unordered or duplicate keys");
    if (religion_transitions_ != build_religion_transitions(religion_.dynasties))
        bad.emplace_back("REL: transition index disagrees with house state");
    for (const auto& row : religion_.dynasties)
        if (const auto* p = religion_dynasty_problem(row))
            bad.emplace_back(p);
    for (const auto& row : religion_.provinces) {
        if (const auto* p = religion_province_problem(row))
            bad.emplace_back(p);
        if (religion_default_province(row))
            bad.emplace_back("REL: redundant default province");
    }
    const auto last_seq = religion_.meta.log_seq;
    if (last_seq == detail::kMaxCounter ||
        religion_.log.size() != std::min<std::uint32_t>(last_seq, religion::kMaxLogEntries) ||
        !detail::ordered_unique(religion_.log, &religion::LogEntry::seq) ||
        (religion_.log.empty() ? religion_.meta.log_seq != 0
                               : religion_.log.back().seq != religion_.meta.log_seq))
        bad.emplace_back("REL: invalid ring sequence or size");
    std::uint32_t previous = religion_.log.empty() ? 0 : religion_.log.front().seq - 1;
    Date last = kNoDate;
    for (const auto& row : religion_.log) {
        if (const auto* p = religion_log_problem(row))
            bad.emplace_back(p);
        if (row.seq == 0 || row.seq != previous + 1 || (last != kNoDate && row.date < last))
            bad.emplace_back("REL: discontinuous religion log");
        previous = row.seq;
        last = row.date;
    }
}
}  // namespace pat::sim
