#include "pat/sim/ai/budget.hpp"

#include "pat/sim/command.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>

namespace pat::sim::ai {
Attention
pass_attention(const World& world, const Agent& row, const AiRules& rules, std::uint16_t already_spent) {
    const auto& ap = rules.attention;
    const auto size = static_cast<std::int64_t>(world.members_of(row.dynasty).size() +
                                                world.court_servant_count(row.dynasty));
    const auto head = world.dynasties().head[row.dynasty.value()];
    std::int64_t skills = 0;
    if (head.valid() && world.is_alive(head)) {
        const auto& values = world.characters().skills[head.value()];
        skills = static_cast<std::int64_t>(values[static_cast<std::size_t>(Skill::Diplomacy)].raw()) +
                 values[static_cast<std::size_t>(Skill::Stewardship)].raw();
    }
    const auto base =
        ap.base + size / ap.court_divisor + skills / core::Fixed32::from_int(1).raw() / ap.skill_divisor;
    const auto& difficulty = rules.difficulty[static_cast<std::size_t>(world.ai().meta.difficulty) - 1];
    const auto refill =
        std::clamp<std::int64_t>(base, ap.min_refill, ap.max_refill) * difficulty.ap_mult_pm / 1000;
    const Date today = world.today();
    const auto month = Date::from_ymd(today.year(), today.month(), 1);
    const auto elapsed = row.ap_month == kNoDate ? 1
                                                 : 12 * (today.year() - row.ap_month.year()) + today.month() -
                                                       row.ap_month.month();
    const auto stock = std::min(refill * ap.cap_mult, row.ap + refill * elapsed);
    const auto limit = std::max<std::int64_t>(ap.pass_min, (stock + already_spent) / ap.pass_divisor);
    const auto remaining = std::clamp<std::int64_t>(limit - already_spent, 0, stock);
    return {month, static_cast<std::uint16_t>(stock), static_cast<std::uint16_t>(remaining)};
}

std::uint16_t attention_cost(const CommandCostsRules& costs, CommandType type) noexcept {
    switch (type) {
        case CommandType::SendMarriageEnvoy:
            return static_cast<std::uint16_t>(costs.send_marriage_envoy);
        case CommandType::Betroth:
            return static_cast<std::uint16_t>(costs.betroth);
        case CommandType::SetHeir:
            return static_cast<std::uint16_t>(costs.set_heir);
        case CommandType::SetEducation:
            return static_cast<std::uint16_t>(costs.set_education);
        case CommandType::PetitionForOffice:
            return static_cast<std::uint16_t>(costs.petition_for_office);
        case CommandType::GiftToEmperor:
            return static_cast<std::uint16_t>(costs.gift_to_emperor);
        case CommandType::HireServant:
            return static_cast<std::uint16_t>(costs.hire_servant);
        case CommandType::FireServant:
            return static_cast<std::uint16_t>(costs.fire_servant);
        case CommandType::AssignOffice:
            return static_cast<std::uint16_t>(costs.assign_office);
        case CommandType::StartPlot:
            return static_cast<std::uint16_t>(costs.start_plot);
        case CommandType::JoinPlot:
            return static_cast<std::uint16_t>(costs.join_plot);
        case CommandType::ContributeToPlot:
            return static_cast<std::uint16_t>(costs.contribute_to_plot);
        case CommandType::LeavePlot:
            return static_cast<std::uint16_t>(costs.leave_plot);
        case CommandType::Denounce:
            return static_cast<std::uint16_t>(costs.denounce);
        case CommandType::PressClaim:
            return static_cast<std::uint16_t>(costs.press_claim);
        case CommandType::SupportClaim:
            return static_cast<std::uint16_t>(costs.support_claim);
        case CommandType::SetTaxPolicy:
            return static_cast<std::uint16_t>(costs.set_tax_policy);
        case CommandType::SetRecruitPolicy:
            return static_cast<std::uint16_t>(costs.set_recruit_policy);
        case CommandType::StartConstruction:
            return static_cast<std::uint16_t>(costs.start_construction);
        case CommandType::TakeLoan:
            return static_cast<std::uint16_t>(costs.take_loan);
        case CommandType::RepayLoan:
            return static_cast<std::uint16_t>(costs.repay_loan);
        case CommandType::AssignProvinceAdministrator:
            return static_cast<std::uint16_t>(costs.assign_province_administrator);
        case CommandType::RaiseArmy:
            return static_cast<std::uint16_t>(costs.raise_army);
        case CommandType::OrderMove:
            return static_cast<std::uint16_t>(costs.order_move);
        case CommandType::OrderSiege:
            return static_cast<std::uint16_t>(costs.order_siege);
        case CommandType::AssignToFront:
            return static_cast<std::uint16_t>(costs.assign_to_front);
        case CommandType::SetFaithStance:
            return static_cast<std::uint16_t>(costs.set_faith_stance);
        case CommandType::DonateToChurch:
            return static_cast<std::uint16_t>(costs.donate_to_church);
        case CommandType::RespondMarriage:
            return static_cast<std::uint16_t>(costs.respond_marriage);
        case CommandType::ChooseEventOption:
            return static_cast<std::uint16_t>(costs.choose_event_option);
        default:
            return 0;
    }
}
}  // namespace pat::sim::ai
