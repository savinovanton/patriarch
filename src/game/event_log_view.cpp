#include "pat/game/event_log_view.hpp"

#include "pat/game/campaign_labels.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/health.hpp"
#include "pat/sim/marriage_text.hpp"

#include <cstdint>
#include <limits>
#include <map>
#include <string_view>

#include "crisis_report_text.hpp"

namespace pat::game {
namespace {

namespace ev = sim::events;
using loc::Arg;
using sim::ChronicleKind;

template <class Key, class ToKey>
std::map<Key, std::string> template_keys(const loc::Localizer& loc, std::string_view prefix, ToKey to_key) {
    std::map<Key, std::string> result;
    for (const auto& language : loc.chain()) {
        for (const auto& key : loc.keys(language)) {
            if (key.starts_with(prefix)) {
                result.try_emplace(to_key(ev::event_key(key)), key);
                result.try_emplace(to_key(ev::event_key(std::string_view(key).substr(prefix.size()))), key);
            }
        }
    }
    return result;
}

std::string
event_root(const loc::Localizer& loc, const sim::World& world, const ev::EventDef* event, std::int32_t id) {
    if (event != nullptr && id >= 0) {
        const auto value = static_cast<std::uint32_t>(id);
        switch (event->scope) {
            case ev::ScopeKind::Character: {
                const auto name = character_display_name(world, sim::CharacterId(value));
                if (!name.empty()) {
                    return name;
                }
                break;
            }
            case ev::ScopeKind::Dynasty: {
                const sim::DynastyId dynasty(value);
                if (world.exists(dynasty)) {
                    return dynasty_name(dynasty);
                }
                break;
            }
            case ev::ScopeKind::Realm:
                return loc.format("tooltip.event.scope.realm");
            default:
                break;
        }
    }
    return id >= 0 ? loc.format("tooltip.event.scope.other", {Arg("id", id)})
                   : loc.format("tooltip.event.no_target");
}

std::string_view chronicle_note_key(const sim::ChronicleEntry& entry) {
    const auto param = entry.param;
    if (const auto* report = detail::report_text(param))
        return report->chronicle;
    switch (param) {
        case sim::crisis::kNoteClaimPressed:
            return "chronicle.claim.pressed";
        case sim::crisis::kNoteClaimWithdrawn:
            return "chronicle.claim.withdrawn";
        case sim::crisis::kNoteClaimSupported:
            return "chronicle.claim.supported";
        case sim::crisis::kNotePlotClosed:
            return "chronicle.plot.closed";
        case sim::crisis::kNotePlotExposed:
            return "chronicle.plot.exposed";
        case sim::crisis::kNoteCoupSucceeded:
            return "chronicle.coup.success";
        case sim::crisis::kNoteCoupPartial:
            return "chronicle.coup.partial";
        case sim::crisis::kNoteCoupFailed:
            return "chronicle.coup.failed";
        case static_cast<std::int32_t>(sim::CommandType::FoundDynasty):
            return "chronicle.game.founded";
        case sim::kNoteStressStrained:
            return "chronicle.stress.strained";
        case sim::kNoteStressBreaking:
            return "chronicle.stress.breaking";
        case sim::kNoteComeOfAge:
            return "chronicle.come_of_age";
    }
    if (param >= sim::crisis::kPhaseNoteBase && param <= sim::crisis::kPhaseNoteBase + sim::crisis::kMaxPhase)
        return sim::crisis::phase_text_key(static_cast<std::uint8_t>(param - sim::crisis::kPhaseNoteBase));
    if (param >= sim::kDisgracedNote && param <= sim::kDisgraceEndedNote)
        return sim::court_chronicle_key(static_cast<std::uint16_t>(param));
    if (param >= 0 && param <= std::numeric_limits<std::uint16_t>::max()) {
        if (const auto key = sim::marriage_chronicle_key(static_cast<std::uint16_t>(param), entry.b.valid());
            !key.empty()) {
            return key;
        }
    }
    return "chronicle.note";
}

std::string_view chronicle_key(const sim::ChronicleEntry& entry,
                               const std::map<std::int32_t, std::string>& editorial) {
    switch (entry.kind) {
        case ChronicleKind::Birth:
            return "chronicle.birth";
        case ChronicleKind::Death:
            return "chronicle.death";
        case ChronicleKind::HeadChanged:
            return entry.b.valid() ? "chronicle.head_changed" : "chronicle.head_cleared";
        case ChronicleKind::Extinction:
            return "chronicle.extinction";
        case ChronicleKind::Note: {
            const auto key = editorial.find(entry.param);
            return key != editorial.end() ? std::string_view(key->second) : chronicle_note_key(entry);
        }
    }
    return "chronicle.note";
}

}  // namespace

std::vector<JournalViewRow> build_journal(const loc::Localizer& loc,
                                          const sim::World& world,
                                          const ev::EventSet& events,
                                          sim::DynastyId recipient,
                                          const ev::JournalFilter& filter) {
    const auto entries = ev::player_journal(world, recipient, filter);
    std::vector<JournalViewRow> out;
    if (entries.empty()) {
        return out;
    }
    auto label_keys = template_keys<ev::EventKey>(loc, "journal.", [](ev::EventKey hash) { return hash; });
    label_keys.merge(template_keys<ev::EventKey>(loc, "chronicle.", [](ev::EventKey hash) { return hash; }));
    out.reserve(entries.size());
    for (const auto& entry : entries) {
        const auto* event = events.find(entry.key);
        const auto root = event_root(loc, world, event, entry.a);
        const Arg args[] = {{"a", entry.a},
                            {"b", entry.b},
                            {"param", entry.param},
                            {"n", entry.param},
                            {"root", root},
                            {"character", root},
                            {"dynasty", root},
                            {"province", root}};
        const auto label = label_keys.find(entry.key);
        std::string_view key = "journal.notification";
        if (label != label_keys.end()) {
            key = label->second;
        } else if (event != nullptr && loc.resolves(event->title_key)) {
            key = event->title_key;
        }
        out.push_back({entry, format_date(loc, entry.date), loc.format(key, args)});
    }
    return out;
}

std::vector<ChronicleViewRow> build_chronicle(const loc::Localizer& loc,
                                              const sim::World& world,
                                              sim::DynastyId dynasty,
                                              const ChronicleFilter& filter,
                                              const core::StringInterner* names,
                                              const content::ScenarioDefinition* campaign) {
    const auto entries = world.query_chronicle(
        dynasty, filter.from.value_or(sim::kNoDate), filter.through.value_or(world.today()), filter.kind);
    std::vector<ChronicleViewRow> out;
    if (entries.empty()) {
        return out;
    }
    const auto editorial = template_keys<std::int32_t>(loc, "chronicle.", ev::chronicle_event_param);
    out.reserve(entries.size());
    const auto name = [&](sim::CharacterId person) {
        const auto visible = character_display_name(loc, world, person, names, campaign);
        return visible.empty() ? loc.format("chronicle.unknown_person") : visible;
    };
    for (const auto& entry : entries) {
        const std::string a = name(entry.a);
        const std::string b = name(entry.b);
        const Arg args[] = {{"a", a},
                            {"b", b},
                            {"param", entry.param},
                            {"character", a},
                            {"who", a},
                            {"predecessor", a},
                            {"successor", b},
                            {"groom", a},
                            {"bride", b}};
        out.push_back(
            {entry, format_date(loc, entry.date), loc.format(chronicle_key(entry, editorial), args)});
    }
    return out;
}

}  // namespace pat::game
