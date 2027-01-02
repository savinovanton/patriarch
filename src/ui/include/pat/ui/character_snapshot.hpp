#pragma once

#include "pat/loc/localizer.hpp"
#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

// What the character window shows (E3-T07). It is a plain value type - a snapshot - so the UI never
// touches the simulation: the game fills it from an immutable world snapshot, tests from a generator.

namespace pat::ui {

inline constexpr std::size_t kSkillCount = 5;
inline constexpr int kSkillMax = 20;

/// String-table keys of the display names of the five skills (GDD 01 section 2): economy, diplomacy,
/// martial, intrigue, learning.
inline constexpr std::array<const char*, kSkillCount> kSkillKeys = {
    "ui.skill.economy", "ui.skill.diplomacy", "ui.skill.martial", "ui.skill.intrigue", "ui.skill.learning"};

/// One relative card of the family tab (board 11): the name, how he or she is related, and the opinion of
/// him or her about the shown character.
struct RelativeCard {
    std::string name;
    std::string kinship;  ///< ready text, e.g. "Отец · Глава рода"
    int opinion = 0;      ///< signed opinion value
    std::string
        opinion_key;  ///< string-table key of the opinion word, e.g. "ui.character.opinion.favourable"
    Explanation opinion_explanation{};
    /// A known zero opinion is neutral. Leave opinion_key empty for an unavailable opinion.
    void set_opinion(int value);
    [[nodiscard]] bool operator==(const RelativeCard&) const = default;
};

/// Dates are localized Julian dates. An empty date or optional amount represents unavailable data.
namespace marriage_status {

struct Single {
    [[nodiscard]] bool operator==(const Single&) const = default;
};

struct Betrothed {
    FamilyId partner;
    std::string wedding_not_before;
    std::string wedding_deadline;
    std::int64_t agreed_dowry_kop = 0;
    [[nodiscard]] bool operator==(const Betrothed&) const = default;
};

struct Negotiating {
    FamilyId partner;
    std::string sent;
    std::string answer_due;
    std::int32_t days_left = 0;
    std::int64_t cost_kop = 0;
    [[nodiscard]] bool operator==(const Negotiating&) const = default;
};

struct Married {
    FamilyId spouse;
    std::string since;
    std::optional<std::int64_t> dowry_kop;
    [[nodiscard]] bool operator==(const Married&) const = default;
};

struct Widowed {
    FamilyId spouse;
    std::string since;
    std::string mourning_until;
    std::optional<std::int64_t> claim_kop;
    [[nodiscard]] bool operator==(const Widowed&) const = default;
};

struct Tonsured {
    std::string since;
    [[nodiscard]] bool operator==(const Tonsured&) const = default;
};

}  // namespace marriage_status

using MarriageStatus = std::variant<marriage_status::Single,
                                    marriage_status::Betrothed,
                                    marriage_status::Negotiating,
                                    marriage_status::Married,
                                    marriage_status::Widowed,
                                    marriage_status::Tonsured>;

struct EducationTutor {
    FamilyId id;
    std::string name;
    [[nodiscard]] bool operator==(const EducationTutor&) const = default;
};

/// The enrolled course and eligible tutors at the time the character was viewed.
struct CharacterEducation {
    bool available = false;
    std::uint8_t focus = 0;  ///< 1..5 in skill order. Zero means no course is selected.
    int level = 0;
    FamilyId tutor;
    std::string summary;
    std::string unavailable;
    std::vector<EducationTutor> tutors;
    Explanation explanation;
    [[nodiscard]] bool operator==(const CharacterEducation&) const = default;
};

/// Temporary Penpot artwork for adult portraits in the prototype (#254).
enum class CharacterPortrait { Monogram, YoungMan, YoungWoman, OlderMan };

struct CharacterSnapshot {
    std::string given_name;
    std::string patronymic;
    std::string surname;
    std::string role;    ///< string-table key, e.g. "ui.character.role.stolnik"
    std::string health;  ///< string-table key, e.g. "ui.health.strong"
    int age = 0;
    std::array<int, kSkillCount> skills{};
    std::vector<std::string> traits;   ///< content names, ready to show
    std::vector<RelativeCard> family;  ///< all relatives of the scrollable family tab
    /// How each skill value is composed (for tooltips); the root value equals the skill value.
    std::array<Explanation, kSkillCount> skill_explanations;
    std::vector<std::string>
        relations;  ///< one line per acquaintance (kept for the bridge; no window shows it)

    // Character window, boards 10-13. Empty optional labels hide unavailable information.
    bool female = false;       ///< picks "их мнение о нём / о ней"
    std::string dynasty_name;  ///< ready text, "Род Голицыных"
    std::string faith;         ///< string-table key, "ui.faith.orthodox"
    bool heir = false;       ///< first in line: the eyebrow says "наследник" and the position block is filled
    std::string role_title;  ///< key under the portrait ("Наследник рода"); empty: the role of the subtitle
    std::string badge;       ///< key of the green badge under the title ("ПЕРВЫЙ В ОЧЕРЕДИ"); empty: none
    std::string marital;     ///< string-table key of the current status
    std::string lineage;     ///< key under the divider of the identity column ("Законный сын главы рода")
    std::string standing;    ///< key of the position in the house ("Первый наследник")
    std::string standing_note;        ///< key of the line under it ("Майорат · Старший сын")
    int succession_rank = 0;          ///< one-based place in the resolver order, zero when not a candidate
    int loyalty = 0;                  ///< loyalty to the head of the house, signed
    int health_value = 0;             ///< 0-100, the bar of the condition card
    int stress = 0;                   ///< 0-100
    std::string stress_label;         ///< key, "Невысокое"
    int piety = 0;                    ///< 0-100
    std::string piety_label;          ///< key, "Личное"
    std::string summary;              ///< one or two sentences under the traits; empty: none
    std::string office;               ///< ready text of the office; empty: "Должность не занимает"
    std::string claims;               ///< ready text of the claims; empty: "Не заявлены"
    bool education_done = true;       ///< the "continue education" button is dimmed with a note
    bool can_designate_heir = false;  ///< the "make heir" button is live
    std::string succession_note;      ///< key of the note under the last button
    bool envoy_sent = false;  ///< an active negotiation replaces manual matchmaking with the envoy status
    std::vector<std::string> patrons;  ///< connections at court, ready lines; empty shows the empty state

    bool can_search_marriage = true;  ///< legacy previews show the matchmaking action by default
    bool envoy_incoming = false;      ///< the player's house received this envoy

    FamilyId character_id;  ///< stable across refreshes and name changes, invalid for fictional previews
    MarriageStatus marriage_status;
    CharacterEducation education;
    CharacterPortrait portrait = CharacterPortrait::Monogram;  ///< Legacy fictional scene artwork.
    std::string portrait_file;  ///< Trusted art-relative filename for a real character; takes precedence.
    bool archived = false;
    std::string born_on;
    std::string died_on;
    std::string death_cause;
    int fertility = 0;
    Explanation age_explanation;
    Explanation loyalty_explanation;
    Explanation health_explanation;
    Explanation stress_explanation;
    Explanation piety_explanation;
    Explanation fertility_explanation;
    Explanation succession_explanation;
    Explanation claims_explanation;
    std::vector<Explanation> trait_explanations;

    [[nodiscard]] std::string full_name() const;
    [[nodiscard]] bool operator==(const CharacterSnapshot&) const = default;
};

/// Deterministic fictional character (real clan names, invented people), for the spike and tests. The
/// phrases of the family and relation lines and of the skill breakdowns come from `loc`; names and
/// traits are placeholder content until the dynasty systems provide them.
[[nodiscard]] CharacterSnapshot
make_test_character(const loc::Localizer& loc, std::uint32_t seed, std::size_t relation_count = 1000);

}  // namespace pat::ui
