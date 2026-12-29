#include "pat/sim/command_log.hpp"

#include "pat/core/assert.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/sim/ai/commands.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>

#include "army/battle_io.hpp"
#include "court_contender_io.hpp"

namespace pat::sim {

namespace {

constexpr std::array<std::uint8_t, 4> kMagic = {'P', 'C', 'L', '1'};

core::Error format_error(const char* message) {
    return core::Error{1, message};
}

std::uint64_t checksum(std::span<const std::uint8_t> bytes) {
    core::HashStream h;
    h.bytes(bytes);
    return h.value();
}

// The layout of CreatePerson, shared with the newborn of Birth.
void write_init(core::ByteWriter& out, const CharacterInit& i) {
    out.u32(i.dynasty.value());
    out.i32(i.birth_date.days());
    out.u8(static_cast<std::uint8_t>(i.sex));
    out.i32(i.health.raw());
    out.u32(i.father.value());
    out.u32(i.mother.value());
    out.u32(i.name.value());
    out.u32(i.branch.value());
    out.u16(i.portrait);
    out.u8(static_cast<std::uint8_t>(i.legitimacy));
    for (const core::Fixed32 skill : i.skills) {
        out.i32(skill.raw());
    }
    for (const core::Fixed32 v :
         {i.fertility, i.stress, i.piety, i.ambition, i.loyalty_head, i.loyalty_emperor}) {
        out.i32(v.raw());
    }
    for (const std::uint16_t trait : i.traits) {
        out.u16(trait);
    }
    out.u8(i.education.focus);
    out.u32(i.education.tutor.value());
    out.u8(i.education.level);
    out.i32(i.planned_death.days());
}

// An overlong field cannot be faithfully represented in PCL1. Keep the same invalid
// sentinel in memory and on disk so a rejected entry cannot become a valid command.
std::string_view bounded_founder_text(std::string_view text, std::size_t limit) {
    return text.size() > limit ? std::string_view("\0", 1) : text;
}

template <std::size_t MaxBytes>
void write_founder_text(core::ByteWriter& out, std::string_view text) {
    static_assert(MaxBytes <= UINT8_MAX);
    text = bounded_founder_text(text, MaxBytes);
    out.u8(static_cast<std::uint8_t>(text.size()));
    out.bytes(std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

bool read_founder_text(core::ByteReader& in, std::string& text, std::size_t max_bytes) {
    const auto size = in.u8();
    if (size > max_bytes) {
        return false;
    }
    const auto bytes = in.bytes(size);
    if (!in.ok()) {
        return false;
    }
    text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

struct Writer {
    core::ByteWriter& out;

    void operator()(const cmd::FoundDynasty& c) const {
        write_founder_text<game::kMaxSurnameBytes>(out, c.custom.surname);
        write_founder_text<game::kMaxHouseGenitiveBytes>(out, c.custom.house_genitive);
        write_founder_text<game::kMaxMottoBytes>(out, c.custom.motto);
        out.u16(c.founder_name);
        out.u16(c.father_name);
        out.u8(c.custom.look);
        out.u8(c.faith);
        out.u8(c.custom.coat);
        out.u32(c.province.value());
        out.u8(c.family);
    }
    void operator()(const cmd::SetPlayerDynasty& c) const { out.u32(c.dynasty.value()); }
    void operator()(const cmd::SetGoal& c) const {
        out.u8(static_cast<std::uint8_t>(c.slot));
        out.u8(static_cast<std::uint8_t>(c.goal));
    }
    void operator()(const cmd::ChangeGoal& c) const {
        out.u8(static_cast<std::uint8_t>(c.slot));
        out.u8(static_cast<std::uint8_t>(c.goal));
    }
    void operator()(const cmd::EndGame& c) const {
        out.u8(static_cast<std::uint8_t>(c.status));
        out.u8(static_cast<std::uint8_t>(c.reason));
    }
    void operator()(const cmd::ResolveGoal& c) const {
        out.u8(static_cast<std::uint8_t>(c.slot));
        out.u8(static_cast<std::uint8_t>(c.state));
    }
    void operator()(const cmd::RecordKeyDecision& c) const {
        out.u16(c.tag);
        out.u32(c.arg);
        out.u32(c.event);
        out.u8(c.option);
        out.u8(c.weight);
    }
    void operator()(const ai::FrameworkCommand auto& c) const { ai::write_command(out, c); }
    void operator()(const cmd::RaiseArmy& c) const {
        out.u8(static_cast<std::uint8_t>(c.owner_kind));
        out.u32(c.dynasty.value());
        out.u32(c.province.value());
        out.u8(static_cast<std::uint8_t>(c.tag));
        for (auto count : c.comp)
            out.u32(count);
        out.u32(c.commander.value());
        out.u8(c.flags);
    }
    void operator()(const cmd::DisbandArmy& c) const {
        out.u32(c.army);
        out.u8(static_cast<std::uint8_t>(c.reason));
    }
    void operator()(const cmd::MergeArmies& c) const {
        out.u32(c.into);
        out.u32(c.from);
    }
    void operator()(const cmd::SplitArmy& c) const {
        out.u32(c.army);
        for (auto count : c.comp)
            out.u32(count);
        out.u32(c.commander.value());
    }
    void operator()(const cmd::AssignCommander& c) const {
        out.u32(c.army);
        out.u32(c.character.value());
    }
    void operator()(const cmd::OrderMove& c) const {
        out.u32(c.army);
        out.u32(c.target.value());
        out.u8(c.append);
    }
    void operator()(const cmd::OrderSiege& c) const {
        out.u32(c.army);
        out.u32(c.province.value());
        out.u8(c.mode);
    }
    void operator()(const cmd::AssignToFront& c) const {
        out.u32(c.army);
        out.u8(c.front);
    }
    void operator()(const cmd::RecallFromFront& c) const {
        out.u32(c.army);
        out.u8(static_cast<std::uint8_t>(c.reason));
    }
    void operator()(const cmd::SetFrontState& c) const {
        out.u8(c.front);
        out.u8(static_cast<std::uint8_t>(c.kind));
        out.u8(static_cast<std::uint8_t>(c.state));
        out.u16(static_cast<std::uint16_t>(c.reason));
        out.i32(c.pressure);
        out.i32(c.enemy);
        out.i32(c.fatigue);
        out.u32(c.losses);
        out.u8(static_cast<std::uint8_t>(c.crossed));
    }
    void operator()(const cmd::SpawnInsurgents& c) const {
        out.u32(c.province.value());
        out.u32(c.incident_seq);
        for (auto count : c.comp)
            out.u32(count);
        out.u8(c.quality);
        out.u8(c.capture_fortress);
    }
    void operator()(const cmd::SetFortress& c) const {
        out.u32(c.province.value());
        out.u8(c.level);
        out.u8(static_cast<std::uint8_t>(c.holder));
        out.u32(c.garrison);
        out.u16(c.stores_days);
        out.u16(c.wall_pm);
        out.u8(c.mask);
    }
    void operator()(const cmd::AdvanceSiege& c) const {
        out.u32(c.siege);
        out.u32(c.province.value());
        out.u8(static_cast<std::uint8_t>(c.step));
        out.u16(c.progress_pm);
        out.u16(c.wall_pm);
        out.u16(c.stores_days);
        out.u8(static_cast<std::uint8_t>(c.stage));
        out.u32(c.garrison_loss);
        out.u8(static_cast<std::uint8_t>(c.end_kind));
        if (c.losses.size() > army::kMaxArmies) {
            out.u16(static_cast<std::uint16_t>(army::kMaxArmies + 1));
            return;
        }
        out.u16(static_cast<std::uint16_t>(c.losses.size()));
        for (const auto& entry : c.losses) {
            out.u32(entry.army);
            for (auto count : entry.loss)
                out.u32(count);
        }
    }
    void operator()(const cmd::StepArmy& c) const {
        out.u32(c.army);
        out.u8(static_cast<std::uint8_t>(c.kind));
        out.u32(c.to.value());
        out.i32(c.arrive_on.days());
        out.i32(c.supply_x100);
    }
    void operator()(const cmd::ResolveBattle& c) const {
        out.u8(c.report ? 1 : 0);
        if (c.report) {
            detail::write_battle_report(out, *c.report);
        }
    }
    void operator()(const cmd::ApplyArmyAttrition& c) const {
        out.u32(c.province.value());
        out.u8(static_cast<std::uint8_t>(c.reason));
        if (c.entries.size() > cmd::kMaxAttritionEntries) {
            out.u8(static_cast<std::uint8_t>(cmd::kMaxAttritionEntries + 1));
            return;
        }
        out.u8(static_cast<std::uint8_t>(c.entries.size()));
        for (const auto& entry : c.entries) {
            out.u32(entry.army);
            for (auto count : entry.loss)
                out.u32(count);
            out.i32(entry.morale_delta);
            out.i32(entry.supply_x100);
            out.u8(entry.flags_set);
            out.u8(entry.flags_clear);
            out.u8(entry.arrears);
        }
    }
    void operator()(const cmd::SetProvinceOwner& c) const {
        out.u32(c.province.value());
        out.u32(c.new_owner.value());
    }
    void operator()(const cmd::CreateCharacter& c) const {
        out.u32(c.dynasty.value());
        out.i32(c.birth_date.days());
        out.u8(static_cast<std::uint8_t>(c.sex));
        out.u32(c.father.value());
        out.u32(c.mother.value());
    }
    void operator()(const cmd::KillCharacter& c) const { out.u32(c.character.value()); }
    void operator()(const cmd::SetDynastyHead& c) const {
        out.u32(c.dynasty.value());
        out.u32(c.head.value());
    }
    void operator()(const cmd::AdjustHonor& c) const {
        out.u32(c.dynasty.value());
        out.i32(c.delta);
    }
    void operator()(const cmd::GrantTrait& c) const {
        out.u32(c.character.value());
        out.u16(c.trait);
    }
    void operator()(const cmd::RevokeTrait& c) const {
        out.u32(c.character.value());
        out.u16(c.trait);
    }
    void operator()(const cmd::CreatePerson& c) const { write_init(out, c.init); }
    void operator()(const cmd::Conceive& c) const {
        out.u32(c.mother.value());
        out.u32(c.father.value());
        out.i32(c.conceived.days());
        out.i32(c.due.days());
        out.u8(static_cast<std::uint8_t>(c.end));
        out.u8(static_cast<std::uint8_t>(c.legitimacy));
    }
    void operator()(const cmd::Birth& c) const {
        out.u32(c.mother.value());
        out.u8(static_cast<std::uint8_t>(c.outcome));
        write_init(out, c.newborn);
    }
    void operator()(const cmd::SetEducation& c) const {
        out.u32(c.child.value());
        out.u8(c.focus);
        out.u32(c.tutor.value());
    }
    void operator()(const cmd::ComeOfAge& c) const {
        out.u32(c.character.value());
        out.u16(c.trait);
        out.i32(c.bonus.raw());
    }
    void operator()(const cmd::Die& c) const {
        out.u32(c.character.value());
        out.u8(static_cast<std::uint8_t>(c.cause));
    }
    void operator()(const cmd::Marry& c) const {
        out.u32(c.a.value());
        out.u32(c.b.value());
    }
    void operator()(const cmd::EndMarriage& c) const {
        out.u32(c.a.value());
        out.u8(static_cast<std::uint8_t>(c.reason));
    }
    void operator()(const cmd::SendMarriageEnvoy& c) const {
        out.u32(c.groom.value());
        out.u32(c.bride.value());
        out.u8(c.dispensation);
    }
    void operator()(const cmd::WithdrawMarriageEnvoy& c) const { out.u32(c.negotiation); }
    void operator()(const cmd::RespondMarriage& c) const {
        out.u32(c.negotiation);
        out.u8(static_cast<std::uint8_t>(c.result));
        out.u16(c.reason);
        out.i32(c.score);
        out.i32(c.threshold);
        for (const auto term : c.terms) {
            out.i32(term);
        }
    }
    void operator()(const cmd::Betroth& c) const {
        out.u32(c.groom.value());
        out.u32(c.bride.value());
        out.i64(c.dowry_kop);
        out.u32(c.dowry_source.value());
        out.u8(c.dispensation ? 1 : 0);
    }
    void operator()(const cmd::BreakBetrothal& c) const {
        out.u32(c.betrothal);
        out.u8(static_cast<std::uint8_t>(c.reason));
    }
    void operator()(const cmd::Wed& c) const { out.u32(c.betrothal); }
    void operator()(const cmd::SetHeir& c) const {
        out.u32(c.heir.value());
        out.u32(c.guardian.value());
    }
    void operator()(const cmd::ChangeSuccessionLaw& c) const {
        out.u8(static_cast<std::uint8_t>(c.law));
        out.u32(c.heir.value());
    }
    void operator()(const cmd::Succeed& c) const {
        out.u32(c.dynasty.value());
        out.u32(c.successor.value());
        out.u8(static_cast<std::uint8_t>(c.reason));
    }
    void operator()(const cmd::ResolveSuccessionDispute& c) const {
        out.u32(c.dynasty.value());
        out.u32(c.winner.value());
        out.u8(c.intervention);
    }
    void operator()(const cmd::AssignRegent& c) const {
        out.u32(c.dynasty.value());
        out.u32(c.ward.value());
        out.u32(c.regent.value());
        out.u8(static_cast<std::uint8_t>(c.kind));
        out.u32(c.excluded.value());
    }
    void operator()(const cmd::DismissRegent& c) const {
        out.u32(c.dynasty.value());
        out.u8(static_cast<std::uint8_t>(c.reason));
        out.u32(c.ward.value());
    }
    void operator()(const cmd::RegencyCheck& c) const {
        out.u32(c.dynasty.value());
        out.u16(c.risk_permille);
        out.u8(c.usurp);
        out.u32(c.regent.value());
        out.u32(c.ward.value());
        out.u8(c.foreign);
        out.u8(c.checks_done);
    }
    void operator()(const cmd::OpenSuccessionDispute& c) const {
        out.u32(c.dynasty.value());
        out.u32(c.predecessor.value());
        out.u8(static_cast<std::uint8_t>(c.reason));
        out.u8(static_cast<std::uint8_t>(c.claimants.size()));
        for (const auto& claimant : c.claimants) {
            out.u32(claimant.character.value());
            out.i32(claimant.score);
        }
    }
    void operator()(const cmd::Disown& c) const { out.u32(c.character.value()); }
    void operator()(const cmd::GrantLand& c) const {
        out.u32(c.province.value());
        out.u32(c.holder.value());
    }
    void operator()(const cmd::PartitionEstate& c) const {
        out.u32(c.dynasty.value());
        out.u32(c.predecessor.value());
        out.u32(static_cast<std::uint32_t>(c.assignments.size()));
        for (const auto& assignment : c.assignments) {
            (*this)(assignment);
        }
    }
    void operator()(const cmd::Tonsure& c) const { out.u32(c.character.value()); }
    void operator()(const cmd::SettleWidowhood& c) const { out.u32(c.deceased.value()); }
    void operator()(const cmd::AssignGodparents& c) const {
        out.u32(c.child.value());
        for (const auto godparent : c.godparents) {
            out.u32(godparent.value());
        }
    }
    void operator()(const cmd::PlanDeath& c) const {
        out.u32(c.character.value());
        out.i32(c.date.days());
    }
    void operator()(const cmd::RecordChronicle& c) const {
        out.u32(c.dynasty.value());
        out.u8(static_cast<std::uint8_t>(c.kind));
        out.u32(c.a.value());
        out.u32(c.b.value());
        out.i32(c.param);
    }
    void operator()(const cmd::AssignProvinceAdministrator& c) const {
        out.u32(c.province.value());
        out.u32(c.administrator.value());
    }
    void operator()(const cmd::SetTaxPolicy& c) const {
        out.u32(c.dynasty.value());
        out.u8(c.level);
    }
    void operator()(const cmd::SetRecruitPolicy& c) const {
        out.u32(c.dynasty.value());
        out.u8(c.level);
    }
    void operator()(const cmd::ConscriptRecruits& c) const {
        out.u32(c.province.value());
        out.u32(c.count);
    }
    void operator()(const cmd::StartConstruction& c) const {
        out.u32(c.province.value());
        out.u8(c.building);
    }
    void operator()(const cmd::CancelConstruction& c) const {
        out.u32(c.province.value());
        out.u8(c.slot);
    }
    void operator()(const cmd::TakeLoan& c) const { out.i64(c.amount_kop); }
    void operator()(const cmd::RepayLoan& c) const {
        out.u32(c.loan_id);
        out.i64(c.amount_kop);
    }
    void operator()(const cmd::SetQuota& c) const {
        out.u32(c.dynasty.value());
        out.u8(static_cast<std::uint8_t>(c.kind));
        out.i64(c.amount);
        out.i32(c.period_start.days());
        out.i32(c.deadline.days());
    }
    void operator()(const cmd::AdjustOpinion& c) const {
        out.u32(c.from.value());
        out.u32(c.to.value());
        out.i32(c.delta.raw());
        out.u16(c.reason);
    }
    void operator()(const cmd::SetFeudLevel& c) const {
        out.u32(c.holder.value());
        out.u32(c.target.value());
        out.u8(static_cast<std::uint8_t>(c.level));
        out.u8(static_cast<std::uint8_t>(c.reason));
    }
    void operator()(const cmd::MediateFeud& c) const {
        out.u32(c.a.value());
        out.u32(c.b.value());
        out.u8(static_cast<std::uint8_t>(c.mode));
        out.u8(static_cast<std::uint8_t>(c.pay));
    }
    void operator()(const cmd::GiftToMember& c) const {
        out.u32(c.recipient.value());
        out.u8(static_cast<std::uint8_t>(c.pay));
        out.i64(c.amount);
    }
    void standing_change(DynastyId dynasty, std::int32_t delta, StandingReason reason) const {
        out.u32(dynasty.value());
        out.i32(delta);
        out.u16(reason);
    }
    void operator()(const cmd::AdjustUnity& c) const { standing_change(c.dynasty, c.delta.raw(), c.reason); }
    void operator()(const cmd::AdjustPrestige& c) const {
        standing_change(c.dynasty, c.delta.raw(), c.reason);
    }
    void operator()(const cmd::AdjustHonorWithReason& c) const {
        standing_change(c.dynasty, c.delta, c.reason);
    }
    void operator()(const cmd::AdjustInfluence& c) const {
        standing_change(c.dynasty, c.delta_x100, static_cast<std::uint16_t>(c.reason));
    }

    void operator()(const cmd::AdjustSkill& c) const {
        out.u32(c.character.value());
        out.u8(c.skill);
        out.i32(c.delta.raw());
    }
    void operator()(const cmd::AdjustHealth& c) const {
        out.u32(c.character.value());
        out.i32(c.delta.raw());
    }
    void operator()(const cmd::AdjustStress& c) const {
        out.u32(c.character.value());
        out.i32(c.delta.raw());
    }
    void operator()(const cmd::PostEventMoney& c) const {
        out.u32(c.dynasty.value());
        out.i64(c.amount_kop);
        out.u16(static_cast<std::uint16_t>(c.ledger));
    }
    void operator()(const cmd::AdjustProvinceUnrest& c) const {
        out.u32(c.province.value());
        out.i32(c.delta.raw());
    }
    void operator()(const cmd::AdjustProvinceControl& c) const {
        out.u32(c.province.value());
        out.i32(c.delta.raw());
    }
    void operator()(const cmd::AdjustGroupMood& c) const {
        out.u32(c.province.value());
        out.u8(c.group);
        out.i32(c.delta.raw());
    }
    void operator()(const cmd::AssignOffice& c) const {
        out.u8(c.type);
        out.u32(c.locus);
        out.u32(c.character.value());
        out.u8(c.flags);
        out.u32(c.patron.value());
    }
    void operator()(const cmd::ResignOffice& c) const {
        out.u32(c.office);
        out.u8(static_cast<std::uint8_t>(c.reason));
    }
    void operator()(const cmd::DismissOffice& c) const {
        out.u32(c.office);
        out.u8(static_cast<std::uint8_t>(c.reason));
        out.u16(c.disgrace_days);
    }
    void operator()(const cmd::PetitionForOffice& c) const {
        out.u32(c.vacancy);
        out.u32(c.candidate.value());
        out.i64(c.gift_kop);
        out.u8(c.flags);
        out.u16(c.influence_x100);
    }
    void operator()(const cmd::WithdrawPetition& c) const {
        out.u32(c.petition);
        out.u8(c.reason);
    }
    void operator()(const cmd::DecideAppointment& c) const {
        out.u32(c.vacancy);
        out.u8(static_cast<std::uint8_t>(c.result));
        out.boolean(c.exceptional);
        if (c.contenders.size() > court::kDecisionContenders) {
            // An oversized list has no wire representation. Emit a bounded invalid count.
            out.u8(static_cast<std::uint8_t>(court::kDecisionContenders + 1));
            return;
        }
        out.u8(static_cast<std::uint8_t>(c.contenders.size()));
        for (const auto& contender : c.contenders) {
            detail::write_contender(out, contender);
        }
    }
    void operator()(const cmd::OpenVacancy& c) const {
        out.u8(c.type);
        out.u32(c.locus);
        out.u8(static_cast<std::uint8_t>(c.reason));
        out.u32(c.previous_holder.value());
    }
    void operator()(const cmd::EndDisgrace& c) const { out.u32(c.character.value()); }
    void operator()(const cmd::HireServant& c) const {
        out.u8(static_cast<std::uint8_t>(c.role));
        out.u8(c.index);
    }
    void operator()(const cmd::FireServant& c) const {
        out.u32(c.servant);
        out.u8(static_cast<std::uint8_t>(c.reason));
    }
    void operator()(const cmd::GiftToEmperor& c) const {
        out.u32(c.dynasty.value());
        out.i64(c.amount_kop);
    }
    void operator()(const cmd::AdjustFavor& c) const {
        out.u32(c.dynasty.value());
        out.i32(c.delta_x100);
        out.u8(static_cast<std::uint8_t>(c.service_delta));
        out.u16(c.reason);
        out.u8(static_cast<std::uint8_t>(c.crossed));
    }
    void operator()(const cmd::AdjustServantLoyalty& c) const {
        out.u32(c.servant);
        out.u16(static_cast<std::uint16_t>(c.delta));
        out.u16(c.reason);
    }
    void operator()(const cmd::AssignParty& c) const {
        out.u32(c.dynasty.value());
        out.u8(static_cast<std::uint8_t>(c.party));
    }
    void operator()(const cmd::SetRealmState& c) const {
        out.u8(c.kind);
        if (c.kind == cmd::SetRealmState::kIllness) {
            out.u32(c.emperor.value());
            out.u8(static_cast<std::uint8_t>(c.illness));
            return;
        }
        if (c.kind == cmd::SetRealmState::kInit) {
            out.u32(c.throne_house.value());
            out.u32(c.line_house.value());
            out.u32(c.emperor.value());
            out.i32(c.reign_start.days());
            out.i32(c.protect_until.days());
        }
        out.i32(c.stability_x100);
        if (c.kind != cmd::SetRealmState::kInit)
            out.i32(c.delta_x100);
        for (const auto value : c.contrib_x100) {
            out.i32(value);
        }
        for (const auto value : c.target_x100) {
            out.i32(value);
        }
        if (c.kind == cmd::SetRealmState::kInit) {
            out.i32(c.authority_x100);
            out.u8(c.band);
            out.u8(c.phase);
            out.u8(c.flags);
            out.i32(c.war_fatigue_x100);
            out.i32(c.church_conflict_x100);
            out.i32(c.external_pressure_x100);
            for (std::size_t i = 0; i < c.projects.size(); ++i) {
                out.u8(c.projects[i]);
                out.u8(static_cast<std::uint8_t>(c.levels[i]));
            }
            return;
        }
        for (const auto value : c.reason) {
            out.u16(value);
        }
        out.u8(c.band);
        out.u8(static_cast<std::uint8_t>(c.crossed));
        out.i32(c.authority_x100);
        out.i32(c.war_fatigue_x100);
        out.i32(c.church_conflict_x100);
        out.i32(c.external_pressure_x100);
        out.i32(c.purge_heat_x100);
        out.i32(c.last_calc.days());
        out.u32(c.quota_cursor);
        out.u32(c.incident_cursor);
    }
    void operator()(const cmd::AdjustSuspicion& c) const {
        out.u32(c.dynasty.value());
        out.i32(c.delta_x100);
        out.u16(c.reason);
        out.u8(static_cast<std::uint8_t>(c.crossed));
    }
    void operator()(const cmd::Denounce& c) const {
        out.u32(c.plot);
        out.u32(c.accused.value());
    }
    void operator()(const cmd::ResolveDenunciation& c) const {
        out.u32(c.id);
        out.u8(c.verdict);
        out.u16(c.roll);
        out.u16(c.p_confirm);
        out.u8(c.truth);
    }
    void operator()(const cmd::SetCrisisPhase& c) const {
        out.u8(c.phase);
        out.u8(c.previous);
        out.u16(c.reason);
    }
    void operator()(const cmd::SetEmperorAgenda& c) const {
        for (const auto& slot : c.slots) {
            out.u8(static_cast<std::uint8_t>(slot.project));
            out.u8(static_cast<std::uint8_t>(slot.level));
            out.i32(slot.progress_x100);
        }
        out.u16(static_cast<std::uint16_t>(c.noise_pm));
        out.u32(c.purge_target.value());
    }
    void operator()(const cmd::SetFaithStance& c) const {
        out.u32(c.house.value());
        out.u8(c.target);
    }
    void operator()(const cmd::DonateToChurch& c) const {
        out.u32(c.house.value());
        out.i64(c.amount_kop);
        out.u8(c.purpose);
    }
    void operator()(const cmd::AdjustChurchFavor& c) const {
        out.u32(c.house.value());
        out.i32(c.delta_x100);
        out.u16(c.reason);
    }
    void operator()(const cmd::ApplyFaithStance& c) const {
        out.u32(c.house.value());
        out.u8(c.target);
        out.u8(c.faith);
        out.u8(c.source);
    }
    void operator()(const cmd::AdjustFaithShare& c) const {
        out.u32(c.province.value());
        out.u8(c.faith);
        out.u16(static_cast<std::uint16_t>(c.delta_pm));
        out.u16(c.reason);
    }
    void operator()(const cmd::SetChurchPolicy& c) const {
        out.u8(c.level);
        out.u8(c.lock_months);
        out.u16(c.reason);
    }
    void operator()(const cmd::AdjustChurchState& c) const {
        out.u8(c.kind);
        if (c.kind == cmd::AdjustChurchState::kMonthly) {
            out.i32(c.authority_x100);
            out.i32(c.unity_x100);
            out.i32(c.dependence_x100);
            out.u8(c.agenda);
            out.i32(c.veto_heat_x100);
            out.u16(c.ob_avg_pm);
            out.u8(c.council_form);
            out.i32(c.council_pressure_x100);
        } else {
            out.u8(c.field);
            out.i32(c.delta_x100);
        }
    }
    void operator()(const cmd::AdvanceChurchHead& c) const {
        out.u8(c.stage);
        out.u8(c.form);
        out.u8(c.outcome);
        out.u16(c.p_pm);
        out.u16(c.roll);
    }
    void operator()(const cmd::SetGuardControl& c) const {
        out.i32(c.value_x100);
        out.i32(c.shift_x100);
        out.u16(c.reason);
    }
    void operator()(const cmd::SetRealmInput& c) const {
        out.u8(c.slot);
        out.u8(c.mode);
        out.i32(c.value);
    }
    void operator()(const cmd::SetStance& c) const {
        out.u32(c.dynasty.value());
        out.u8(static_cast<std::uint8_t>(c.stance));
        out.i32(c.loyalty_x100);
    }
    void operator()(const cmd::PressClaim& c) const {
        out.u32(c.claimant.value());
        out.u8(static_cast<std::uint8_t>(c.basis));
        out.u8(c.flags);
    }
    void operator()(const cmd::WithdrawClaim& c) const {
        out.u32(c.claimant.value());
        out.u8(c.reason);
    }
    void operator()(const cmd::SupportClaim& c) const {
        out.u32(c.claimant.value());
        out.u8(c.support);
    }
    void operator()(const cmd::StartPlot& c) const {
        out.u8(static_cast<std::uint8_t>(c.kind));
        out.u32(c.candidate.value());
        out.u32(c.target.value());
        out.u32(c.organizer_char.value());
    }
    void operator()(const cmd::JoinPlot& c) const {
        out.u32(c.plot);
        out.u32(c.house.value());
        out.u32(c.character.value());
        out.u8(c.flags);
    }
    void operator()(const cmd::LeavePlot& c) const {
        out.u32(c.plot);
        out.u32(c.character.value());
        out.u8(c.reason);
    }
    void operator()(const cmd::ContributeToPlot& c) const {
        out.u32(c.plot);
        out.u32(c.character.value());
        out.u8(static_cast<std::uint8_t>(c.kind));
        out.u16(static_cast<std::uint16_t>(c.points));
        out.i64(c.money_kop);
    }
    void operator()(const cmd::ExecuteCoup& c) const { out.u32(c.plot); }
    void operator()(const cmd::ResolveCoup& c) const {
        out.u32(c.plot);
        out.u8(static_cast<std::uint8_t>(c.outcome));
        out.u8(c.severity);
        out.u16(c.roll);
        out.u16(c.p_success);
        out.u16(c.p_partial);
        for (const auto term : c.terms) {
            out.i32(term);
        }
    }
    void operator()(const cmd::AdvancePlot& c) const {
        out.u32(c.plot);
        out.u8(c.step);
        out.i32(c.readiness_x100);
        out.i32(c.secrecy_x100);
        out.i32(c.exposure_x100);
        out.u8(c.known);
    }
    void operator()(const cmd::TransferThrone& c) const {
        out.u32(c.to.value());
        out.u8(c.reason);
        out.u16(c.interregnum_days);
        out.u8(static_cast<std::uint8_t>(c.interregnum_reason));
    }
    void operator()(const cmd::AdjustRelation& c) const {
        out.u32(c.a.value());
        out.u32(c.b.value());
        out.u16(c.reason);
        out.u16(static_cast<std::uint16_t>(c.value));
        out.u8(c.months);
        out.u16(static_cast<std::uint16_t>(c.trust_delta));
        out.u8(static_cast<std::uint8_t>(c.favor_delta));
    }
    void operator()(const cmd::SetServantMarket& c) const {
        out.i32(c.month);
        out.u64(c.seed);
    }
    void operator()(const cmd::ChooseEventOption& c) const {
        out.u32(c.instance);
        out.u8(c.option);
    }
    void operator()(const cmd::DeferEvent& c) const { out.u32(c.instance); }
    void operator()(const cmd::AcknowledgeJournal& c) const { out.u32(c.up_to_seq); }
    void write_scope(events::Scope scope) const {
        out.u8(static_cast<std::uint8_t>(scope.kind));
        out.u32(scope.id);
    }
    void operator()(const cmd::FireEvent& c) const {
        out.u64(c.key);
        write_scope(c.scope);
        out.u8(c.force ? 1 : 0);
    }
    void operator()(const cmd::SetEventFlag& c) const {
        write_scope(c.scope);
        out.u64(c.key);
        out.i32(c.days);
    }
    void operator()(const cmd::SetEventVariable& c) const {
        write_scope(c.scope);
        out.u64(c.key);
        out.i64(c.value.raw());
    }
    void operator()(const cmd::EventSetReloaded& c) const { out.u64(c.events_hash); }
    void operator()(const cmd::SetEventSettings& c) const {
        // docs/dev/event-engine.md section 8.4: exactly `player_count` houses follow
        out.u16(c.frequency_permille);
        out.u8(c.anchors_enabled);
        out.u8(c.player_count);
        for (std::size_t i = 0; i < c.player_count && i < c.players.size(); ++i) {
            out.u32(c.players[i].value());
        }
    }
};

events::Scope read_event_scope(core::ByteReader& in) {
    const auto kind = static_cast<events::ScopeKind>(in.u8());
    return events::Scope::make(kind, in.u32());
}

// Reads the layout written by write_init; false for a value the type cannot hold.
bool read_init(core::ByteReader& in, CharacterInit& i) {
    i.dynasty = DynastyId(in.u32());
    i.birth_date = Date::from_days(in.i32());
    const std::uint8_t sex = in.u8();
    if (sex > 1) {
        return false;
    }
    i.sex = static_cast<Sex>(sex);
    i.health = core::Fixed32::from_raw(in.i32());
    i.father = CharacterId(in.u32());
    i.mother = CharacterId(in.u32());
    i.name = core::StringId(in.u32());
    i.branch = BranchId(in.u32());
    i.portrait = in.u16();
    const std::uint8_t legitimacy = in.u8();
    if (legitimacy >= kLegitimacyCount) {
        return false;
    }
    i.legitimacy = static_cast<Legitimacy>(legitimacy);
    for (core::Fixed32& skill : i.skills) {
        skill = core::Fixed32::from_raw(in.i32());
    }
    for (core::Fixed32* v :
         {&i.fertility, &i.stress, &i.piety, &i.ambition, &i.loyalty_head, &i.loyalty_emperor}) {
        *v = core::Fixed32::from_raw(in.i32());
    }
    for (std::uint16_t& trait : i.traits) {
        trait = in.u16();
    }
    i.education.focus = in.u8();
    i.education.tutor = CharacterId(in.u32());
    i.education.level = in.u8();
    i.planned_death = Date::from_days(in.i32());
    return true;
}

}  // namespace

void write_command_tag(core::ByteWriter& out, std::uint16_t tag) {
    PAT_ASSERT(tag >= 1 && tag <= kMaxCommandTag, "command tag {} is out of the wire range", tag);
    if (tag < 0x80U) {
        out.u8(static_cast<std::uint8_t>(tag));
    } else {
        out.u8(static_cast<std::uint8_t>((tag & 0x7FU) | 0x80U));
        out.u8(static_cast<std::uint8_t>(tag >> 7));
    }
}

bool read_command_tag(core::ByteReader& in, std::uint16_t& tag) {
    const std::uint8_t first = in.u8();
    if (!in.ok()) {
        return false;
    }
    if ((first & 0x80U) == 0) {
        tag = first;
        return first != 0;
    }
    const std::uint8_t second = in.u8();
    // A set continuation bit would mean a third byte (tag >= 16384); a zero second byte is the
    // overlong spelling of a one-byte tag. Both are errors: there is exactly one encoding per tag.
    if (!in.ok() || (second & 0x80U) != 0 || second == 0) {
        return false;
    }
    tag = static_cast<std::uint16_t>((first & 0x7FU) | (static_cast<std::uint16_t>(second) << 7));
    return true;
}

void write_command(core::ByteWriter& out, const Command& command) {
    write_command_tag(out, static_cast<std::uint16_t>(type_of(command)));
    out.u32(command.actor.value());
    std::visit(Writer{out}, command.payload);
}

bool read_command(core::ByteReader& in, Command& out) {
    std::uint16_t tag = 0;
    if (!read_command_tag(in, tag)) {
        return false;
    }
    out.actor = DynastyId(in.u32());
    switch (static_cast<CommandType>(tag)) {
        case CommandType::RaiseArmy: {
            cmd::RaiseArmy c;
            c.owner_kind = static_cast<army::OwnerKind>(in.u8());
            c.dynasty = DynastyId(in.u32());
            c.province = ProvinceId(in.u32());
            c.tag = static_cast<army::ArmyTag>(in.u8());
            for (auto& count : c.comp)
                count = in.u32();
            c.commander = CharacterId(in.u32());
            c.flags = in.u8();
            out.payload = c;
            break;
        }
        case CommandType::DisbandArmy: {
            const auto id = in.u32();
            const auto reason = in.u8();
            out.payload = cmd::DisbandArmy{id, static_cast<cmd::ArmyDisbandReason>(reason)};
            break;
        }
        case CommandType::MergeArmies: {
            const auto into = in.u32();
            const auto from = in.u32();
            out.payload = cmd::MergeArmies{into, from};
            break;
        }
        case CommandType::SplitArmy: {
            cmd::SplitArmy c;
            c.army = in.u32();
            for (auto& count : c.comp)
                count = in.u32();
            c.commander = CharacterId(in.u32());
            out.payload = c;
            break;
        }
        case CommandType::AssignCommander: {
            const auto id = in.u32();
            const auto character = CharacterId(in.u32());
            out.payload = cmd::AssignCommander{id, character};
            break;
        }
        case CommandType::OrderMove: {
            cmd::OrderMove c;
            c.army = in.u32();
            c.target = ProvinceId(in.u32());
            c.append = in.u8();
            out.payload = c;
            break;
        }
        case CommandType::OrderSiege: {
            cmd::OrderSiege c;
            c.army = in.u32();
            c.province = ProvinceId(in.u32());
            c.mode = in.u8();
            out.payload = c;
            break;
        }
        case CommandType::AssignToFront: {
            cmd::AssignToFront c;
            c.army = in.u32();
            c.front = in.u8();
            out.payload = c;
            break;
        }
        case CommandType::RecallFromFront: {
            cmd::RecallFromFront c;
            c.army = in.u32();
            const auto reason = in.u8();
            if (reason < static_cast<std::uint8_t>(cmd::FrontRecall::Owner) ||
                reason > static_cast<std::uint8_t>(cmd::FrontRecall::Peace))
                return false;
            c.reason = static_cast<cmd::FrontRecall>(reason);
            out.payload = c;
            break;
        }
        case CommandType::SetFrontState: {
            cmd::SetFrontState c;
            c.front = in.u8();
            const auto kind = in.u8();
            if (kind < static_cast<std::uint8_t>(cmd::FrontStep::State) ||
                kind > static_cast<std::uint8_t>(cmd::FrontStep::Adjust))
                return false;
            c.kind = static_cast<cmd::FrontStep>(kind);
            const auto state = in.u8();
            if (state < static_cast<std::uint8_t>(army::FrontState::Peace) ||
                state > static_cast<std::uint8_t>(army::FrontState::Truce))
                return false;
            c.state = static_cast<army::FrontState>(state);
            const auto reason = in.u16();
            if (reason < static_cast<std::uint16_t>(cmd::FrontReason::Project) ||
                reason > static_cast<std::uint16_t>(cmd::FrontReason::Threshold))
                return false;
            c.reason = static_cast<cmd::FrontReason>(reason);
            c.pressure = in.i32();
            c.enemy = in.i32();
            c.fatigue = in.i32();
            c.losses = in.u32();
            const auto crossed = in.u8();
            if (crossed != 0 && crossed != 1 && crossed != UINT8_MAX)
                return false;
            c.crossed = crossed == UINT8_MAX ? -1 : static_cast<std::int8_t>(crossed);
            out.payload = c;
            break;
        }
        case CommandType::SpawnInsurgents: {
            cmd::SpawnInsurgents c;
            c.province = ProvinceId(in.u32());
            c.incident_seq = in.u32();
            for (auto& count : c.comp)
                count = in.u32();
            c.quality = in.u8();
            c.capture_fortress = in.u8();
            if (c.capture_fortress > 1)
                return false;
            out.payload = c;
            break;
        }
        case CommandType::SetFortress: {
            cmd::SetFortress c;
            c.province = ProvinceId(in.u32());
            c.level = in.u8();
            const auto holder = in.u8();
            if (holder > static_cast<std::uint8_t>(army::FortHolder::Rebels))
                return false;
            c.holder = static_cast<army::FortHolder>(holder);
            c.garrison = in.u32();
            c.stores_days = in.u16();
            c.wall_pm = in.u16();
            c.mask = in.u8();
            out.payload = c;
            break;
        }
        case CommandType::AdvanceSiege: {
            cmd::AdvanceSiege c;
            c.siege = in.u32();
            c.province = ProvinceId(in.u32());
            const auto step = in.u8();
            if (step < static_cast<std::uint8_t>(cmd::SiegeStep::Start) ||
                step > static_cast<std::uint8_t>(cmd::SiegeStep::End))
                return false;
            c.step = static_cast<cmd::SiegeStep>(step);
            c.progress_pm = in.u16();
            c.wall_pm = in.u16();
            c.stores_days = in.u16();
            const auto stage = in.u8();
            if (stage > static_cast<std::uint8_t>(army::SiegeStage::Starving))
                return false;
            c.stage = static_cast<army::SiegeStage>(stage);
            c.garrison_loss = in.u32();
            const auto end_kind = in.u8();
            if (end_kind > static_cast<std::uint8_t>(cmd::SiegeEnd::Abandoned))
                return false;
            c.end_kind = static_cast<cmd::SiegeEnd>(end_kind);
            const auto count = in.u16();
            if (count > army::kMaxArmies)
                return false;
            c.losses.resize(count);
            for (auto& entry : c.losses) {
                entry.army = in.u32();
                for (auto& loss : entry.loss)
                    loss = in.u32();
            }
            out.payload = std::move(c);
            break;
        }
        case CommandType::StepArmy: {
            cmd::StepArmy c;
            c.army = in.u32();
            c.kind = static_cast<cmd::ArmyStepKind>(in.u8());
            c.to = ProvinceId(in.u32());
            c.arrive_on = Date::from_days(in.i32());
            c.supply_x100 = in.i32();
            out.payload = c;
            break;
        }
        case CommandType::ResolveBattle: {
            const auto present = in.u8();
            if (present > 1) {
                return false;
            }
            cmd::ResolveBattle c;
            if (present != 0) {
                auto report = std::make_shared<army::BattleReport>();
                if (!detail::read_battle_report(in, *report)) {
                    return false;
                }
                c.report = std::move(report);
            }
            out.payload = std::move(c);
            break;
        }
        case CommandType::ApplyArmyAttrition: {
            cmd::ApplyArmyAttrition c;
            c.province = ProvinceId(in.u32());
            c.reason = static_cast<cmd::AttritionReason>(in.u8());
            const auto count = in.u8();
            if (count > cmd::kMaxAttritionEntries)
                return false;
            c.entries.resize(count);
            for (auto& entry : c.entries) {
                entry.army = in.u32();
                for (auto& loss : entry.loss)
                    loss = in.u32();
                entry.morale_delta = in.i32();
                entry.supply_x100 = in.i32();
                entry.flags_set = in.u8();
                entry.flags_clear = in.u8();
                entry.arrears = in.u8();
            }
            out.payload = std::move(c);
            break;
        }
        case CommandType::SetProvinceOwner: {
            cmd::SetProvinceOwner c;
            c.province = ProvinceId(in.u32());
            c.new_owner = DynastyId(in.u32());
            out.payload = c;
            break;
        }
        case CommandType::CreateCharacter: {
            cmd::CreateCharacter c;
            c.dynasty = DynastyId(in.u32());
            c.birth_date = Date::from_days(in.i32());
            const std::uint8_t sex = in.u8();
            if (sex > 1) {
                return false;
            }
            c.sex = static_cast<Sex>(sex);
            c.father = CharacterId(in.u32());
            c.mother = CharacterId(in.u32());
            out.payload = c;
            break;
        }
        case CommandType::GrantTrait: {
            const CharacterId character(in.u32());
            out.payload = cmd::GrantTrait{character, in.u16()};
            break;
        }
        case CommandType::RevokeTrait: {
            const CharacterId character(in.u32());
            out.payload = cmd::RevokeTrait{character, in.u16()};
            break;
        }
        case CommandType::KillCharacter: {
            cmd::KillCharacter c;
            c.character = CharacterId(in.u32());
            out.payload = c;
            break;
        }
        case CommandType::SetDynastyHead: {
            cmd::SetDynastyHead c;
            c.dynasty = DynastyId(in.u32());
            c.head = CharacterId(in.u32());
            out.payload = c;
            break;
        }
        case CommandType::AdjustHonor: {
            cmd::AdjustHonor c;
            c.dynasty = DynastyId(in.u32());
            c.delta = in.i32();
            out.payload = c;
            break;
        }
        case CommandType::CreatePerson: {
            cmd::CreatePerson c;
            if (!read_init(in, c.init)) {
                return false;
            }
            out.payload = c;
            break;
        }
        case CommandType::Conceive: {
            cmd::Conceive c;
            c.mother = CharacterId(in.u32());
            c.father = CharacterId(in.u32());
            c.conceived = Date::from_days(in.i32());
            c.due = Date::from_days(in.i32());
            const std::uint8_t end = in.u8();
            const std::uint8_t legitimacy = in.u8();
            if (end >= kPregnancyEndCount || legitimacy >= kLegitimacyCount) {
                return false;
            }
            c.end = static_cast<PregnancyEnd>(end);
            c.legitimacy = static_cast<Legitimacy>(legitimacy);
            out.payload = c;
            break;
        }
        case CommandType::Birth: {
            cmd::Birth c;
            c.mother = CharacterId(in.u32());
            const std::uint8_t outcome = in.u8();
            if (outcome >= kBirthOutcomeCount || !read_init(in, c.newborn)) {
                return false;
            }
            c.outcome = static_cast<BirthOutcome>(outcome);
            out.payload = c;
            break;
        }
        case CommandType::SetEducation: {
            cmd::SetEducation c;
            c.child = CharacterId(in.u32());
            c.focus = in.u8();
            c.tutor = CharacterId(in.u32());
            if (c.focus > kEducationFocusCount) {
                return false;
            }
            out.payload = c;
            break;
        }
        case CommandType::ComeOfAge: {
            cmd::ComeOfAge c;
            c.character = CharacterId(in.u32());
            c.trait = in.u16();
            c.bonus = core::Fixed32::from_raw(in.i32());
            out.payload = c;
            break;
        }
        case CommandType::Die: {
            cmd::Die c;
            c.character = CharacterId(in.u32());
            const std::uint8_t cause = in.u8();
            if (cause >= kCauseOfDeathCount) {
                return false;
            }
            c.cause = static_cast<CauseOfDeath>(cause);
            out.payload = c;
            break;
        }
        case CommandType::Marry: {
            cmd::Marry c;
            c.a = CharacterId(in.u32());
            c.b = CharacterId(in.u32());
            out.payload = c;
            break;
        }
        case CommandType::EndMarriage: {
            cmd::EndMarriage c;
            c.a = CharacterId(in.u32());
            const std::uint8_t reason = in.u8();
            if (reason >= kMarriageEndCount) {
                return false;
            }
            c.reason = static_cast<MarriageEnd>(reason);
            out.payload = c;
            break;
        }
        case CommandType::PlanDeath: {
            const CharacterId character(in.u32());
            out.payload = cmd::PlanDeath{character, Date::from_days(in.i32())};
            break;
        }
        case CommandType::SendMarriageEnvoy: {
            cmd::SendMarriageEnvoy c;
            c.groom = CharacterId(in.u32());
            c.bride = CharacterId(in.u32());
            c.dispensation = in.u8();
            if (c.dispensation > 1) {
                return false;
            }
            out.payload = c;
            break;
        }
        case CommandType::WithdrawMarriageEnvoy:
            out.payload = cmd::WithdrawMarriageEnvoy{in.u32()};
            break;
        case CommandType::RespondMarriage: {
            cmd::RespondMarriage c;
            c.negotiation = in.u32();
            c.result = static_cast<family::NegotiationResult>(in.u8());
            if (!cmd::is_marriage_response_result(c.result)) {
                return false;
            }
            c.reason = in.u16();
            c.score = in.i32();
            c.threshold = in.i32();
            for (auto& term : c.terms) {
                term = in.i32();
            }
            out.payload = c;
            break;
        }
        case CommandType::Betroth: {
            cmd::Betroth c;
            c.groom = CharacterId(in.u32());
            c.bride = CharacterId(in.u32());
            c.dowry_kop = in.i64();
            c.dowry_source = DynastyId(in.u32());
            const auto dispensation = in.u8();
            if (dispensation > 1) {
                return false;
            }
            c.dispensation = dispensation != 0;
            out.payload = c;
            break;
        }
        case CommandType::BreakBetrothal: {
            cmd::BreakBetrothal c;
            c.betrothal = in.u32();
            c.reason = static_cast<family::BetrothalBreakReason>(in.u8());
            if (c.reason < family::BetrothalBreakReason::Voluntary ||
                c.reason > family::BetrothalBreakReason::GraceExpired) {
                return false;
            }
            out.payload = c;
            break;
        }
        case CommandType::Wed:
            out.payload = cmd::Wed{in.u32()};
            break;
        case CommandType::SetHeir: {
            const auto heir = CharacterId(in.u32());
            out.payload = cmd::SetHeir{heir, CharacterId(in.u32())};
            break;
        }
        case CommandType::ChangeSuccessionLaw: {
            const auto law = static_cast<SuccessionLaw>(in.u8());
            if (static_cast<std::uint8_t>(law) >= kSuccessionLawCount) {
                return false;
            }
            out.payload = cmd::ChangeSuccessionLaw{law, CharacterId(in.u32())};
            break;
        }
        case CommandType::Succeed: {
            const DynastyId dynasty(in.u32());
            const CharacterId successor(in.u32());
            const auto reason = static_cast<HeirReason>(in.u8());
            if (!is_heir_reason(reason))
                return false;
            out.payload = cmd::Succeed{dynasty, successor, reason};
            break;
        }
        case CommandType::ResolveSuccessionDispute: {
            const DynastyId dynasty(in.u32());
            const CharacterId winner(in.u32());
            const auto intervention = in.u8();
            if (intervention > 1)
                return false;
            out.payload = cmd::ResolveSuccessionDispute{dynasty, winner, intervention};
            break;
        }
        case CommandType::AssignRegent: {
            const DynastyId dynasty(in.u32());
            const CharacterId ward(in.u32());
            const CharacterId regent(in.u32());
            const auto kind = static_cast<family::RegencyKind>(in.u8());
            if (kind < family::RegencyKind::Mother || kind > family::RegencyKind::Imperial) {
                return false;
            }
            out.payload = cmd::AssignRegent{dynasty, ward, regent, kind, CharacterId(in.u32())};
            break;
        }
        case CommandType::DismissRegent: {
            const DynastyId dynasty(in.u32());
            const auto reason = static_cast<cmd::RegencyEndReason>(in.u8());
            if (reason < cmd::RegencyEndReason::Majority || reason > cmd::RegencyEndReason::DisputeResolved ||
                reason == cmd::RegencyEndReason::WardDied) {
                return false;
            }
            out.payload = cmd::DismissRegent{dynasty, reason, CharacterId(in.u32())};
            break;
        }
        case CommandType::RegencyCheck: {
            cmd::RegencyCheck c;
            c.dynasty = DynastyId(in.u32());
            c.risk_permille = in.u16();
            c.usurp = in.u8();
            c.regent = CharacterId(in.u32());
            c.ward = CharacterId(in.u32());
            c.foreign = in.u8();
            c.checks_done = in.u8();
            if (c.risk_permille > 1000 || c.usurp > 1 || c.foreign > 1) {
                return false;
            }
            out.payload = c;
            break;
        }
        case CommandType::OpenSuccessionDispute: {
            cmd::OpenSuccessionDispute c;
            c.dynasty = DynastyId(in.u32());
            c.predecessor = CharacterId(in.u32());
            c.reason = static_cast<family::DisputeReason>(in.u8());
            const auto count = in.u8();
            if (count < 2 || count > family::kMaxDisputeClaimants ||
                c.reason < family::DisputeReason::CloseScores ||
                c.reason > family::DisputeReason::NoAppointment)
                return false;
            for (std::uint8_t i = 0; i < count; ++i) {
                const CharacterId character(in.u32());
                c.claimants.push_back({character, in.i32()});
            }
            out.payload = std::move(c);
            break;
        }
        case CommandType::Disown:
            out.payload = cmd::Disown{CharacterId(in.u32())};
            break;
        case CommandType::GrantLand: {
            const ProvinceId province(in.u32());
            out.payload = cmd::GrantLand{province, CharacterId(in.u32())};
            break;
        }
        case CommandType::PartitionEstate: {
            const DynastyId dynasty(in.u32());
            const CharacterId predecessor(in.u32());
            const auto count = in.u32();
            if (!in.can_hold(count, 2 * sizeof(std::uint32_t))) {
                return false;
            }
            cmd::PartitionEstate partition{dynasty, predecessor, {}};
            partition.assignments.reserve(count);
            for (std::uint32_t i = 0; i < count; ++i) {
                const ProvinceId province(in.u32());
                partition.assignments.push_back({province, CharacterId(in.u32())});
            }
            out.payload = std::move(partition);
            break;
        }
        case CommandType::Tonsure:
            out.payload = cmd::Tonsure{CharacterId(in.u32())};
            break;
        case CommandType::SettleWidowhood:
            out.payload = cmd::SettleWidowhood{CharacterId(in.u32())};
            break;
        case CommandType::AssignGodparents: {
            cmd::AssignGodparents c;
            c.child = CharacterId(in.u32());
            for (auto& godparent : c.godparents) {
                godparent = CharacterId(in.u32());
            }
            out.payload = c;
            break;
        }
        case CommandType::RecordChronicle: {
            cmd::RecordChronicle c;
            c.dynasty = DynastyId(in.u32());
            const auto kind = static_cast<ChronicleKind>(in.u8());
            if (kind < ChronicleKind::Birth || kind > ChronicleKind::Note) {
                return false;
            }
            c.kind = kind;
            c.a = CharacterId(in.u32());
            c.b = CharacterId(in.u32());
            c.param = in.i32();
            out.payload = c;
            break;
        }
        case CommandType::AdjustOpinion: {
            out.payload = cmd::AdjustOpinion{
                CharacterId(in.u32()), CharacterId(in.u32()), core::Fixed32::from_raw(in.i32()), in.u16()};
            break;
        }
        case CommandType::SetFeudLevel: {
            cmd::SetFeudLevel c;
            c.holder = CharacterId(in.u32());
            c.target = CharacterId(in.u32());
            const std::uint8_t level = in.u8();
            const std::uint8_t reason = in.u8();
            if (!is_known_feud_level(level) || !is_known_feud_change(reason)) {
                return false;
            }
            c.level = static_cast<FeudLevel>(level);
            c.reason = static_cast<FeudChange>(reason);
            out.payload = c;
            break;
        }
        case CommandType::MediateFeud: {
            cmd::MediateFeud c;
            c.a = CharacterId(in.u32());
            c.b = CharacterId(in.u32());
            const std::uint8_t mode = in.u8();
            const std::uint8_t pay = in.u8();
            if (mode < static_cast<std::uint8_t>(FeudMediationMode::Soften) ||
                mode > static_cast<std::uint8_t>(FeudMediationMode::Reconcile) ||
                pay > static_cast<std::uint8_t>(FeudPayment::Influence)) {
                return false;
            }
            c.mode = static_cast<FeudMediationMode>(mode);
            c.pay = static_cast<FeudPayment>(pay);
            out.payload = c;
            break;
        }
        case CommandType::GiftToMember: {
            cmd::GiftToMember c;
            c.recipient = CharacterId(in.u32());
            const std::uint8_t pay = in.u8();
            if (pay > static_cast<std::uint8_t>(FeudPayment::Influence)) {
                return false;
            }
            c.pay = static_cast<FeudPayment>(pay);
            c.amount = in.i64();
            out.payload = c;
            break;
        }
        case CommandType::AssignProvinceAdministrator: {
            const ProvinceId province(in.u32());
            out.payload = cmd::AssignProvinceAdministrator{province, CharacterId(in.u32())};
            break;
        }
        case CommandType::SetTaxPolicy: {
            const DynastyId dynasty(in.u32());
            out.payload = cmd::SetTaxPolicy{dynasty, in.u8()};
            break;
        }
        case CommandType::SetRecruitPolicy: {
            const DynastyId dynasty(in.u32());
            out.payload = cmd::SetRecruitPolicy{dynasty, in.u8()};
            break;
        }
        case CommandType::ConscriptRecruits: {
            const ProvinceId province(in.u32());
            out.payload = cmd::ConscriptRecruits{province, in.u32()};
            break;
        }
        case CommandType::StartConstruction: {
            const ProvinceId province(in.u32());
            out.payload = cmd::StartConstruction{province, in.u8()};
            break;
        }
        case CommandType::CancelConstruction: {
            const ProvinceId province(in.u32());
            out.payload = cmd::CancelConstruction{province, in.u8()};
            break;
        }
        case CommandType::TakeLoan:
            out.payload = cmd::TakeLoan{in.i64()};
            break;
        case CommandType::RepayLoan: {
            const std::uint32_t loan_id = in.u32();
            out.payload = cmd::RepayLoan{loan_id, in.i64()};
            break;
        }
        case CommandType::SetQuota: {
            out.payload = cmd::SetQuota{DynastyId(in.u32()),
                                        static_cast<economy::QuotaKind>(in.u8()),
                                        in.i64(),
                                        Date::from_days(in.i32()),
                                        Date::from_days(in.i32())};
            break;
        }
        case CommandType::AdjustUnity:
            out.payload = cmd::AdjustUnity{DynastyId(in.u32()), core::Fixed32::from_raw(in.i32()), in.u16()};
            break;
        case CommandType::AdjustPrestige:
            out.payload =
                cmd::AdjustPrestige{DynastyId(in.u32()), core::Fixed32::from_raw(in.i32()), in.u16()};
            break;
        case CommandType::AdjustHonorWithReason:
            out.payload = cmd::AdjustHonorWithReason{DynastyId(in.u32()), in.i32(), in.u16()};
            break;
        case CommandType::AdjustInfluence:
            out.payload =
                cmd::AdjustInfluence{DynastyId(in.u32()), in.i32(), static_cast<InfluenceReason>(in.u16())};
            break;
        case CommandType::AdjustSkill:
            out.payload = cmd::AdjustSkill{CharacterId(in.u32()), in.u8(), core::Fixed32::from_raw(in.i32())};
            break;
        case CommandType::AdjustHealth:
            out.payload = cmd::AdjustHealth{CharacterId(in.u32()), core::Fixed32::from_raw(in.i32())};
            break;
        case CommandType::AdjustStress:
            out.payload = cmd::AdjustStress{CharacterId(in.u32()), core::Fixed32::from_raw(in.i32())};
            break;
        case CommandType::PostEventMoney: {
            cmd::PostEventMoney c;
            c.dynasty = DynastyId(in.u32());
            c.amount_kop = in.i64();
            c.ledger = static_cast<economy::LedgerCode>(in.u16());
            out.payload = c;
            break;
        }
        case CommandType::AdjustProvinceUnrest:
            out.payload = cmd::AdjustProvinceUnrest{ProvinceId(in.u32()), core::Fixed32::from_raw(in.i32())};
            break;
        case CommandType::AdjustProvinceControl:
            out.payload = cmd::AdjustProvinceControl{ProvinceId(in.u32()), core::Fixed32::from_raw(in.i32())};
            break;
        case CommandType::AdjustGroupMood: {
            cmd::AdjustGroupMood c;
            c.province = ProvinceId(in.u32());
            c.group = in.u8();
            c.delta = core::Fixed32::from_raw(in.i32());
            out.payload = c;
            break;
        }
        case CommandType::AssignOffice: {
            const auto type = in.u8();
            const auto locus = in.u32();
            const CharacterId character(in.u32());
            const auto flags = in.u8();
            out.payload = cmd::AssignOffice{type, locus, character, flags, CharacterId(in.u32())};
            break;
        }
        case CommandType::ResignOffice: {
            const auto office = in.u32();
            out.payload = cmd::ResignOffice{office, static_cast<cmd::OfficeResignReason>(in.u8())};
            break;
        }
        case CommandType::DismissOffice: {
            const auto office = in.u32();
            const auto reason = static_cast<cmd::OfficeDismissReason>(in.u8());
            out.payload = cmd::DismissOffice{office, reason, in.u16()};
            break;
        }
        case CommandType::PetitionForOffice: {
            cmd::PetitionForOffice c;
            c.vacancy = in.u32();
            c.candidate = CharacterId(in.u32());
            c.gift_kop = in.i64();
            c.flags = in.u8();
            c.influence_x100 = in.u16();
            if ((c.flags & ~court::kPetitionParty) != 0) {
                return false;
            }
            out.payload = c;
            break;
        }
        case CommandType::WithdrawPetition: {
            const auto petition = in.u32();
            const auto reason = in.u8();
            if (reason < cmd::WithdrawPetition::kVoluntary ||
                reason > cmd::WithdrawPetition::kVacancyClosed) {
                return false;
            }
            out.payload = cmd::WithdrawPetition{petition, reason};
            break;
        }
        case CommandType::DecideAppointment: {
            const auto vacancy = in.u32();
            const auto result = in.u8();
            const auto exceptional = in.u8();
            const auto count = in.u8();
            if (result == 0 || result > court::kLastDecisionResult || exceptional > 1 ||
                count > court::kDecisionContenders || !in.can_hold(count, detail::kContenderBytes)) {
                return false;
            }
            cmd::DecideAppointment c{
                vacancy, static_cast<court::DecisionResult>(result), exceptional != 0, {}};
            c.contenders.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                c.contenders.push_back(detail::read_contender(in));
            }
            out.payload = std::move(c);
            break;
        }
        case CommandType::OpenVacancy: {
            const auto type = in.u8();
            const auto locus = in.u32();
            const auto reason = in.u8();
            const CharacterId previous_holder(in.u32());
            if (type == 0 || type > court::kMaxOfficeTypeSlot || reason == 0 ||
                reason > court::kLastVacancyReason) {
                return false;
            }
            out.payload =
                cmd::OpenVacancy{type, locus, static_cast<court::VacancyReason>(reason), previous_holder};
            break;
        }
        case CommandType::EndDisgrace:
            out.payload = cmd::EndDisgrace{CharacterId(in.u32())};
            break;
        case CommandType::HireServant:
            out.payload = cmd::HireServant{static_cast<court::ServantRole>(in.u8()), in.u8()};
            break;
        case CommandType::FireServant:
            out.payload = cmd::FireServant{in.u32(), static_cast<cmd::ServantFireReason>(in.u8())};
            break;
        case CommandType::GiftToEmperor:
            out.payload = cmd::GiftToEmperor{DynastyId(in.u32()), in.i64()};
            break;
        case CommandType::AdjustFavor:
            out.payload = cmd::AdjustFavor{DynastyId(in.u32()),
                                           in.i32(),
                                           static_cast<std::int8_t>(in.u8()),
                                           in.u16(),
                                           static_cast<std::int8_t>(in.u8())};
            break;
        case CommandType::AssignParty:
            out.payload = cmd::AssignParty{DynastyId(in.u32()), static_cast<court::Party>(in.u8())};
            break;
        case CommandType::AdjustServantLoyalty:
            out.payload = cmd::AdjustServantLoyalty{in.u32(), static_cast<std::int16_t>(in.u16()), in.u16()};
            break;
        case CommandType::FoundDynasty: {
            cmd::FoundDynasty c;
            if (!read_founder_text(in, c.custom.surname, game::kMaxSurnameBytes) ||
                !read_founder_text(in, c.custom.house_genitive, game::kMaxHouseGenitiveBytes) ||
                !read_founder_text(in, c.custom.motto, game::kMaxMottoBytes)) {
                return false;
            }
            c.founder_name = in.u16();
            c.father_name = in.u16();
            c.custom.look = in.u8();
            c.faith = in.u8();
            c.custom.coat = in.u8();
            c.province = ProvinceId(in.u32());
            c.family = in.u8();
            out.payload = std::move(c);
            break;
        }
        case CommandType::SetPlayerDynasty:
            out.payload = cmd::SetPlayerDynasty{DynastyId(in.u32())};
            break;
        case CommandType::SetGoal:
            out.payload = cmd::SetGoal{in.u8(), static_cast<game::Goal>(in.u8())};
            break;
        case CommandType::ChangeGoal:
            out.payload = cmd::ChangeGoal{in.u8(), static_cast<game::Goal>(in.u8())};
            break;
        case CommandType::EndGame:
            out.payload =
                cmd::EndGame{static_cast<game::GameStatus>(in.u8()), static_cast<game::EndReason>(in.u8())};
            break;
        case CommandType::ResolveGoal:
            out.payload = cmd::ResolveGoal{in.u8(), static_cast<game::GoalState>(in.u8())};
            break;
        case CommandType::RecordKeyDecision:
            out.payload = cmd::RecordKeyDecision{in.u16(), in.u32(), in.u32(), in.u8(), in.u8()};
            break;
        case CommandType::ConfigureAgent:
        case CommandType::AgentDeliberated:
        case CommandType::AgentCommandRejected:
        case CommandType::SetAgentTier:
        case CommandType::AdjustAgentGoal:
        case CommandType::SetAiOptions:
            return ai::read_command(in, static_cast<CommandType>(tag), out.payload);
        case CommandType::SetRealmState: {
            cmd::SetRealmState c;
            c.kind = in.u8();
            if (c.kind == cmd::SetRealmState::kIllness) {
                c.emperor = CharacterId(in.u32());
                c.illness = static_cast<crisis::Illness>(in.u8());
                // The log retains rejected commands too. Stage validity belongs to validate_illness.
                out.payload = c;
                break;
            }
            if (c.kind == cmd::SetRealmState::kInit) {
                c.throne_house = DynastyId(in.u32());
                c.line_house = DynastyId(in.u32());
                c.emperor = CharacterId(in.u32());
                c.reign_start = Date::from_days(in.i32());
                c.protect_until = Date::from_days(in.i32());
            } else if (c.kind != cmd::SetRealmState::kMonthly) {
                return false;
            }
            c.stability_x100 = in.i32();
            if (c.kind == cmd::SetRealmState::kMonthly)
                c.delta_x100 = in.i32();
            for (auto& value : c.contrib_x100) {
                value = in.i32();
            }
            for (auto& value : c.target_x100) {
                value = in.i32();
            }
            if (c.kind == cmd::SetRealmState::kInit) {
                c.authority_x100 = in.i32();
                c.band = in.u8();
                c.phase = in.u8();
                c.flags = in.u8();
                c.war_fatigue_x100 = in.i32();
                c.church_conflict_x100 = in.i32();
                c.external_pressure_x100 = in.i32();
                for (std::size_t i = 0; i < c.projects.size(); ++i) {
                    c.projects[i] = in.u8();
                    c.levels[i] = static_cast<std::int8_t>(in.u8());
                }
                out.payload = c;
                break;
            }
            for (auto& value : c.reason) {
                value = in.u16();
            }
            c.band = in.u8();
            c.crossed = static_cast<std::int8_t>(in.u8());
            c.authority_x100 = in.i32();
            c.war_fatigue_x100 = in.i32();
            c.church_conflict_x100 = in.i32();
            c.external_pressure_x100 = in.i32();
            c.purge_heat_x100 = in.i32();
            c.last_calc = Date::from_days(in.i32());
            c.quota_cursor = in.u32();
            c.incident_cursor = in.u32();
            out.payload = c;
            break;
        }
        case CommandType::AdjustSuspicion: {
            out.payload = cmd::AdjustSuspicion{
                DynastyId(in.u32()), in.i32(), in.u16(), static_cast<std::int8_t>(in.u8())};
            break;
        }
        case CommandType::Denounce: {
            out.payload = cmd::Denounce{in.u32(), DynastyId(in.u32())};
            break;
        }
        case CommandType::ResolveDenunciation: {
            out.payload = cmd::ResolveDenunciation{in.u32(), in.u8(), in.u16(), in.u16(), in.u8()};
            break;
        }
        case CommandType::SetCrisisPhase:
            out.payload = cmd::SetCrisisPhase{in.u8(), in.u8(), in.u16()};
            break;
        case CommandType::SetEmperorAgenda: {
            cmd::SetEmperorAgenda c;
            for (auto& slot : c.slots) {
                slot.project = static_cast<crisis::ProjectKind>(in.u8());
                slot.level = static_cast<std::int8_t>(in.u8());
                slot.progress_x100 = in.i32();
            }
            c.noise_pm = static_cast<std::int16_t>(in.u16());
            c.purge_target = DynastyId(in.u32());
            // Keep the exact arguments of rejected commands as well as accepted ones.
            out.payload = c;
            break;
        }
        case CommandType::SetFaithStance: {
            out.payload = cmd::SetFaithStance{DynastyId(in.u32()), in.u8()};
            break;
        }
        case CommandType::DonateToChurch: {
            out.payload = cmd::DonateToChurch{DynastyId(in.u32()), in.i64(), in.u8()};
            break;
        }
        case CommandType::AdjustChurchFavor: {
            out.payload = cmd::AdjustChurchFavor{DynastyId(in.u32()), in.i32(), in.u16()};
            break;
        }
        case CommandType::ApplyFaithStance: {
            out.payload = cmd::ApplyFaithStance{DynastyId(in.u32()), in.u8(), in.u8(), in.u8()};
            break;
        }
        case CommandType::AdjustFaithShare: {
            out.payload = cmd::AdjustFaithShare{
                ProvinceId(in.u32()), in.u8(), static_cast<std::int16_t>(in.u16()), in.u16()};
            break;
        }
        case CommandType::SetChurchPolicy: {
            out.payload = cmd::SetChurchPolicy{in.u8(), in.u8(), in.u16()};
            break;
        }
        case CommandType::AdjustChurchState: {
            cmd::AdjustChurchState c;
            c.kind = in.u8();
            if (c.kind == cmd::AdjustChurchState::kMonthly) {
                c.authority_x100 = in.i32();
                c.unity_x100 = in.i32();
                c.dependence_x100 = in.i32();
                c.agenda = in.u8();
                c.veto_heat_x100 = in.i32();
                c.ob_avg_pm = in.u16();
                c.council_form = in.u8();
                c.council_pressure_x100 = in.i32();
            } else {
                c.field = in.u8();
                c.delta_x100 = in.i32();
            }
            out.payload = c;
            break;
        }
        case CommandType::AdvanceChurchHead: {
            out.payload = cmd::AdvanceChurchHead{in.u8(), in.u8(), in.u8(), in.u16(), in.u16()};
            break;
        }
        case CommandType::SetGuardControl:
            out.payload = cmd::SetGuardControl{in.i32(), in.i32(), in.u16()};
            break;
        case CommandType::SetRealmInput:
            out.payload = cmd::SetRealmInput{in.u8(), in.u8(), in.i32()};
            break;
        // Domain validation happens when applying commands. Rejected entries retain their payload.
        case CommandType::SetStance:
            out.payload = cmd::SetStance{DynastyId(in.u32()), static_cast<crisis::Stance>(in.u8()), in.i32()};
            break;
        case CommandType::PressClaim:
            out.payload =
                cmd::PressClaim{CharacterId(in.u32()), static_cast<crisis::ClaimBasis>(in.u8()), in.u8()};
            break;
        case CommandType::WithdrawClaim:
            out.payload = cmd::WithdrawClaim{CharacterId(in.u32()), in.u8()};
            break;
        case CommandType::SupportClaim:
            out.payload = cmd::SupportClaim{CharacterId(in.u32()), in.u8()};
            break;
        case CommandType::StartPlot:
            out.payload = cmd::StartPlot{static_cast<crisis::PlotKind>(in.u8()),
                                         CharacterId(in.u32()),
                                         CharacterId(in.u32()),
                                         CharacterId(in.u32())};
            break;
        case CommandType::JoinPlot:
            out.payload = cmd::JoinPlot{in.u32(), DynastyId(in.u32()), CharacterId(in.u32()), in.u8()};
            break;
        case CommandType::LeavePlot:
            out.payload = cmd::LeavePlot{in.u32(), CharacterId(in.u32()), in.u8()};
            break;
        case CommandType::ContributeToPlot:
            out.payload = cmd::ContributeToPlot{in.u32(),
                                                CharacterId(in.u32()),
                                                static_cast<crisis::Contribution>(in.u8()),
                                                static_cast<std::int16_t>(in.u16()),
                                                in.i64()};
            break;
        case CommandType::ExecuteCoup:
            out.payload = cmd::ExecuteCoup{in.u32()};
            break;
        case CommandType::ResolveCoup: {
            cmd::ResolveCoup c;
            c.plot = in.u32();
            c.outcome = static_cast<crisis::CoupOutcome>(in.u8());
            c.severity = in.u8();
            c.roll = in.u16();
            c.p_success = in.u16();
            c.p_partial = in.u16();
            for (auto& term : c.terms) {
                term = in.i32();
            }
            out.payload = c;
            break;
        }
        case CommandType::AdvancePlot:
            out.payload = cmd::AdvancePlot{in.u32(), in.u8(), in.i32(), in.i32(), in.i32(), in.u8()};
            break;
        case CommandType::TransferThrone:
            out.payload = cmd::TransferThrone{
                CharacterId(in.u32()), in.u8(), in.u16(), static_cast<crisis::InterregnumReason>(in.u8())};
            break;
        case CommandType::AdjustRelation:
            out.payload = cmd::AdjustRelation{DynastyId(in.u32()),
                                              DynastyId(in.u32()),
                                              in.u16(),
                                              static_cast<std::int16_t>(in.u16()),
                                              in.u8(),
                                              static_cast<std::int16_t>(in.u16()),
                                              static_cast<std::int8_t>(in.u8())};
            break;
        case CommandType::SetServantMarket:
            out.payload = cmd::SetServantMarket{in.i32(), in.u64()};
            break;
        case CommandType::ChooseEventOption: {
            cmd::ChooseEventOption c;
            c.instance = in.u32();
            c.option = in.u8();
            out.payload = c;
            break;
        }
        case CommandType::DeferEvent:
            out.payload = cmd::DeferEvent{in.u32()};
            break;
        case CommandType::AcknowledgeJournal:
            out.payload = cmd::AcknowledgeJournal{in.u32()};
            break;
        case CommandType::FireEvent: {
            const auto key = in.u64();
            const auto scope = read_event_scope(in);
            const auto force = in.u8();
            if (force > 1) {
                return false;
            }
            out.payload = cmd::FireEvent{key, scope, force != 0};
            break;
        }
        case CommandType::SetEventFlag:
            out.payload = cmd::SetEventFlag{read_event_scope(in), in.u64(), in.i32()};
            break;
        case CommandType::SetEventVariable:
            out.payload =
                cmd::SetEventVariable{read_event_scope(in), in.u64(), core::Fixed64::from_raw(in.i64())};
            break;
        case CommandType::EventSetReloaded:
            out.payload = cmd::EventSetReloaded{in.u64()};
            break;
        case CommandType::SetEventSettings: {
            cmd::SetEventSettings c;
            c.frequency_permille = in.u16();
            c.anchors_enabled = in.u8();
            c.player_count = in.u8();
            if (c.player_count > events::kMaxPlayers) {
                return false;
            }
            for (std::size_t i = 0; i < c.player_count; ++i) {
                c.players[i] = DynastyId(in.u32());
            }
            out.payload = c;
            break;
        }
        default:
            return false;  // unknown tag
    }
    return in.ok();
}

void CommandLog::append(const LoggedCommand& entry) {
    entries_.push_back(entry);
    if (!entries_.back().accepted()) {
        if (auto* found = std::get_if<cmd::FoundDynasty>(&entries_.back().command.payload)) {
            auto& text = found->custom;
            text.surname = bounded_founder_text(text.surname, game::kMaxSurnameBytes);
            text.house_genitive = bounded_founder_text(text.house_genitive, game::kMaxHouseGenitiveBytes);
            text.motto = bounded_founder_text(text.motto, game::kMaxMottoBytes);
        }
    }
}

std::vector<Command> CommandLog::external_commands_on(Date date) const {
    std::vector<Command> out;
    for (const LoggedCommand& e : entries_) {
        if (e.date == date && e.source == CommandSource::External && e.accepted()) {
            out.push_back(e.command);
        }
    }
    return out;
}

std::vector<std::uint8_t> CommandLog::serialize() const {
    core::ByteWriter out;
    out.bytes(kMagic);
    out.u16(kFormatVersion);
    out.u32(static_cast<std::uint32_t>(entries_.size()));
    for (const LoggedCommand& e : entries_) {
        out.i32(e.date.days());
        out.u8(static_cast<std::uint8_t>(e.source));
        out.u8(static_cast<std::uint8_t>(e.outcome));
        write_command(out, e.command);
    }
    out.u64(checksum(out.data()));
    return out.take();
}

core::Result<CommandLog, core::Error> CommandLog::deserialize(std::span<const std::uint8_t> bytes) {
    using R = core::Result<CommandLog, core::Error>;
    if (bytes.size() < kMagic.size() + 2 + 4 + 8) {
        return R::err(format_error("command log is too short"));
    }

    // Integrity first: the last 8 bytes are a checksum of everything before them.
    const std::span<const std::uint8_t> body = bytes.first(bytes.size() - 8);
    core::ByteReader tail(bytes.last(8));
    if (tail.u64() != checksum(body)) {
        return R::err(format_error("command log checksum mismatch"));
    }

    core::ByteReader in(body);
    const std::span<const std::uint8_t> magic = in.bytes(kMagic.size());
    if (!in.ok() || !std::equal(magic.begin(), magic.end(), kMagic.begin())) {
        return R::err(format_error("not a command log (bad magic)"));
    }
    if (in.u16() != kFormatVersion) {
        return R::err(format_error("unsupported command log version"));
    }
    const std::uint32_t count = in.u32();

    CommandLog log;
    for (std::uint32_t i = 0; i < count; ++i) {
        LoggedCommand entry;
        entry.date = Date::from_days(in.i32());
        const std::uint8_t source = in.u8();
        const std::uint8_t outcome = in.u8();
        if (!in.ok() || source > 1 || outcome > static_cast<std::uint8_t>(Rejection::InvalidState)) {
            return R::err(format_error("corrupt command log entry header"));
        }
        entry.source = static_cast<CommandSource>(source);
        entry.outcome = static_cast<Rejection>(outcome);
        if (!read_command(in, entry.command)) {
            return R::err(format_error("corrupt or unknown command in log"));
        }
        log.append(entry);
    }
    if (!in.at_end()) {
        return R::err(format_error("trailing bytes in command log"));
    }
    return R::ok(std::move(log));
}

}  // namespace pat::sim
