#pragma once

// One field list for both the strict .pd schema and the typed reader. Every integer is range
// checked before conversion to its destination type. The simulation owns the defaults.
#define PAT_SUCCESSION_INTEGER_FIELDS(X)                                                                     \
    X(reform, reform_cooldown_days, 0, 36500)                                                                \
    X(reform, reform_honor, 0, 10000)                                                                        \
    X(reform, reform_unity, 0, 100)                                                                          \
    X(reform, reform_first_opinion, 0, 200)                                                                  \
    X(reform, reform_other_opinion, 0, 200)                                                                  \
    X(reform, reform_max_losers, 0, 8)                                                                       \
    X(reform, appointment_skip_unity, 0, 100)                                                                \
    X(reform, appointment_skip_opinion, 0, 200)                                                              \
    X(reform, disown_unity, 0, 100)                                                                          \
    X(reform, disown_opinion, 0, 200)                                                                        \
    X(reform, disown_loyalty, 0, 200)                                                                        \
    X(reform, grant_loyalty, 0, 200)                                                                         \
    X(reform, revoked_grant_loyalty, 0, 200)                                                                 \
    X(reform, land_grant_income_permille, 0, 1000)                                                           \
    X(reform, unequal_partition_unity, 0, 100)                                                               \
    X(inheritance, female_head_honor, -10000, 0)                                                             \
    X(council, skills_weight_permille, 0, 10000)                                                             \
    X(council, age_weight_permille, 0, 10000)                                                                \
    X(council, age_years_cap, 0, 120)                                                                        \
    X(council, son_bonus, 0, 10000)                                                                          \
    X(council, daughter_bonus, 0, 10000)                                                                     \
    X(council, brother_bonus, 0, 10000)                                                                      \
    X(council, nephew_bonus, 0, 10000)                                                                       \
    X(council, opinion_weight_permille, 0, 10000)                                                            \
    X(council, loyalty_weight_permille, 0, 10000)                                                            \
    X(council, piety_weight_permille, 0, 10000)                                                              \
    X(council, legitimized_penalty, 0, 10000)                                                                \
    X(council, female_penalty, 0, 10000)                                                                     \
    X(council, council_clear_margin, 0, 10000)                                                               \
    X(dispute, support_loyalty_weight_permille, 0, 10000)                                                    \
    X(dispute, dispute_support_threshold, -10000, 10000)                                                     \
    X(dispute, dispute_margin, 0, 10000)                                                                     \
    X(dispute, lawful_bonus, 0, 10000)                                                                       \
    X(dispute, appointment_bonus, 0, 10000)                                                                  \
    X(dispute, dispute_days, 1, 36500)                                                                       \
    X(dispute, dispute_monthly_unity, 0, 100)                                                                \
    X(dispute, dispute_resolution_unity, 0, 100)                                                             \
    X(dispute, dispute_loser_opinion, 0, 200)                                                                \
    X(dispute, dispute_loser_loyalty, 0, 200)                                                                \
    X(dispute, imperial_intervention_permille, 0, 1000)                                                      \
    X(regency, regency_base_permille, 0, 1000)                                                               \
    X(regency, regency_divisor, 1, 1000000)                                                                  \
    X(regency, regency_unity_weight, 0, 10000)                                                               \
    X(regency, regency_cap, 0, 1000)                                                                         \
    X(regency, usurpation_unity, 0, 100)                                                                     \
    X(regency, usurpation_honor, 0, 10000)                                                                   \
    X(regency, usurpation_opinion, 0, 200)                                                                   \
    X(regency, dismiss_support_threshold, -10000, 10000)                                                     \
    X(regency, dismiss_risk_threshold, 0, 1000)                                                              \
    X(regency, dismiss_opinion_weight_permille, 0, 10000)                                                    \
    X(regency, dismiss_loyalty_weight_permille, 0, 10000)                                                    \
    X(regency, dismiss_unity, 0, 100)                                                                        \
    X(regency, dismiss_honor, 0, 10000)                                                                      \
    X(regency, dismiss_opinion, 0, 200)
