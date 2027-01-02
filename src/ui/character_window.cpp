#include "pat/ui/character_window.hpp"

#include "pat/core/log.hpp"
#include "pat/ui/text.hpp"

#include <RmlUi/Core.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>

#include "art_paths.hpp"

namespace pat::ui {

namespace {

using loc::Arg;

constexpr const char* kModelName = "character";

// Icons of the skill cards (board 10): the file name suffix picks the colour.
constexpr std::array<const char*, kSkillCount> kSkillIcons = {"coin", "globe", "sword", "quill", "scroll"};

struct SkillCard {
    Rml::String name;
    int value = 0;
    Rml::String of;       // "/ 20"
    Rml::String width;    // CSS width of the bar fill, e.g. "65%"
    Rml::String tip;      // tooltip key, e.g. "skill:0"
    Rml::String icon;     // path of the icon file
    Rml::String left;     // CSS left of the card in design pixels
    bool strong = false;  // the best skill is drawn green
};

struct ConditionCard {
    Rml::String label;
    Rml::String value;  // "78", or a dash when the world cannot say
    Rml::String of;     // "/ 100", empty for the dash
    Rml::String word;   // "Хорошее"
    Rml::String tip;
    Rml::String width;
    Rml::String icon;
    Rml::String left;
};

struct RelativeView {
    Rml::String name;
    Rml::String kin;
    Rml::String badge;  // "+46 · Благосклонен", empty: none
    Rml::String initials;
};

struct RelationCard {
    Rml::String name;
    Rml::String cause;
    Rml::String opinion;
    Rml::String reverse;
    Rml::String level;
    Rml::String tip;
    Rml::String tone;
    Rml::String reverse_tone;
    bool selected = false;
    bool feud = false;
};

struct RelationTerm {
    Rml::String label;
    Rml::String value;
};

struct RelationPanel {
    Rml::String tab, heading, member, outgoing, incoming, conflict, causes, empty, select;
    Rml::String gift, mediate;
    Rml::String banner, summary, title, value, note, gift_denial, mediation_denial;
    std::vector<RelationTerm> terms;
    std::vector<Rml::String> lines;
    bool active = false;
    bool has_rows = false;
    bool feud = false;
    bool selected = false;
    bool can_gift = false;
    bool can_mediate = false;
};

const char* relation_tone(core::Fixed32 value) {
    if (value == core::Fixed32{}) {
        return "";
    }
    return value < core::Fixed32{} ? "relation-negative" : "relation-positive";
}

std::string relation_points(const loc::Localizer& loc, core::Fixed32 value) {
    const auto raw = static_cast<std::int64_t>(value.raw());
    const auto magnitude = raw < 0 ? -raw : raw;
    const auto tenths = (magnitude * 10 + core::Fixed32::one_raw / 2) / core::Fixed32::one_raw;
    if (tenths % 10 == 0) {
        return format_delta(loc, raw < 0 ? -tenths / 10 : tenths / 10);
    }
    return std::string(raw < 0 ? "−" : "+") +
           loc.format("ui.fmt.decimal", {Arg("whole", tenths / 10), Arg("frac", tenths % 10)});
}

/// Captions of the window (one struct so the document reads them as `t.name`).
struct CharacterTexts {
    Rml::String eyebrow;
    Rml::String subtitle;
    Rml::String to_tree;
    Rml::String tab_overview;
    Rml::String tab_family;
    Rml::String h_skills;
    Rml::String h_scale;
    Rml::String h_traits;
    Rml::String h_condition;
    Rml::String h_position;
    Rml::String h_actions;
    Rml::String h_family;
    Rml::String h_opinion;
    Rml::String h_court;
    Rml::String role_title;
    Rml::String badge;
    Rml::String marital_label;
    Rml::String marital;
    Rml::String lineage;
    Rml::String standing;
    Rml::String standing_note;
    Rml::String loyalty_label;
    Rml::String loyalty;
    Rml::String summary;
    Rml::String office_title;
    Rml::String office;
    Rml::String claims_title;
    Rml::String claims;
    Rml::String claims_tip;
    Rml::String cmd_marry;
    Rml::String cmd_tree;
    Rml::String cmd_educate;
    Rml::String cmd_heir;
    Rml::String educate_note;
    Rml::String succession_note;
    Rml::String court_title;
    Rml::String court_text;
    Rml::String court_note;
    Rml::String born;
    Rml::String died;
    Rml::String cause;
    Rml::String fertility;
    Rml::String fertility_value;
    Rml::String edu_title;
    Rml::String edu_focus;
    Rml::String edu_tutor;
    Rml::String edu_apply;
    Rml::String edu_cancel;
};

std::string dp(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.0fdp", v);
    return buf;
}

std::string percent(int value, int max) {
    return std::to_string(std::clamp(value, 0, max) * 100 / max) + "%";
}

}  // namespace

struct CharacterWindow::Impl {
    engine::UiContext* ui = nullptr;
    const loc::Localizer* loc = nullptr;
    Rml::DataModelHandle handle;
    std::string source_url;  // identifies the document even after a hot reload replaced it
    std::string icons_rel;
    Rml::String art;
    Rml::String decor;
    Rml::String house_letter;
    Rml::String portrait;
    CharacterSnapshot snapshot;
    std::function<void(const std::string&)> on_command;

    EducationHandler on_education;
    bool editing = false;
    bool submitted = false;
    bool can_apply = false;
    int focus = 0;
    int tutor = 0;
    Rml::String warning;
    std::vector<Rml::String> tutor_names;

    // ---- bound variables (names are used by the document)
    CharacterTexts t;
    Rml::String full_name;
    Rml::String initials;
    Rml::String tab = "overview";
    Rml::String crown_icon;
    std::vector<SkillCard> skills;
    std::vector<ConditionCard> conditions;
    std::vector<Rml::String> traits;
    std::vector<RelativeView> relatives;
    std::vector<Rml::String> patrons;
    bool has_badge = false;
    bool has_standing = false;
    bool has_summary = false;
    bool has_lineage = false;
    bool has_marital = false;
    bool can_educate = false;
    bool can_heir = false;
    bool can_marry = false;
    bool envoy_sent = false;
    bool has_patrons = false;

    RelationPanel relations;
    std::vector<RelationRowView> relation_rows;
    std::vector<RelationCard> relation_cards;
    GiftPreview gift;
    FamilyId relation_target;
    std::function<void(FamilyId, FamilyId)> on_mediation;
    std::function<void(FamilyId)> on_gift;
    std::function<std::optional<RelationTooltipView>(FamilyId, FamilyId)> on_relation_tip;
    mutable std::optional<RelationTooltipView> hover_relation_tip;

    [[nodiscard]] Rml::ElementDocument* find_document() const {
        Rml::Context* ctx = ui->context();
        for (int i = 0; i < ctx->GetNumDocuments(); ++i) {
            Rml::ElementDocument* doc = ctx->GetDocument(i);
            if (doc != nullptr && doc->GetSourceURL() == source_url) {
                return doc;
            }
        }
        return nullptr;
    }

    void reset_family_scroll() {
        if (Rml::ElementDocument* doc = find_document()) {
            if (Rml::Element* scroll = doc->GetElementById("relatives-scroll")) {
                scroll->SetScrollTop(0.0f);
                // Replace any scroll animation still running on this list with a zero-distance scroll.
                scroll->ScrollTo({0.0f, 0.0f}, Rml::ScrollBehavior::Auto);
            }
        }
    }

    void set_tab(std::string_view next_tab) {
        if (tab == next_tab) {
            return;
        }
        if (next_tab == "relations" && !relations.active) {
            return;
        }
        if (next_tab == "relations") {
            cancel_education();
        }
        if (tab == "family") {
            reset_family_scroll();
        }
        tab = next_tab;
        handle.DirtyVariable("tab");
    }

    [[nodiscard]] std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return loc->format(key, args);
    }
    [[nodiscard]] std::string key_text(const std::string& key) const {
        return key.empty() ? std::string{} : text(key);
    }

    std::string relation_text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return text("ui.character.relations." + std::string(key), args);
    }

    std::string relation_level(RelationLevel level) const {
        constexpr std::array keys{"none", "cooling", "rivalry", "feud"};
        const auto index = static_cast<std::size_t>(level);
        return relation_text(index < keys.size() ? keys[index] : keys.front());
    }

    std::string relation_denial(const std::vector<RelationDenialView>& denials) const {
        const auto denial = std::ranges::find_if(
            denials, [](const auto& entry) { return !entry.label.empty() || !entry.key.empty(); });
        if (denial == denials.end()) {
            return relation_text("unavailable");
        }
        return denial->label.empty() ? text(denial->key) : denial->label;
    }

    const RelationRowView* find_relation(FamilyId target) const {
        if (!relations.active || !snapshot.character_id.valid() || snapshot.archived || !target.valid() ||
            target == snapshot.character_id) {
            return nullptr;
        }
        const auto row = std::ranges::find(relation_rows, target, &RelationRowView::target);
        return row == relation_rows.end() ? nullptr : &*row;
    }

    std::optional<RelationTooltipView> relation_tip(FamilyId target) const {
        if (!on_relation_tip || !find_relation(target)) {
            return std::nullopt;
        }
        auto tip = on_relation_tip(snapshot.character_id, target);
        if (!tip || tip->holder != snapshot.character_id || tip->row.target != target) {
            return std::nullopt;
        }
        return tip;
    }

    void reset_relation_scroll(const char* id) {
        if (auto* doc = find_document()) {
            if (auto* scroll = doc->GetElementById(id)) {
                scroll->ScrollTo({0.0f, 0.0f}, Rml::ScrollBehavior::Auto);
            }
        }
    }

    void refresh_relation_selection() {
        const auto* row = find_relation(relation_target);
        relations.has_rows = !relation_rows.empty();
        relations.selected = row != nullptr;
        relations.feud = row && row->effective_level == RelationLevel::Feud;
        relations.can_mediate = row && row->can_mediate && on_mediation;
        relations.can_gift = relations.active && !snapshot.archived && snapshot.character_id.valid() &&
                             gift.allowed && gift.recipient == snapshot.character_id && on_gift;
        relations.gift_denial = relations.can_gift ? std::string{} : relation_denial(gift.denials);
        relations.mediation_denial =
            row && !relations.can_mediate ? relation_denial(row->denials) : std::string{};
        relations.banner =
            row ? relation_text("pair",
                                {Arg("level", relation_level(row->effective_level)), Arg("name", row->name)})
                : relations.select;
        relations.summary.clear();
        relations.title.clear();
        relations.value.clear();
        relations.note.clear();
        relations.terms.clear();
        relations.lines.clear();

        if (row) {
            if (!row->sources.empty()) {
                relations.summary = row->sources.front().label;
            }
            if (!row->truce_until.label.empty()) {
                if (!relations.summary.empty()) {
                    relations.summary += '\n';
                }
                relations.summary += relation_text("truce_until", {Arg("date", row->truce_until.label)});
            }
            if (const auto tip = relation_tip(row->target); tip && !tip->explanation.label.empty()) {
                const auto& explanation = tip->explanation;
                relations.title = explanation.label;
                relations.value = explanation.value;
                relations.note = explanation.note;
                relations.lines = explanation.lines;
                for (const auto& term : explanation.terms) {
                    relations.terms.push_back({term.label, term.value});
                }
            } else {
                relations.title = row->name;
                relations.value = relation_points(*loc, row->opinion);
                relations.note = relation_level(row->level);
                for (const auto& source : row->sources) {
                    relations.terms.push_back({source.label, relation_points(*loc, source.value)});
                }
                if (row->other != core::Fixed32{}) {
                    relations.terms.push_back({relation_text("other"), relation_points(*loc, row->other)});
                }
            }
        }
        for (std::size_t i = 0; i < relation_cards.size(); ++i) {
            relation_cards[i].selected = relation_rows[i].target == relation_target;
        }
        handle.DirtyVariable("relations");
        handle.DirtyVariable("relation_cards");
    }

    void refresh_relations() {
        relations.tab = relation_text("tab");
        relations.heading = relation_text("heading");
        relations.member = relation_text("member");
        relations.outgoing = relation_text("outgoing");
        relations.incoming = relation_text("incoming");
        relations.conflict = relation_text("conflict");
        relations.causes = relation_text("causes");
        relations.empty = relation_text("empty");
        relations.select = relation_text("select");
        relations.gift = relation_text("gift");
        relations.mediate = relation_text("mediate");

        relation_cards.clear();
        for (const auto& row : relation_rows) {
            relation_cards.push_back({row.name,
                                      row.sources.empty() ? std::string{} : row.sources.front().label,
                                      relation_points(*loc, row.opinion),
                                      relation_points(*loc, row.reverse_opinion),
                                      relation_level(row.effective_level),
                                      "relation:" + std::to_string(row.target.value()),
                                      relation_tone(row.opinion),
                                      relation_tone(row.reverse_opinion),
                                      row.target == relation_target,
                                      row.effective_level == RelationLevel::Feud});
        }
        refresh_relation_selection();
    }

    void choose_relation(int index) {
        if (tab != "relations" || index < 0 || static_cast<std::size_t>(index) >= relation_rows.size()) {
            return;
        }
        const auto target = relation_rows[static_cast<std::size_t>(index)].target;
        if (target != relation_target && find_relation(target)) {
            relation_target = target;
            refresh_relation_selection();
            reset_relation_scroll("relation-detail");
        }
    }

    void relation_action(std::string_view action) {
        if (tab != "relations" || !relations.active) {
            return;
        }
        if (action == "mediate" && relations.can_mediate && find_relation(relation_target)) {
            on_mediation(snapshot.character_id, relation_target);
        } else if (action == "gift" && relations.can_gift) {
            on_gift(snapshot.character_id);
        }
    }

    bool begin_education() {
        const auto& study = snapshot.education;
        if (snapshot.archived || !snapshot.character_id.valid() || !study.available || !on_education ||
            submitted || editing)
            return false;
        focus = study.focus;
        tutor = 0;
        tutor_names = {text("ui.character.education.no_tutor")};
        for (const auto& entry : study.tutors) {
            if (entry.id == study.tutor)
                tutor = static_cast<int>(tutor_names.size());
            tutor_names.push_back(entry.name);
        }
        editing = true;
        update_course();
        handle.DirtyVariable("tutor_names");
        return true;
    }

    FamilyId chosen_tutor() const {
        return tutor == 0 ? FamilyId{} : snapshot.education.tutors[static_cast<std::size_t>(tutor - 1)].id;
    }

    void update_course(bool rejected = false) {
        const auto& study = snapshot.education;
        const bool changed = focus != study.focus;
        can_apply = editing && focus > 0 && (changed || chosen_tutor() != study.tutor);
        warning.clear();
        if (rejected)
            warning = text("ui.character.education.rejected");
        else if (editing && changed && study.level > 0)
            warning = text("ui.character.education.focus_reset");
        for (const char* key : {"editing", "course_focus", "course_tutor", "can_apply", "course_warning"})
            handle.DirtyVariable(key);
    }

    bool cancel_education() {
        if (!editing)
            return false;
        editing = false;
        update_course();
        return true;
    }

    void choose(std::string_view action, int index) {
        if (!editing || !on_education || !snapshot.education.available || snapshot.archived)
            return;
        if (action == "cancel") {
            cancel_education();
        } else if (action == "focus" && index > 0 && index <= static_cast<int>(kSkillCount)) {
            focus = index;
            update_course();
        } else if (action == "tutor" && index >= 0 && index < static_cast<int>(tutor_names.size())) {
            tutor = index;
            update_course();
        } else if (action == "apply" && can_apply) {
            if (!on_education(snapshot.character_id, static_cast<std::uint8_t>(focus), chosen_tutor())) {
                update_course(true);
                return;
            }
            cancel_education();
            submitted = true;
            refresh_snapshot_variables();
        }
    }

    void command(const std::string& id) {
        if (id == "tree") {
            cancel_education();
        } else if (snapshot.archived || editing) {
            return;
        } else if (id == "educate") {
            if (!can_educate || begin_education() || snapshot.education.available)
                return;
        } else if ((id != "marry" || !can_marry) && (id != "heir" || !can_heir)) {
            return;
        }
        if (on_command)
            on_command(id);
    }

    void refresh_snapshot_variables() {
        const CharacterSnapshot& s = snapshot;
        full_name = s.full_name();
        initials = monogram(s.given_name + " " + s.surname);
        house_letter = house_initial(s.surname);
        if (!s.portrait_file.empty()) {
            portrait = "image(" + art + "/" + s.portrait_file + " cover)";
        } else {
            switch (s.portrait) {
                case CharacterPortrait::YoungMan:
                    portrait = "image(" + art + "/portrait_ivan_golitsyn.jpg cover)";
                    break;
                case CharacterPortrait::YoungWoman:
                    portrait = "image(" + art + "/portrait_sofya_dolgorukova.jpg cover)";
                    break;
                case CharacterPortrait::OlderMan:
                    portrait = "image(" + art + "/portrait_head_of_dynasty.jpg cover)";
                    break;
                case CharacterPortrait::Monogram:
                    portrait.clear();
                    break;
            }
        }

        t.eyebrow = text(s.archived ? "ui.character.memorial"
                                    : (s.heir ? "ui.character.eyebrow.heir" : "ui.character.eyebrow.member"));
        t.born = text("ui.character.born");
        t.died = text("ui.character.died");
        t.cause = text("ui.character.death_cause");
        t.fertility = text("ui.character.condition.fertility");
        t.fertility_value = s.fertility_explanation.value;
        t.edu_title = text("ui.character.education.title");
        t.edu_focus = text("ui.character.education.focus");
        t.edu_tutor = text("ui.character.education.tutor");
        t.edu_apply = text("ui.character.education.apply");
        t.edu_cancel = text("ui.character.education.cancel");
        t.subtitle = text("ui.character.subtitle",
                          {Arg("role", key_text(s.role)),
                           Arg("age", text("ui.age.years", {Arg("n", s.age)})),
                           Arg("dynasty", s.dynasty_name),
                           Arg("faith", key_text(s.faith))});
        if (s.archived) {
            t.subtitle = s.age_explanation.value;
        }
        t.to_tree = text("ui.character.to_tree");
        t.tab_overview = text("ui.character.tab.overview");
        t.tab_family = text("ui.character.tab.family");
        t.h_skills = text("ui.character.heading.skills");
        t.h_scale = text("ui.character.heading.skills_scale", {Arg("max", kSkillMax)});
        t.h_traits = text("ui.character.heading.traits");
        t.h_condition = text("ui.character.heading.condition");
        t.h_position = text("ui.character.heading.position");
        t.h_actions =
            text(s.envoy_sent ? "ui.character.heading.negotiating" : "ui.character.heading.actions");
        t.h_family = text("ui.character.heading.family");
        t.h_opinion = text(s.female ? "ui.character.heading.opinion_f" : "ui.character.heading.opinion_m");
        t.h_court = text("ui.character.heading.court");
        t.role_title = s.archived ? s.dynasty_name : key_text(s.role_title);
        t.badge = key_text(s.badge);
        t.marital_label = text("ui.character.marital.label");
        t.marital = key_text(s.marital);
        t.lineage = key_text(s.lineage);
        t.standing = key_text(s.standing);
        t.standing_note = s.succession_rank > 0 && s.standing_note.empty()
                              ? text("ui.character.standing.rank", {Arg("rank", s.succession_rank)})
                              : key_text(s.standing_note);
        t.loyalty_label = text("ui.character.loyalty");
        t.loyalty = format_delta(*loc, s.loyalty);
        t.summary = s.summary;
        t.office_title = text("ui.character.office.title");
        t.office = s.office.empty() ? text("ui.character.office.none") : s.office;
        t.claims_title = text("ui.character.claims.title");
        t.claims = s.claims.empty() ? text("ui.character.claims.none") : s.claims;
        t.claims_tip = s.claims_explanation.label.empty() ? "" : "character.claims";
        t.cmd_marry = text(s.envoy_incoming ? "ui.marriage_inbox.received"
                           : s.envoy_sent   ? "ui.character.cmd.envoy_sent"
                                            : "ui.character.cmd.marry");
        t.cmd_tree = text("ui.character.cmd.tree");
        t.cmd_educate = text("ui.character.cmd.educate");
        t.cmd_heir = text("ui.character.cmd.heir");
        t.educate_note = s.education_done ? text("ui.character.cmd.educate_done") : s.education.summary;
        if (!s.education.unavailable.empty())
            t.educate_note = s.education.unavailable;
        if (submitted)
            t.educate_note = text("ui.character.education.submitted");
        t.succession_note = key_text(s.succession_note);
        t.court_title = text("ui.character.court.empty.title");
        t.court_text = text("ui.character.court.empty.text");
        t.court_note = text("ui.character.court.empty.note");
        has_badge = !s.archived && !s.badge.empty();
        has_standing = !s.standing.empty();
        has_summary = !s.summary.empty();
        has_lineage = !s.archived && !s.lineage.empty();
        has_marital = !s.archived && !s.marital.empty();
        can_educate = !s.archived && !s.education_done && !submitted &&
                      (!s.education.available || static_cast<bool>(on_education));
        can_heir = !s.archived && s.can_designate_heir;
        envoy_sent = s.envoy_sent;
        can_marry = s.can_search_marriage && !envoy_sent;
        has_patrons = !s.patrons.empty();

        std::size_t best = 0;
        for (std::size_t i = 1; i < kSkillCount; ++i) {
            best = s.skills[i] > s.skills[best] ? i : best;
        }
        skills.clear();
        for (std::size_t i = 0; i < kSkillCount; ++i) {
            SkillCard card;
            card.name = text(kSkillKeys[i]);
            card.value = s.skills[i];
            card.of = text("ui.character.of", {Arg("max", kSkillMax)});
            card.width = percent(s.skills[i], kSkillMax);
            card.tip = "skill:" + std::to_string(i);
            card.strong = i == best;
            card.icon = icons_rel + "/" + kSkillIcons[i] + (card.strong ? "@green.svg" : "@muted.svg");
            card.left = dp(370.0 + 192.0 * static_cast<double>(i));
            skills.push_back(std::move(card));
        }

        conditions.clear();
        const auto condition = [&](const char* label,
                                   int value,
                                   const std::string& word,
                                   const char* icon,
                                   double left,
                                   bool known) {
            ConditionCard c;
            c.label = text(label);
            c.tip = label;
            c.value = known ? std::to_string(value) : text("ui.character.condition.unknown");
            c.of = known ? text("ui.character.of", {Arg("max", 100)}) : std::string{};
            c.word = word;
            c.width = known ? percent(value, 100) : std::string("0%");
            c.icon = icons_rel + "/" + icon + "@green.svg";
            c.left = dp(left);
            conditions.push_back(std::move(c));
        };
        condition("ui.character.condition.health",
                  s.health_value,
                  key_text(s.health),
                  "people",
                  370.0,
                  !s.health.empty());
        condition("ui.character.condition.stress",
                  s.stress,
                  key_text(s.stress_label),
                  "quill",
                  690.0,
                  !s.stress_label.empty());
        condition("ui.character.condition.piety",
                  s.piety,
                  key_text(s.piety_label),
                  "church",
                  1010.0,
                  !s.piety_label.empty());

        traits.assign(s.traits.begin(), s.traits.end());
        patrons.assign(s.patrons.begin(), s.patrons.end());

        relatives.clear();
        relatives.reserve(s.family.size());
        for (const RelativeCard& r : s.family) {
            RelativeView v;
            v.name = r.name;
            v.kin = r.kinship;
            if (!s.archived && !r.opinion_key.empty()) {
                v.badge =
                    text("ui.character.opinion.badge",
                         {Arg("value", format_delta(*loc, r.opinion)), Arg("word", text(r.opinion_key))});
            }
            v.initials = monogram(r.name);
            relatives.push_back(std::move(v));
        }

        for (const char* name :
             {"t",           "full_name",   "initials",    "house_letter", "portrait_art", "skills",
              "conditions",  "traits",      "relatives",   "patrons",      "has_badge",    "has_standing",
              "has_summary", "has_lineage", "has_marital", "can_educate",  "can_heir",     "can_marry",
              "envoy_sent",  "archived",    "born_on",     "died_on",      "death_cause",  "has_patrons"}) {
            handle.DirtyVariable(name);
        }
    }
};

CharacterWindow::CharacterWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

CharacterWindow::~CharacterWindow() {
    if (impl_ != nullptr && impl_->ui != nullptr) {
        Rml::Context* ctx = impl_->ui->context();
        if (Rml::ElementDocument* doc = impl_->find_document()) {
            doc->Close();
        }
        ctx->Update();  // lets the context actually drop the closed document before the model goes
        ctx->RemoveDataModel(kModelName);
    }
}

core::Result<std::unique_ptr<CharacterWindow>> CharacterWindow::create(engine::UiContext& ui,
                                                                       const std::filesystem::path& document,
                                                                       const std::filesystem::path& icons,
                                                                       const loc::Localizer& loc) {
    using R = core::Result<std::unique_ptr<CharacterWindow>>;
    auto impl = std::make_unique<Impl>();
    impl->ui = &ui;
    impl->loc = &loc;
    impl->icons_rel = detail::relative_dir(icons, document);
    impl->art = detail::relative_dir(icons.parent_path() / "art", document);
    impl->decor = detail::relative_dir(icons.parent_path() / "decor", document);
    impl->crown_icon = impl->icons_rel + "/crown@muted.svg";

    Rml::DataModelConstructor ctor = ui.context()->CreateDataModel(kModelName);
    if (!ctor) {
        return R::err(core::Error{90, "cannot create the character data model"});
    }
    if (auto texts = ctor.RegisterStruct<CharacterTexts>()) {
#define PAT_CHAR_TEXT(name) texts.RegisterMember(#name, &CharacterTexts::name)
        PAT_CHAR_TEXT(eyebrow);
        PAT_CHAR_TEXT(subtitle);
        PAT_CHAR_TEXT(to_tree);
        PAT_CHAR_TEXT(tab_overview);
        PAT_CHAR_TEXT(tab_family);
        PAT_CHAR_TEXT(h_skills);
        PAT_CHAR_TEXT(h_scale);
        PAT_CHAR_TEXT(h_traits);
        PAT_CHAR_TEXT(h_condition);
        PAT_CHAR_TEXT(h_position);
        PAT_CHAR_TEXT(h_actions);
        PAT_CHAR_TEXT(h_family);
        PAT_CHAR_TEXT(h_opinion);
        PAT_CHAR_TEXT(h_court);
        PAT_CHAR_TEXT(role_title);
        PAT_CHAR_TEXT(badge);
        PAT_CHAR_TEXT(marital_label);
        PAT_CHAR_TEXT(marital);
        PAT_CHAR_TEXT(lineage);
        PAT_CHAR_TEXT(standing);
        PAT_CHAR_TEXT(standing_note);
        PAT_CHAR_TEXT(loyalty_label);
        PAT_CHAR_TEXT(loyalty);
        PAT_CHAR_TEXT(summary);
        PAT_CHAR_TEXT(office_title);
        PAT_CHAR_TEXT(office);
        PAT_CHAR_TEXT(claims_title);
        PAT_CHAR_TEXT(claims);
        PAT_CHAR_TEXT(claims_tip);
        PAT_CHAR_TEXT(cmd_marry);
        PAT_CHAR_TEXT(cmd_tree);
        PAT_CHAR_TEXT(cmd_educate);
        PAT_CHAR_TEXT(cmd_heir);
        PAT_CHAR_TEXT(educate_note);
        PAT_CHAR_TEXT(succession_note);
        PAT_CHAR_TEXT(court_title);
        PAT_CHAR_TEXT(court_text);
        PAT_CHAR_TEXT(court_note);
        PAT_CHAR_TEXT(born);
        PAT_CHAR_TEXT(died);
        PAT_CHAR_TEXT(cause);
        PAT_CHAR_TEXT(fertility);
        PAT_CHAR_TEXT(fertility_value);
        PAT_CHAR_TEXT(edu_title);
        PAT_CHAR_TEXT(edu_focus);
        PAT_CHAR_TEXT(edu_tutor);
        PAT_CHAR_TEXT(edu_apply);
        PAT_CHAR_TEXT(edu_cancel);
#undef PAT_CHAR_TEXT
    }
    if (auto skill = ctor.RegisterStruct<SkillCard>()) {
        skill.RegisterMember("name", &SkillCard::name);
        skill.RegisterMember("value", &SkillCard::value);
        skill.RegisterMember("of", &SkillCard::of);
        skill.RegisterMember("width", &SkillCard::width);
        skill.RegisterMember("tip", &SkillCard::tip);
        skill.RegisterMember("icon", &SkillCard::icon);
        skill.RegisterMember("left", &SkillCard::left);
        skill.RegisterMember("strong", &SkillCard::strong);
    }
    ctor.RegisterArray<std::vector<SkillCard>>();
    if (auto cond = ctor.RegisterStruct<ConditionCard>()) {
        cond.RegisterMember("label", &ConditionCard::label);
        cond.RegisterMember("value", &ConditionCard::value);
        cond.RegisterMember("of", &ConditionCard::of);
        cond.RegisterMember("word", &ConditionCard::word);
        cond.RegisterMember("tip", &ConditionCard::tip);
        cond.RegisterMember("width", &ConditionCard::width);
        cond.RegisterMember("icon", &ConditionCard::icon);
        cond.RegisterMember("left", &ConditionCard::left);
    }
    ctor.RegisterArray<std::vector<ConditionCard>>();
    if (auto rel = ctor.RegisterStruct<RelativeView>()) {
        rel.RegisterMember("name", &RelativeView::name);
        rel.RegisterMember("kin", &RelativeView::kin);
        rel.RegisterMember("badge", &RelativeView::badge);
        rel.RegisterMember("initials", &RelativeView::initials);
    }
    ctor.RegisterArray<std::vector<RelativeView>>();
    ctor.RegisterArray<std::vector<Rml::String>>();

    if (auto row = ctor.RegisterStruct<RelationCard>()) {
        row.RegisterMember("name", &RelationCard::name);
        row.RegisterMember("cause", &RelationCard::cause);
        row.RegisterMember("opinion", &RelationCard::opinion);
        row.RegisterMember("reverse", &RelationCard::reverse);
        row.RegisterMember("level", &RelationCard::level);
        row.RegisterMember("tip", &RelationCard::tip);
        row.RegisterMember("tone", &RelationCard::tone);
        row.RegisterMember("reverse_tone", &RelationCard::reverse_tone);
        row.RegisterMember("selected", &RelationCard::selected);
        row.RegisterMember("feud", &RelationCard::feud);
    }
    if (auto term = ctor.RegisterStruct<RelationTerm>()) {
        term.RegisterMember("label", &RelationTerm::label);
        term.RegisterMember("value", &RelationTerm::value);
    }
    ctor.RegisterArray<std::vector<RelationCard>>();
    ctor.RegisterArray<std::vector<RelationTerm>>();
    if (auto view = ctor.RegisterStruct<RelationPanel>()) {
#define PAT_RELATION_VIEW(name) view.RegisterMember(#name, &RelationPanel::name)
        PAT_RELATION_VIEW(tab);
        PAT_RELATION_VIEW(heading);
        PAT_RELATION_VIEW(member);
        PAT_RELATION_VIEW(outgoing);
        PAT_RELATION_VIEW(incoming);
        PAT_RELATION_VIEW(conflict);
        PAT_RELATION_VIEW(causes);
        PAT_RELATION_VIEW(empty);
        PAT_RELATION_VIEW(gift);
        PAT_RELATION_VIEW(mediate);
        PAT_RELATION_VIEW(banner);
        PAT_RELATION_VIEW(summary);
        PAT_RELATION_VIEW(title);
        PAT_RELATION_VIEW(value);
        PAT_RELATION_VIEW(note);
        PAT_RELATION_VIEW(gift_denial);
        PAT_RELATION_VIEW(mediation_denial);
        PAT_RELATION_VIEW(terms);
        PAT_RELATION_VIEW(lines);
        PAT_RELATION_VIEW(active);
        PAT_RELATION_VIEW(has_rows);
        PAT_RELATION_VIEW(feud);
        PAT_RELATION_VIEW(selected);
        PAT_RELATION_VIEW(can_gift);
        PAT_RELATION_VIEW(can_mediate);
#undef PAT_RELATION_VIEW
    }

    Impl* m = impl.get();
    ctor.Bind("relations", &m->relations);
    ctor.Bind("relation_cards", &m->relation_cards);
    ctor.Bind("t", &m->t);
    ctor.Bind("full_name", &m->full_name);
    ctor.Bind("initials", &m->initials);
    ctor.Bind("tab", &m->tab);
    ctor.Bind("house_letter", &m->house_letter);
    ctor.Bind("portrait_art", &m->portrait);
    ctor.Bind("art", &m->art);
    ctor.Bind("decor", &m->decor);
    ctor.Bind("crown_icon", &m->crown_icon);
    ctor.Bind("skills", &m->skills);
    ctor.Bind("conditions", &m->conditions);
    ctor.Bind("traits", &m->traits);
    ctor.Bind("relatives", &m->relatives);
    ctor.Bind("patrons", &m->patrons);
    ctor.Bind("has_badge", &m->has_badge);
    ctor.Bind("has_standing", &m->has_standing);
    ctor.Bind("has_summary", &m->has_summary);
    ctor.Bind("has_lineage", &m->has_lineage);
    ctor.Bind("has_marital", &m->has_marital);
    ctor.Bind("can_educate", &m->can_educate);
    ctor.Bind("can_heir", &m->can_heir);
    ctor.Bind("can_marry", &m->can_marry);
    ctor.Bind("envoy_sent", &m->envoy_sent);
    ctor.Bind("has_patrons", &m->has_patrons);
    ctor.Bind("archived", &m->snapshot.archived);
    ctor.Bind("born_on", &m->snapshot.born_on);
    ctor.Bind("died_on", &m->snapshot.died_on);
    ctor.Bind("death_cause", &m->snapshot.death_cause);
    ctor.Bind("editing", &m->editing);
    ctor.Bind("course_focus", &m->focus);
    ctor.Bind("course_tutor", &m->tutor);
    ctor.Bind("tutor_names", &m->tutor_names);
    ctor.Bind("course_warning", &m->warning);
    ctor.Bind("can_apply", &m->can_apply);
    m->handle = ctor.GetModelHandle();

    ctor.BindEventCallback("set_tab", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->set_tab(args[0].Get<Rml::String>());
        }
    });
    ctor.BindEventCallback("command", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty())
            m->command(args[0].Get<Rml::String>());
    });
    ctor.BindEventCallback("choose", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty())
            m->choose(args.front().Get<Rml::String>(), args.size() > 1 ? args[1].Get<int>() : -1);
    });

    ctor.BindEventCallback("relation_select",
                           [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                               if (!args.empty()) {
                                   m->choose_relation(args.front().Get<int>());
                               }
                           });
    ctor.BindEventCallback("relation_action",
                           [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                               if (!args.empty()) {
                                   m->relation_action(args.front().Get<Rml::String>());
                               }
                           });

    Rml::ElementDocument* loaded = ui.load_document(document);
    if (loaded == nullptr) {
        ui.context()->RemoveDataModel(kModelName);
        m->ui = nullptr;
        return R::err(core::Error{91, "cannot load the character document " + document.generic_string()});
    }
    m->source_url = loaded->GetSourceURL();
    auto window = std::unique_ptr<CharacterWindow>(new CharacterWindow(std::move(impl)));
    window->relocalize();
    return R::ok(std::move(window));
}

void CharacterWindow::set_snapshot(const CharacterSnapshot& snapshot) {
    const CharacterSnapshot& previous = impl_->snapshot;
    const bool same_character =
        previous.character_id == snapshot.character_id &&
        (snapshot.character_id.valid() ||
         (previous.given_name == snapshot.given_name && previous.patronymic == snapshot.patronymic &&
          previous.surname == snapshot.surname));
    if (impl_->tab == "family" && !same_character) {
        impl_->reset_family_scroll();
    }
    if (!same_character || previous.education != snapshot.education || snapshot.archived ||
        snapshot.education_done) {
        impl_->cancel_education();
        impl_->submitted = false;
    }
    impl_->snapshot = snapshot;
    if (!same_character || snapshot.archived) {
        impl_->relation_rows.clear();
        impl_->relation_target = {};
        impl_->gift = {};
        impl_->hover_relation_tip.reset();
        impl_->reset_relation_scroll("relation-rows");
        impl_->reset_relation_scroll("relation-detail");
        if (impl_->relations.active) {
            impl_->refresh_relations();
        }
    }
    // The character boards use the wide panel only for the top-level skill breakdown.
    for (auto& skill : impl_->snapshot.skill_explanations) {
        skill.wide = true;
    }
    impl_->refresh_snapshot_variables();
}

void CharacterWindow::relocalize() {
    impl_->refresh_snapshot_variables();
    if (impl_->relations.active) {
        impl_->refresh_relations();
    }
}

const CharacterSnapshot& CharacterWindow::snapshot() const {
    return impl_->snapshot;
}

const Explanation* CharacterWindow::explanation(std::string_view key) const {
    const auto& s = impl_->snapshot;
    const auto present = [](const Explanation& tip) { return tip.label.empty() ? nullptr : &tip; };
    if (key == "character.age")
        return present(s.age_explanation);
    if (s.archived)
        return nullptr;
    if (key == "character.education")
        return present(s.education.explanation);
    if (key == "character.succession")
        return present(s.succession_explanation);
    if (key == "character.claims")
        return present(s.claims_explanation);
    if (key == "character.loyalty")
        return present(s.loyalty_explanation);
    if (key == "ui.character.condition.health")
        return present(s.health_explanation);
    if (key == "ui.character.condition.stress")
        return present(s.stress_explanation);
    if (key == "ui.character.condition.piety")
        return present(s.piety_explanation);
    if (key == "ui.character.condition.fertility")
        return present(s.fertility_explanation);
    const auto delim = key.find(':');
    if (delim == std::string_view::npos)
        return nullptr;
    const auto list = key.substr(0, delim);
    const auto digits = key.substr(delim + 1);
    std::size_t index = 0;
    const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
    if (ec != std::errc{} || end != digits.data() + digits.size())
        return nullptr;
    if (list == "relation" && impl_->tab == "relations" && index < FamilyId::kInvalid) {
        impl_->hover_relation_tip = impl_->relation_tip(FamilyId(static_cast<FamilyId::value_type>(index)));
        if (!impl_->hover_relation_tip) {
            return nullptr;
        }
        impl_->hover_relation_tip->explanation.wide = true;
        return present(impl_->hover_relation_tip->explanation);
    }
    if (list == "skill" && index < s.skill_explanations.size())
        return &s.skill_explanations[index];
    if (list == "trait" && index < s.trait_explanations.size())
        return present(s.trait_explanations[index]);
    if (list == "opinion" && index < s.family.size())
        return present(s.family[index].opinion_explanation);
    return nullptr;
}

void CharacterWindow::set_tab(std::string_view tab) {
    impl_->set_tab(tab);
}

std::string_view CharacterWindow::tab() const {
    return impl_->tab;
}

void CharacterWindow::set_command_handler(std::function<void(const std::string&)> handler) {
    impl_->on_command = std::move(handler);
}

void CharacterWindow::set_relations(std::vector<RelationRowView> rows, GiftPreview gift) {
    std::erase_if(rows, [holder = impl_->snapshot.character_id](const auto& row) {
        return !row.target.valid() || row.target == holder;
    });
    impl_->relations.active = true;
    impl_->relation_rows = std::move(rows);
    impl_->gift = std::move(gift);
    impl_->hover_relation_tip.reset();
    if (!impl_->find_relation(impl_->relation_target)) {
        impl_->relation_target = {};
        impl_->reset_relation_scroll("relation-detail");
    }
    impl_->refresh_relations();
}

void CharacterWindow::clear_relations() {
    if (!impl_->relations.active) {
        return;
    }
    if (impl_->tab == "relations") {
        impl_->set_tab("overview");
    }
    impl_->reset_relation_scroll("relation-rows");
    impl_->reset_relation_scroll("relation-detail");
    impl_->relations.active = false;
    impl_->relation_rows.clear();
    impl_->relation_cards.clear();
    impl_->relation_target = {};
    impl_->gift = {};
    impl_->hover_relation_tip.reset();
    impl_->refresh_relation_selection();
}

void CharacterWindow::set_mediation_handler(std::function<void(FamilyId, FamilyId)> handler) {
    impl_->on_mediation = std::move(handler);
    if (impl_->relations.active) {
        impl_->refresh_relation_selection();
    }
}

void CharacterWindow::set_gift_handler(std::function<void(FamilyId)> handler) {
    impl_->on_gift = std::move(handler);
    if (impl_->relations.active) {
        impl_->refresh_relation_selection();
    }
}

void CharacterWindow::set_relation_tip_handler(
    std::function<std::optional<RelationTooltipView>(FamilyId, FamilyId)> handler) {
    impl_->on_relation_tip = std::move(handler);
    impl_->hover_relation_tip.reset();
    if (impl_->relations.active) {
        impl_->refresh_relation_selection();
    }
}

void CharacterWindow::set_education_handler(EducationHandler handler) {
    impl_->cancel_education();
    impl_->on_education = std::move(handler);
    impl_->refresh_snapshot_variables();
}

bool CharacterWindow::cancel_education() {
    return impl_->cancel_education();
}

Rml::ElementDocument* CharacterWindow::document() const {
    return impl_->find_document();
}

void CharacterWindow::show(bool visible) {
    Rml::ElementDocument* doc = impl_->find_document();
    if (doc == nullptr) {
        return;
    }
    if (visible) {
        doc->Show();
    } else {
        impl_->cancel_education();
        doc->Hide();
    }
}

}  // namespace pat::ui
