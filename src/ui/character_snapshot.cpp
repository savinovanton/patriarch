#include "pat/ui/character_snapshot.hpp"

#include "pat/core/rng.hpp"
#include "pat/ui/explanation.hpp"

#include <algorithm>
#include <array>

using pat::loc::Arg;

namespace pat::ui {

namespace {

constexpr std::array<const char*, 12> kGivenNames = {"Иван",
                                                     "Пётр",
                                                     "Фёдор",
                                                     "Алексей",
                                                     "Михаил",
                                                     "Борис",
                                                     "Никита",
                                                     "Андрей",
                                                     "Дмитрий",
                                                     "Василий",
                                                     "Григорий",
                                                     "Семён"};
constexpr std::array<const char*, 12> kPatronymics = {"Иванович",
                                                      "Петрович",
                                                      "Фёдорович",
                                                      "Алексеевич",
                                                      "Михайлович",
                                                      "Борисович",
                                                      "Никитич",
                                                      "Андреевич",
                                                      "Дмитриевич",
                                                      "Васильевич",
                                                      "Григорьевич",
                                                      "Семёнович"};
constexpr std::array<const char*, 10> kSurnames = {"Шереметев",
                                                   "Голицын",
                                                   "Долгоруков",
                                                   "Апраксин",
                                                   "Салтыков",
                                                   "Нарышкин",
                                                   "Репнин",
                                                   "Стрешнев",
                                                   "Матвеев",
                                                   "Бутурлин"};
constexpr std::array<const char*, 6> kRoles = {"ui.character.role.stolnik",
                                               "ui.character.role.boyar",
                                               "ui.character.role.voevoda",
                                               "ui.character.role.okolnichy",
                                               "ui.character.role.stryapchy",
                                               "ui.character.role.dyak"};
constexpr std::array<const char*, 4> kHealth = {
    "ui.health.strong", "ui.health.good", "ui.health.weak", "ui.health.sickly"};
constexpr std::array<const char*, 12> kTraits = {"Честолюбивый",
                                                 "Осторожный",
                                                 "Щедрый",
                                                 "Набожный",
                                                 "Хозяйственный",
                                                 "Храбрый",
                                                 "Скрытный",
                                                 "Учёный",
                                                 "Вспыльчивый",
                                                 "Верный",
                                                 "Корыстолюбивый",
                                                 "Тщеславный"};
constexpr std::array<const char*, 6> kKin = {"ui.character.kin.father",
                                             "ui.character.kin.mother",
                                             "ui.character.kin.wife",
                                             "ui.character.kin.son",
                                             "ui.character.kin.daughter",
                                             "ui.character.kin.brother"};

template <class A>
const char* pick(core::Pcg32& rng, const A& list) {
    return list[rng.bounded(static_cast<std::uint32_t>(list.size()))];
}

/// Builds a three-level breakdown whose terms sum exactly to `total`.
Explanation make_skill_explanation(const loc::Localizer& loc,
                                   core::Pcg32& rng,
                                   const std::string& name,
                                   int total,
                                   const std::vector<std::string>& traits) {
    Explanation root;
    root.label = name;
    root.value = std::to_string(total);
    root.note = loc.format("ui.skill.note", {Arg("min", 0), Arg("max", kSkillMax)});

    int remaining = total;
    const auto add = [&](Explanation term) {
        remaining -= std::stoi(term.value);
        root.terms.push_back(std::move(term));
    };

    const int base = std::min(total, static_cast<int>(rng.range(2, 6)));
    add({loc.format("ui.explain.base"), signed_value(base), "", {}});

    // Education, with a mentor (who has a breakdown of their own) and optionally study abroad.
    const int education = std::min(std::max(remaining - 1, 0), static_cast<int>(rng.range(1, 8)));
    if (education > 0) {
        Explanation edu{loc.format("ui.explain.education"), signed_value(education), "", {}};
        const int abroad = education >= 3 ? 1 : 0;
        const int mentor = education - abroad;
        Explanation mentor_term{loc.format("ui.explain.mentor"), signed_value(mentor), "", {}};
        const int mentor_skill = mentor / 2;
        mentor_term.terms.push_back(
            {loc.format("ui.explain.mentor_skill"), signed_value(mentor_skill), "", {}});
        if (mentor - mentor_skill != 0) {
            mentor_term.terms.push_back(
                {loc.format("ui.explain.pupil_effort"), signed_value(mentor - mentor_skill), "", {}});
        }
        edu.terms.push_back(std::move(mentor_term));
        if (abroad > 0) {
            edu.terms.push_back({loc.format("ui.explain.abroad"), signed_value(abroad), "", {}});
        }
        add(std::move(edu));
    }

    // Traits.
    const int trait_value = static_cast<int>(rng.range(0, 4)) - 1;
    if (trait_value != 0 && !traits.empty()) {
        Explanation tr{loc.format("ui.explain.traits"), signed_value(trait_value), "", {}};
        tr.terms.push_back({loc.format("ui.explain.trait_named", {Arg("name", traits.front())}),
                            signed_value(trait_value),
                            "",
                            {}});
        add(std::move(tr));
    }

    // Whatever is left is attributed to age and experience.
    if (remaining != 0) {
        add({loc.format("ui.explain.age_experience"), signed_value(remaining), "", {}});
    }
    return root;
}

}  // namespace

void RelativeCard::set_opinion(int value) {
    opinion = value;
    opinion_key = value >= 40   ? "ui.character.opinion.favourable"
                  : value >= 10 ? "ui.character.opinion.good"
                  : value == 0  ? "ui.character.opinion.neutral"
                                : "ui.character.opinion.cool";
}

std::string CharacterSnapshot::full_name() const {
    std::string name;
    for (const auto* part : {&given_name, &patronymic, &surname}) {
        if (!part->empty()) {
            if (!name.empty()) {
                name += ' ';
            }
            name += *part;
        }
    }
    return name;
}

CharacterSnapshot
make_test_character(const loc::Localizer& loc, std::uint32_t seed, std::size_t relation_count) {
    core::Pcg32 rng(seed, 0xC4A5ULL);
    CharacterSnapshot c;
    c.given_name = pick(rng, kGivenNames);
    c.patronymic = pick(rng, kPatronymics);
    c.surname = pick(rng, kSurnames);
    c.role = pick(rng, kRoles);
    c.health = pick(rng, kHealth);
    c.age = static_cast<int>(rng.range(18, 70));
    for (int& s : c.skills) {
        s = static_cast<int>(rng.range(2, 18));
    }
    const int trait_count = static_cast<int>(rng.range(2, 4));
    for (int i = 0; i < trait_count; ++i) {
        const std::string t = pick(rng, kTraits);
        bool dup = false;
        for (const std::string& have : c.traits) {
            dup = dup || have == t;
        }
        if (!dup) {
            c.traits.push_back(t);
        }
    }
    for (std::size_t i = 0; i < kSkillCount; ++i) {
        c.skill_explanations[i] =
            make_skill_explanation(loc, rng, loc.format(kSkillKeys[i]), c.skills[i], c.traits);
    }
    const int kin_count = static_cast<int>(rng.range(3, 6));
    for (int i = 0; i < kin_count; ++i) {
        RelativeCard card;
        card.name = std::string(pick(rng, kGivenNames)) + " " + c.surname;
        card.kinship = loc.format(pick(rng, kKin));
        card.set_opinion(static_cast<int>(rng.range(0, 90)) - 20);
        c.family.push_back(std::move(card));
    }
    // Fictional values for previews and fixtures of boards 10-13.
    c.female = false;
    c.dynasty_name = loc.format("ui.character.dynasty_name", {Arg("name", c.surname)});
    c.faith = "ui.faith.orthodox";
    c.heir = true;
    c.role_title = "ui.character.title.heir";
    c.badge = "ui.character.badge.first_in_line";
    c.marital = "ui.character.marital.single";
    c.lineage = "ui.character.lineage.legitimate_son";
    c.standing = "ui.character.standing.first_heir";
    c.standing_note = "ui.character.standing.majorat_eldest";
    c.loyalty = static_cast<int>(rng.range(0, 80)) - 10;
    c.health_value = static_cast<int>(rng.range(30, 95));
    c.stress = static_cast<int>(rng.range(5, 70));
    c.stress_label = c.stress >= 50 ? "ui.character.level.high" : "ui.character.level.low";
    c.piety = static_cast<int>(rng.range(10, 90));
    c.piety_label = "ui.character.piety.personal";
    c.succession_note = "ui.character.succession.majorat";
    c.relations.reserve(relation_count);
    for (std::size_t i = 0; i < relation_count; ++i) {
        const int opinion = static_cast<int>(rng.range(0, 100)) - 50;
        const std::string name =
            std::string(pick(rng, kGivenNames)) + " " + pick(rng, kPatronymics) + " " + pick(rng, kSurnames);
        c.relations.push_back(
            loc.format("ui.character.relation.opinion",
                       {Arg("n", i + 1), Arg("name", name), Arg("opinion", signed_value(opinion))}));
    }
    return c;
}

}  // namespace pat::ui
