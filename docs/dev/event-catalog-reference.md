<!-- GENERATED FILE. Do not edit by hand: run `schemadoc --catalog --write docs/dev/event-catalog-reference.md` (source of truth: the registrations in src/sim/events/catalog_*.cpp). -->

# Справочник каталога движка событий

> **Файл сгенерирован, не редактируйте его вручную:** `schemadoc --catalog --write docs/dev/event-catalog-reference.md`. `ctest` (`schemadoc_catalog_check`) сравнивает файл с выводом генератора. Спецификация и правила нумерации — [event-engine.md](event-engine.md) §8; язык правил — §6.

Столбцы: **Код** — стабильный числовой код записи (не меняется и не переиспользуется); **Области** — где запись допустима без перехода; **Аргументы** — подписи аргументов в блоке `имя = { аргумент = … }` (главный аргумент можно писать как `имя = значение`); **Ключи тултипа** — шаблоны на русском в `data/loc/ru/events/` (`.not` — предикат с `= no`, `.fail` — причина недоступности варианта); **Пример** — запись в файле события. Запись с пометкой «заглушка» уже допустима в файлах событий, но система за ней ещё не создана: вычислитель отвечает «нет данных» (значение 0).

## Предикаты (триггеры) (49)

| Код | Имя | Области | Аргументы | Ключи тултипа | Пример | Примечание |
|---:|---|---|---|---|---|---|
| 1001 | `is_adult` | character | — | `tooltip.trigger.is_adult`, `tooltip.trigger.is_adult.not`, `tooltip.trigger.is_adult.fail` | `is_adult = yes` | — |
| 1002 | `is_female` | character | — | `tooltip.trigger.is_female`, `tooltip.trigger.is_female.not`, `tooltip.trigger.is_female.fail` | `is_female = no` | — |
| 1003 | `is_married` | character | — | `tooltip.trigger.is_married`, `tooltip.trigger.is_married.not`, `tooltip.trigger.is_married.fail` | `is_married = yes` | — |
| 1004 | `is_pregnant` | character | — | `tooltip.trigger.is_pregnant`, `tooltip.trigger.is_pregnant.not`, `tooltip.trigger.is_pregnant.fail` | `is_pregnant = yes` | — |
| 1005 | `is_head_of_dynasty` | character | — | `tooltip.trigger.is_head_of_dynasty`, `tooltip.trigger.is_head_of_dynasty.not`, `tooltip.trigger.is_head_of_dynasty.fail` | `is_head_of_dynasty = yes` | — |
| 1006 | `is_heir` | character | — | `tooltip.trigger.is_heir`, `tooltip.trigger.is_heir.not`, `tooltip.trigger.is_heir.fail` | `is_heir = yes` | — |
| 1007 | `is_tonsured` | character | — | `tooltip.trigger.is_tonsured`, `tooltip.trigger.is_tonsured.not`, `tooltip.trigger.is_tonsured.fail` | `is_tonsured = no` | — |
| 1008 | `is_widowed` | character | — | `tooltip.trigger.is_widowed`, `tooltip.trigger.is_widowed.not`, `tooltip.trigger.is_widowed.fail` | `is_widowed = yes` | — |
| 1009 | `has_trait` | character | `trait`: ссылка `trait:` | `tooltip.trigger.has_trait`, `tooltip.trigger.has_trait.not`, `tooltip.trigger.has_trait.fail` | `has_trait = greedy` | — |
| 1010 | `has_education` | character | `focus`: stewardship \| diplomacy \| martial \| intrigue \| learning | `tooltip.trigger.has_education`, `tooltip.trigger.has_education.not`, `tooltip.trigger.has_education.fail` | `has_education = martial` | — |
| 1011 | `same_dynasty` | character, dynasty | `target`: область | `tooltip.trigger.same_dynasty`, `tooltip.trigger.same_dynasty.not`, `tooltip.trigger.same_dynasty.fail` | `same_dynasty = scope:rival` | — |
| 1012 | `is_alive` | character | — | `tooltip.trigger.is_alive`, `tooltip.trigger.is_alive.not`, `tooltip.trigger.is_alive.fail` | `is_alive = yes` | — |
| 1013 | `has_living_child` | character | — | `tooltip.trigger.has_living_child`, `tooltip.trigger.has_living_child.not`, `tooltip.trigger.has_living_child.fail` | `has_living_child = yes` | — |
| 1014 | `is_regent` | character | — | `tooltip.trigger.is_regent`, `tooltip.trigger.is_regent.not`, `tooltip.trigger.is_regent.fail` | `is_regent = yes` | — |
| 1015 | `is_betrothed` | character | — | `tooltip.trigger.is_betrothed`, `tooltip.trigger.is_betrothed.not`, `tooltip.trigger.is_betrothed.fail` | `is_betrothed = yes` | — |
| 1016 | `is_disowned` | character | — | `tooltip.trigger.is_disowned`, `tooltip.trigger.is_disowned.not`, `tooltip.trigger.is_disowned.fail` | `is_disowned = no` | — |
| 1017 | `can_inherit_dynasty` | character | — | `tooltip.trigger.can_inherit_dynasty`, `tooltip.trigger.can_inherit_dynasty.not`, `tooltip.trigger.can_inherit_dynasty.fail` | `can_inherit_dynasty = yes` | — |
| 1035 | `has_succession_law` | dynasty | `law`: majorat \| minorat \| partition \| family_council \| appointment | `tooltip.trigger.has_succession_law`, `tooltip.trigger.has_succession_law.not`, `tooltip.trigger.has_succession_law.fail` | `has_succession_law = majorat` | — |
| 1101 | `has_flag` | любая | `flag`: имя | `tooltip.trigger.has_flag`, `tooltip.trigger.has_flag.not`, `tooltip.trigger.has_flag.fail` | `has_flag = hushed_theft` | — |
| 1102 | `has_global_flag` | любая | `flag`: имя | `tooltip.trigger.has_global_flag`, `tooltip.trigger.has_global_flag.not`, `tooltip.trigger.has_global_flag.fail` | `has_global_flag = poltava_won` | — |
| 1103 | `has_modifier` | любая | `modifier`: имя (event_modifier) | `tooltip.trigger.has_modifier`, `tooltip.trigger.has_modifier.not`, `tooltip.trigger.has_modifier.fail` | `has_modifier = estate_audit` | — |
| 1104 | `has_fired` | любая | `name`: имя | `tooltip.trigger.has_fired`, `tooltip.trigger.has_fired.not`, `tooltip.trigger.has_fired.fail` | `has_fired = theft_found` | — |
| 1108 | `random_chance` | любая | `percent`: число | `tooltip.trigger.random_chance`, `tooltip.trigger.random_chance.not`, `tooltip.trigger.random_chance.fail` | `random_chance = 12.5` | — |
| 1117 | `has_building` | province | `building`: ссылка `building:` | `tooltip.trigger.has_building`, `tooltip.trigger.has_building.not`, `tooltip.trigger.has_building.fail` | `has_building = mill` | — |
| 1120 | `is_player_controlled` | character, dynasty, province | — | `tooltip.trigger.is_player_controlled`, `tooltip.trigger.is_player_controlled.not`, `tooltip.trigger.is_player_controlled.fail` | `is_player_controlled = no` | — |
| 1121 | `has_cooldown` | любая | `name`: имя | `tooltip.trigger.has_cooldown`, `tooltip.trigger.has_cooldown.not`, `tooltip.trigger.has_cooldown.fail` | `has_cooldown = theft_found` | — |
| 1125 | `has_quota` | dynasty | `kind`: any \| money \| recruits (необяз.) | `tooltip.trigger.has_quota`, `tooltip.trigger.has_quota.not`, `tooltip.trigger.has_quota.fail` | `has_quota = recruits` | — |
| 1200 | `has_office` | character | `type`: ссылка `office:` (необяз.) | `tooltip.trigger.has_office`, `tooltip.trigger.has_office.not`, `tooltip.trigger.has_office.fail` | `has_office = governor` | — |
| 1253 | `in_truce` | character | `target`: область character | `tooltip.trigger.in_truce`, `tooltip.trigger.in_truce.not`, `tooltip.trigger.in_truce.fail` | `in_truce = scope:rival` | — |
| 1263 | `can_afford_influence` | dynasty | `value`: число | `tooltip.trigger.can_afford_influence`, `tooltip.trigger.can_afford_influence.not`, `tooltip.trigger.can_afford_influence.fail` | `can_afford_influence = 2` | — |
| 1274 | `throne_vacant` | realm | — | `tooltip.trigger.throne_vacant`, `tooltip.trigger.throne_vacant.not`, `tooltip.trigger.throne_vacant.fail` | `throne_vacant = yes` | — |
| 1275 | `is_emperor` | character | — | `tooltip.trigger.is_emperor`, `tooltip.trigger.is_emperor.not`, `tooltip.trigger.is_emperor.fail` | `is_emperor = yes` | — |
| 1276 | `holds_throne` | dynasty | — | `tooltip.trigger.holds_throne`, `tooltip.trigger.holds_throne.not`, `tooltip.trigger.holds_throne.fail` | `holds_throne = yes` | — |
| 1278 | `has_claim` | character | — | `tooltip.trigger.has_claim`, `tooltip.trigger.has_claim.not`, `tooltip.trigger.has_claim.fail` | `has_claim = yes` | — |
| 1280 | `in_plot` | character, dynasty | — | `tooltip.trigger.in_plot`, `tooltip.trigger.in_plot.not`, `tooltip.trigger.in_plot.fail` | `in_plot = yes` | — |
| 1282 | `plot_known` | dynasty | — | `tooltip.trigger.plot_known`, `tooltip.trigger.plot_known.not`, `tooltip.trigger.plot_known.fail` | `plot_known = yes` | — |
| 1322 | `has_rebels` | province | — | `tooltip.trigger.has_rebels`, `tooltip.trigger.has_rebels.not`, `tooltip.trigger.has_rebels.fail` | `has_rebels = yes` | — |
| 1325 | `fortress_held_by_rebels` | province | — | `tooltip.trigger.fortress_held_by_rebels`, `tooltip.trigger.fortress_held_by_rebels.not`, `tooltip.trigger.fortress_held_by_rebels.fail` | `fortress_held_by_rebels = yes` | — |
| 1326 | `under_siege` | province | — | `tooltip.trigger.under_siege`, `tooltip.trigger.under_siege.not`, `tooltip.trigger.under_siege.fail` | `under_siege = yes` | — |
| 1335 | `commands_army` | character | — | `tooltip.trigger.commands_army`, `tooltip.trigger.commands_army.not`, `tooltip.trigger.commands_army.fail` | `commands_army = yes` | — |
| 1350 | `has_ai_archetype` | dynasty | `archetype`: ambitious \| loyalist \| steward \| schemer \| acquisitive \| pious \| warrior \| reformer | `tooltip.trigger.has_ai_archetype`, `tooltip.trigger.has_ai_archetype.not`, `tooltip.trigger.has_ai_archetype.fail` | `has_ai_archetype = ambitious` | — |
| 1351 | `has_ai_goal` | dynasty | `goal`: gain_office \| secure_line \| grow_wealth \| gain_favor \| protect_self \| prepare_plot \| keep_order | `tooltip.trigger.has_ai_goal`, `tooltip.trigger.has_ai_goal.not`, `tooltip.trigger.has_ai_goal.fail` | `has_ai_goal = gain_office` | — |
| 1354 | `is_ai_agent` | dynasty | — | `tooltip.trigger.is_ai_agent`, `tooltip.trigger.is_ai_agent.not`, `tooltip.trigger.is_ai_agent.fail` | `is_ai_agent = yes` | — |
| 1357 | `ai_committed_to` | dynasty | `goal`: gain_office \| secure_line \| grow_wealth \| gain_favor \| protect_self \| prepare_plot \| keep_order | `tooltip.trigger.ai_committed_to`, `tooltip.trigger.ai_committed_to.not`, `tooltip.trigger.ai_committed_to.fail` | `ai_committed_to = secure_line` | — |
| 1358 | `ai_may_propose_to_player` | realm | — | `tooltip.trigger.ai_may_propose_to_player`, `tooltip.trigger.ai_may_propose_to_player.not`, `tooltip.trigger.ai_may_propose_to_player.fail` | `ai_may_propose_to_player = yes` | — |
| 1401 | `has_faith` | character, dynasty | `faith`: orthodox \| old_believers | `tooltip.trigger.has_faith`, `tooltip.trigger.has_faith.not`, `tooltip.trigger.has_faith.fail` | `has_faith = orthodox` | — |
| 1403 | `in_faith_transition` | dynasty | — | `tooltip.trigger.in_faith_transition`, `tooltip.trigger.in_faith_transition.not`, `tooltip.trigger.in_faith_transition.fail` | `in_faith_transition = yes` | — |
| 1406 | `dominant_faith` | province | `faith`: orthodox \| old_believers | `tooltip.trigger.dominant_faith`, `tooltip.trigger.dominant_faith.not`, `tooltip.trigger.dominant_faith.fail` | `dominant_faith = orthodox` | — |
| 1419 | `is_old_believer` | character, dynasty | — | `tooltip.trigger.is_old_believer`, `tooltip.trigger.is_old_believer.not`, `tooltip.trigger.is_old_believer.fail` | `is_old_believer = yes` | — |

## Значения (90)

| Код | Имя | Области | Аргументы | Ключи тултипа | Пример | Примечание |
|---:|---|---|---|---|---|---|
| 1021 | `age` | character | — | `tooltip.trigger.age`, `tooltip.trigger.age.fail` | `age >= 16` | — |
| 1022 | `skill` | character | вид: stewardship \| diplomacy \| martial \| intrigue \| learning | `tooltip.trigger.skill`, `tooltip.trigger.skill.fail` | `skill.martial >= 8` | — |
| 1023 | `health` | character | — | `tooltip.trigger.health`, `tooltip.trigger.health.fail` | `health < 30` | — |
| 1024 | `stress` | character | — | `tooltip.trigger.stress`, `tooltip.trigger.stress.fail` | `stress >= 60` | — |
| 1025 | `piety` | character | — | `tooltip.trigger.piety`, `tooltip.trigger.piety.fail` | `piety >= 50` | — |
| 1026 | `opinion_of` | character | `target`: область character | `tooltip.trigger.opinion_of`, `tooltip.trigger.opinion_of.fail` | `opinion_of = { target = scope:governor  value >= 10 }` | — |
| 1027 | `kinship_degree` | character | `target`: область character | `tooltip.trigger.kinship_degree`, `tooltip.trigger.kinship_degree.fail` | `kinship_degree = { target = scope:rival  value <= 3 }` | — |
| 1028 | `fertility` | character | — | `tooltip.trigger.fertility`, `tooltip.trigger.fertility.fail` | `fertility >= 40` | — |
| 1029 | `ambition` | character | — | `tooltip.trigger.ambition`, `tooltip.trigger.ambition.fail` | `ambition >= 30` | — |
| 1030 | `loyalty_head` | character | — | `tooltip.trigger.loyalty_head`, `tooltip.trigger.loyalty_head.fail` | `loyalty_head < 0` | — |
| 1031 | `honor` | dynasty | — | `tooltip.trigger.honor`, `tooltip.trigger.honor.fail` | `honor >= 30` | — |
| 1032 | `unity` | dynasty | — | `tooltip.trigger.unity`, `tooltip.trigger.unity.fail` | `unity < 40` | — |
| 1033 | `prestige` | dynasty | — | `tooltip.trigger.prestige`, `tooltip.trigger.prestige.fail` | `prestige >= 50` | — |
| 1034 | `treasury` | dynasty | — | `tooltip.trigger.treasury`, `tooltip.trigger.treasury.fail` | `treasury >= 500` | — |
| 1036 | `child_count` | character | — | `tooltip.trigger.child_count`, `tooltip.trigger.child_count.fail` | `child_count >= 3` | — |
| 1105 | `chain_step` | любая | `chain`: имя | `tooltip.trigger.chain_step`, `tooltip.trigger.chain_step.fail` | `chain_step = { chain = theft_story  value >= 2 }` | — |
| 1106 | `variable` | любая | `name`: имя | `tooltip.trigger.variable`, `tooltip.trigger.variable.fail` | `variable.debt_count >= 3` | — |
| 1107 | `global_variable` | любая | `name`: имя | `tooltip.trigger.global_variable`, `tooltip.trigger.global_variable.fail` | `global_variable.levy_year >= 1` | — |
| 1109 | `current_year` | любая | — | `tooltip.trigger.current_year`, `tooltip.trigger.current_year.fail` | `current_year >= 1709` | — |
| 1110 | `current_month` | любая | — | `tooltip.trigger.current_month`, `tooltip.trigger.current_month.fail` | `current_month <= 3` | — |
| 1111 | `date` | любая | — | `tooltip.trigger.date`, `tooltip.trigger.date.fail` | `date >= 1703.05.16` | — |
| 1112 | `unrest` | province | — | `tooltip.trigger.unrest`, `tooltip.trigger.unrest.fail` | `unrest >= 40` | — |
| 1113 | `control` | province | — | `tooltip.trigger.control`, `tooltip.trigger.control.fail` | `control < 30` | — |
| 1114 | `corruption` | province | — | `tooltip.trigger.corruption`, `tooltip.trigger.corruption.fail` | `corruption > 0.25` | — |
| 1115 | `population` | province | — | `tooltip.trigger.population`, `tooltip.trigger.population.fail` | `population >= 50000` | — |
| 1116 | `recruit_pool` | province | — | `tooltip.trigger.recruit_pool`, `tooltip.trigger.recruit_pool.fail` | `recruit_pool >= 500` | — |
| 1118 | `unrest_state` | province | — | `tooltip.trigger.unrest_state`, `tooltip.trigger.unrest_state.fail` | `unrest_state >= 2` | — |
| 1119 | `development` | province | — | `tooltip.trigger.development`, `tooltip.trigger.development.fail` | `development >= 3` | — |
| 1122 | `group_size` | province | вид: nobility \| clergy \| townsfolk \| peasants \| cossacks \| natives | `tooltip.trigger.group_size`, `tooltip.trigger.group_size.fail` | `group_size.peasants >= 20000` | — |
| 1123 | `group_mood` | province | вид: nobility \| clergy \| townsfolk \| peasants \| cossacks \| natives | `tooltip.trigger.group_mood`, `tooltip.trigger.group_mood.fail` | `group_mood.nobility < -20` | — |
| 1124 | `debt` | dynasty | — | `tooltip.trigger.debt`, `tooltip.trigger.debt.fail` | `debt > 1000` | — |
| 1205 | `favor` | dynasty | — | `tooltip.trigger.favor`, `tooltip.trigger.favor.fail` | `favor >= 60` | — |
| 1250 | `feud_level` | character | `target`: область character | `tooltip.trigger.feud_level`, `tooltip.trigger.feud_level.fail` | `feud_level = { target = scope:rival  value >= 2 }` | — |
| 1251 | `feud_effective_level` | character | `target`: область character | `tooltip.trigger.feud_effective_level`, `tooltip.trigger.feud_effective_level.fail` | `feud_effective_level = { target = scope:rival  value >= 2 }` | — |
| 1252 | `house_conflicts` | dynasty | — | `tooltip.trigger.house_conflicts`, `tooltip.trigger.house_conflicts.fail` | `house_conflicts >= 2` | — |
| 1260 | `influence` | dynasty | — | `tooltip.trigger.influence`, `tooltip.trigger.influence.fail` | `influence >= 2` | — |
| 1261 | `influence_cap` | dynasty | — | `tooltip.trigger.influence_cap`, `tooltip.trigger.influence_cap.fail` | `influence_cap >= 60` | — |
| 1262 | `influence_income` | dynasty | — | `tooltip.trigger.influence_income`, `tooltip.trigger.influence_income.fail` | `influence_income >= 1` | — |
| 1270 | `stability` | realm | — | `tooltip.trigger.stability`, `tooltip.trigger.stability.fail` | `stability < 55` | — |
| 1271 | `stability_component` | realm | вид: fiscal \| war \| recruit \| mood \| court \| church \| clarity \| authority | `tooltip.trigger.stability_component`, `tooltip.trigger.stability_component.fail` | `stability_component.court <= -2` | — |
| 1272 | `crisis_phase` | realm | — | `tooltip.trigger.crisis_phase`, `tooltip.trigger.crisis_phase.fail` | `crisis_phase >= 2` | — |
| 1273 | `emperor_health_stage` | realm | — | `tooltip.trigger.emperor_health_stage`, `tooltip.trigger.emperor_health_stage.fail` | `emperor_health_stage = 2` | — |
| 1277 | `claim_strength` | character | — | `tooltip.trigger.claim_strength`, `tooltip.trigger.claim_strength.fail` | `claim_strength >= 35` | — |
| 1279 | `suspicion` | dynasty | — | `tooltip.trigger.suspicion`, `tooltip.trigger.suspicion.fail` | `suspicion >= 60` | — |
| 1281 | `plot_strength` | dynasty | — | `tooltip.trigger.plot_strength`, `tooltip.trigger.plot_strength.fail` | `plot_strength >= 50` | — |
| 1283 | `guard_control` | realm | — | `tooltip.trigger.guard_control`, `tooltip.trigger.guard_control.fail` | `guard_control >= 50` | — |
| 1284 | `emperor_authority` | realm | — | `tooltip.trigger.emperor_authority`, `tooltip.trigger.emperor_authority.fail` | `emperor_authority < 40` | — |
| 1285 | `stance` | dynasty | — | `tooltip.trigger.stance`, `tooltip.trigger.stance.fail` | `stance = 3` | — |
| 1286 | `interregnum_days_left` | realm | — | `tooltip.trigger.interregnum_days_left`, `tooltip.trigger.interregnum_days_left.fail` | `interregnum_days_left <= 10` | — |
| 1320 | `armies_in_province` | province | — | `tooltip.trigger.armies_in_province`, `tooltip.trigger.armies_in_province.fail` | `armies_in_province >= 2` | — |
| 1321 | `troops_in_province` | province | `owner`: crown \| dynasty \| rebels \| any | `tooltip.trigger.troops_in_province`, `tooltip.trigger.troops_in_province.fail` | `troops_in_province = { owner = crown value >= 1000 }` | — |
| 1323 | `rebel_strength` | province | — | `tooltip.trigger.rebel_strength`, `tooltip.trigger.rebel_strength.fail` | `rebel_strength >= 1000` | — |
| 1324 | `fortress_level` | province | — | `tooltip.trigger.fortress_level`, `tooltip.trigger.fortress_level.fail` | `fortress_level >= 1` | — |
| 1327 | `terrain` | province | — | `tooltip.trigger.terrain`, `tooltip.trigger.terrain.fail` | `terrain = 3` | — |
| 1328 | `days_since_battle` | province | — | `tooltip.trigger.days_since_battle`, `tooltip.trigger.days_since_battle.fail` | `days_since_battle <= 30` | — |
| 1329 | `dynasty_troops` | dynasty | — | `tooltip.trigger.dynasty_troops`, `tooltip.trigger.dynasty_troops.fail` | `dynasty_troops >= 1000` | — |
| 1330 | `dynasty_armies` | dynasty | — | `tooltip.trigger.dynasty_armies`, `tooltip.trigger.dynasty_armies.fail` | `dynasty_armies >= 1` | — |
| 1331 | `army_morale_min` | dynasty | — | `tooltip.trigger.army_morale_min`, `tooltip.trigger.army_morale_min.fail` | `army_morale_min >= 60` | — |
| 1332 | `army_arrears` | dynasty | — | `tooltip.trigger.army_arrears`, `tooltip.trigger.army_arrears.fail` | `army_arrears >= 2` | — |
| 1333 | `front_contingent` | dynasty | — | `tooltip.trigger.front_contingent`, `tooltip.trigger.front_contingent.fail` | `front_contingent >= 1000` | — |
| 1334 | `manpower_reserve` | dynasty | — | `tooltip.trigger.manpower_reserve`, `tooltip.trigger.manpower_reserve.fail` | `manpower_reserve >= 1000` | — |
| 1336 | `commander_army_size` | character | — | `tooltip.trigger.commander_army_size`, `tooltip.trigger.commander_army_size.fail` | `commander_army_size >= 1000` | — |
| 1337 | `commander_victories` | character | — | `tooltip.trigger.commander_victories`, `tooltip.trigger.commander_victories.fail` | `commander_victories >= 1` | — |
| 1338 | `front_state` | realm | — | `tooltip.trigger.front_state`, `tooltip.trigger.front_state.fail` | `front_state = 3` | — |
| 1339 | `front_pressure` | realm | — | `tooltip.trigger.front_pressure`, `tooltip.trigger.front_pressure.fail` | `front_pressure >= 80` | — |
| 1340 | `front_fatigue` | realm | — | `tooltip.trigger.front_fatigue`, `tooltip.trigger.front_fatigue.fail` | `front_fatigue >= 50` | — |
| 1341 | `front_enemy` | realm | — | `tooltip.trigger.front_enemy`, `tooltip.trigger.front_enemy.fail` | `front_enemy >= 50` | — |
| 1342 | `guard_size` | realm | — | `tooltip.trigger.guard_size`, `tooltip.trigger.guard_size.fail` | `guard_size >= 2000` | — |
| 1343 | `guard_morale` | realm | — | `tooltip.trigger.guard_morale`, `tooltip.trigger.guard_morale.fail` | `guard_morale >= 70` | — |
| 1344 | `crown_manpower` | realm | — | `tooltip.trigger.crown_manpower`, `tooltip.trigger.crown_manpower.fail` | `crown_manpower >= 1000` | — |
| 1352 | `ai_goal_utility` | dynasty | вид: gain_office \| secure_line \| grow_wealth \| gain_favor \| protect_self \| prepare_plot \| keep_order | `tooltip.trigger.ai_goal_utility`, `tooltip.trigger.ai_goal_utility.fail` | `ai_goal_utility.gain_office >= 200` | — |
| 1353 | `ai_tier` | dynasty | — | `tooltip.trigger.ai_tier`, `tooltip.trigger.ai_tier.fail` | `ai_tier = 1` | — |
| 1355 | `ai_attention` | dynasty | — | `tooltip.trigger.ai_attention`, `tooltip.trigger.ai_attention.fail` | `ai_attention >= 3` | — |
| 1356 | `ai_difficulty` | realm | — | `tooltip.trigger.ai_difficulty`, `tooltip.trigger.ai_difficulty.fail` | `ai_difficulty = 2` | — |
| 1400 | `faith_stance` | dynasty | — | `tooltip.trigger.faith_stance`, `tooltip.trigger.faith_stance.fail` | `faith_stance = 1` | — |
| 1402 | `church_favor` | dynasty | — | `tooltip.trigger.church_favor`, `tooltip.trigger.church_favor.fail` | `church_favor >= 50` | — |
| 1404 | `faith_cooldown_months` | dynasty | — | `tooltip.trigger.faith_cooldown_months`, `tooltip.trigger.faith_cooldown_months.fail` | `faith_cooldown_months <= 12` | — |
| 1405 | `faith_share` | province | `faith`: orthodox \| old_believers | `tooltip.trigger.faith_share`, `tooltip.trigger.faith_share.fail` | `faith_share = { faith = old_believers value >= 500 }` | — |
| 1407 | `persecuted_share` | province | — | `tooltip.trigger.persecuted_share`, `tooltip.trigger.persecuted_share.fail` | `persecuted_share >= 100` | — |
| 1408 | `religious_conflict` | province | `group`: nobility \| clergy \| townsfolk \| peasants \| cossacks \| natives | `tooltip.trigger.religious_conflict`, `tooltip.trigger.religious_conflict.fail` | `religious_conflict = { group = peasants value >= 10 }` | — |
| 1409 | `church_authority` | realm | — | `tooltip.trigger.church_authority`, `tooltip.trigger.church_authority.fail` | `church_authority >= 50` | — |
| 1410 | `church_unity` | realm | — | `tooltip.trigger.church_unity`, `tooltip.trigger.church_unity.fail` | `church_unity >= 50` | — |
| 1411 | `church_dependence` | realm | — | `tooltip.trigger.church_dependence`, `tooltip.trigger.church_dependence.fail` | `church_dependence <= 50` | — |
| 1412 | `church_policy` | realm | — | `tooltip.trigger.church_policy`, `tooltip.trigger.church_policy.fail` | `church_policy = 1` | — |
| 1413 | `church_agenda` | realm | — | `tooltip.trigger.church_agenda`, `tooltip.trigger.church_agenda.fail` | `church_agenda = 1` | — |
| 1414 | `church_head_form` | realm | — | `tooltip.trigger.church_head_form`, `tooltip.trigger.church_head_form.fail` | `church_head_form = 1` | — |
| 1415 | `church_council_stage` | realm | — | `tooltip.trigger.church_council_stage`, `tooltip.trigger.church_council_stage.fail` | `church_council_stage = 0` | — |
| 1416 | `church_blessing` | character | — | `tooltip.trigger.church_blessing`, `tooltip.trigger.church_blessing.fail` | `church_blessing >= 20` | — |
| 1417 | `church_conflict` | realm | — | `tooltip.trigger.church_conflict`, `tooltip.trigger.church_conflict.fail` | `church_conflict >= 10` | — |
| 1418 | `emperor_church_consent` | realm | `form`: locum \| patriarch \| synod | `tooltip.trigger.emperor_church_consent`, `tooltip.trigger.emperor_church_consent.fail` | `emperor_church_consent = { form = patriarch value >= 500 }` | — |

## Эффекты (69)

| Код | Имя | Области | Аргументы | Ключи тултипа | Пример | Примечание |
|---:|---|---|---|---|---|---|
| 2001 | `change_honor` | dynasty | `value`: число | `tooltip.effect.change_honor` | `change_honor = -5` | — |
| 2002 | `change_unity` | dynasty | `value`: число | `tooltip.effect.change_unity` | `change_unity = 2.5` | — |
| 2003 | `change_prestige` | dynasty | `value`: число | `tooltip.effect.change_prestige` | `change_prestige = 10` | — |
| 2004 | `change_opinion` | character | `target`: область character; `value`: число; `reason`: число (необяз.) | `tooltip.effect.change_opinion` | `change_opinion = { target = scope:rival  value = -20 }` | — |
| 2005 | `add_trait` | character | `trait`: ссылка `trait:` | `tooltip.effect.add_trait` | `add_trait = greedy` | — |
| 2006 | `remove_trait` | character | `trait`: ссылка `trait:` | `tooltip.effect.remove_trait` | `remove_trait = greedy` | — |
| 2007 | `die` | character | `cause`: old_age \| illness \| childbirth \| war \| execution \| murder \| accident \| wounds \| grief | `tooltip.effect.die` | `die = illness` | — |
| 2008 | `plan_death` | character | `date`: дата (необяз.); `years`: число (необяз.) | `tooltip.effect.plan_death` | `plan_death = { years = 2 }` | — |
| 2009 | `set_education` | character | `focus`: stewardship \| diplomacy \| martial \| intrigue \| learning; `tutor`: область character (необяз.) | `tooltip.effect.set_education` | `set_education = { focus = martial  tutor = scope:tutor }` | — |
| 2010 | `conceive` | character | `father`: область character | `tooltip.effect.conceive` | `conceive = { father = scope:lover }` | — |
| 2011 | `create_person` | dynasty | `sex`: male \| female; `age`: число; `father`: область character (необяз.); `mother`: область character (необяз.) | `tooltip.effect.create_person` | `create_person = { sex = female  age = 16 }` | — |
| 2012 | `end_marriage` | character | `reason`: annulment \| tonsure | `tooltip.effect.end_marriage` | `end_marriage = annulment` | — |
| 2013 | `change_skill` | character | `skill`: stewardship \| diplomacy \| martial \| intrigue \| learning; `delta`: число | `tooltip.effect.change_skill` | `change_skill = { skill = martial  delta = 2 }` | — |
| 2014 | `change_health` | character | `delta`: число | `tooltip.effect.change_health` | `change_health = -10` | — |
| 2015 | `change_stress` | character | `delta`: число | `tooltip.effect.change_stress` | `change_stress = 15` | — |
| 2016 | `record_chronicle` | dynasty | `key`: имя; `a`: область character (необяз.); `b`: область character (необяз.) | `tooltip.effect.record_chronicle` | `record_chronicle = { key = chronicle.duel  a = root  b = scope:rival }` | — |
| 2017 | `betroth` | dynasty | `groom`: область character; `bride`: область character; `dowry`: число (необяз.); `dispensation`: yes/no (необяз.) | `tooltip.effect.betroth` | `betroth = { groom = scope:groom  bride = scope:bride  dowry = 300 }` | — |
| 2018 | `tonsure` | character | — | `tooltip.effect.tonsure` | `tonsure = yes` | — |
| 2019 | `set_heir` | dynasty | `heir`: область character | `tooltip.effect.set_heir` | `set_heir = scope:son` | — |
| 2020 | `disown` | character | — | `tooltip.effect.disown` | `disown = yes` | — |
| 2021 | `grant_land` | dynasty | `character`: область character; `province`: область province | `tooltip.effect.grant_land` | `grant_land = { character = scope:son  province = scope:estate }` | — |
| 2022 | `assign_regent` | dynasty | `regent`: область character; `kind`: mother \| guardian \| uncle \| council \| imperial | `tooltip.effect.assign_regent` | `assign_regent = { regent = scope:uncle  kind = uncle }` | заглушка до E8: «нет данных» |
| 2023 | `dismiss_regent` | dynasty | `reason`: majority \| dismissed \| regent_died | `tooltip.effect.dismiss_regent` | `dismiss_regent = dismissed` | заглушка до E8: «нет данных» |
| 2024 | `resolve_succession_dispute` | dynasty | `winner`: область character | `tooltip.effect.resolve_succession_dispute` | `resolve_succession_dispute = { winner = scope:claimant }` | заглушка до E8: «нет данных» |
| 2101 | `set_province_owner` | province | `owner`: область dynasty | `tooltip.effect.set_province_owner` | `set_province_owner = scope:rival_house` | — |
| 2102 | `assign_administrator` | province | `administrator`: область character (необяз.); `dismiss`: yes/no (необяз.) | `tooltip.effect.assign_administrator` | `assign_administrator = scope:steward` | — |
| 2103 | `change_unrest` | province | `value`: число | `tooltip.effect.change_unrest` | `change_unrest = 10` | — |
| 2104 | `change_control` | province | `value`: число | `tooltip.effect.change_control` | `change_control = -5` | — |
| 2105 | `change_group_mood` | province | `group`: nobility \| clergy \| townsfolk \| peasants \| cossacks \| natives; `delta`: число | `tooltip.effect.change_group_mood` | `change_group_mood = { group = peasants  delta = -8 }` | — |
| 2106 | `pay` | dynasty | `value`: число | `tooltip.effect.pay` | `pay = 120` | — |
| 2107 | `receive` | dynasty | `value`: число | `tooltip.effect.receive` | `receive = 50.5` | — |
| 2108 | `start_construction` | province | `building`: ссылка `building:` | `tooltip.effect.start_construction` | `start_construction = mill` | — |
| 2109 | `conscript` | province | `count`: число | `tooltip.effect.conscript` | `conscript = 200` | — |
| 2302 | `adjust_favor` | dynasty | `delta`: число; `service`: число (необяз.) | `tooltip.effect.adjust_favor` | `adjust_favor = { delta = 2.5 service = 1 }` | — |
| 2303 | `adjust_servant_loyalty` | dynasty | `role`: steward \| spy \| secretary \| guard; `delta`: число | `tooltip.effect.adjust_servant_loyalty` | `adjust_servant_loyalty = { role = spy delta = -10 }` | — |
| 2350 | `mediate_feud` | dynasty | `a`: область character; `b`: область character; `mode`: soften \| reconcile; `pay`: money \| influence | `tooltip.effect.mediate_feud` | `mediate_feud = { a = scope:a  b = scope:b  mode = soften  pay = money }` | — |
| 2351 | `gift_to_member` | dynasty | `recipient`: область character; `pay`: money \| influence; `amount`: число | `tooltip.effect.gift_to_member` | `gift_to_member = { recipient = scope:member  pay = money  amount = 1000 }` | — |
| 2352 | `adjust_influence` | dynasty | `value`: число | `tooltip.effect.adjust_influence` | `adjust_influence = -2` | — |
| 2360 | `adjust_suspicion` | dynasty | `delta`: число; `reason`: число (необяз.) | `tooltip.effect.adjust_suspicion` | `adjust_suspicion = { delta = -5 }` | — |
| 2361 | `adjust_realm` | realm | `input`: war_fatigue \| church_conflict \| external_pressure \| authority; `delta`: число | `tooltip.effect.adjust_realm` | `adjust_realm = { input = war_fatigue  delta = 2 }` | — |
| 2362 | `set_realm_flag` | realm | `flag`: emperor_away \| war_active; `value`: yes/no | `tooltip.effect.set_realm_flag` | `set_realm_flag = { flag = emperor_away  value = yes }` | — |
| 2363 | `adjust_guard_control` | realm | `shift`: число | `tooltip.effect.adjust_guard_control` | `adjust_guard_control = 5` | — |
| 2364 | `start_plot` | dynasty | `candidate`: область character; `organizer_char`: область character (необяз.) | `tooltip.effect.start_plot` | `start_plot = { candidate = scope:candidate }` | — |
| 2365 | `join_plot` | dynasty | `plot`: число; `character`: область character | `tooltip.effect.join_plot` | `join_plot = { plot = 1  character = scope:member }` | — |
| 2366 | `press_claim` | character | `basis`: blood \| appointed \| marriage \| force | `tooltip.effect.press_claim` | `press_claim = blood` | — |
| 2367 | `transfer_throne` | character | `to`: область character | `tooltip.effect.transfer_throne` | `transfer_throne = scope:candidate` | — |
| 2368 | `designate_heir` | dynasty | `heir`: область character | `tooltip.effect.designate_heir` | `designate_heir = scope:son` | — |
| 2410 | `spawn_insurgents` | province | `size`: число; `capture_fortress`: yes/no (необяз.) | `tooltip.effect.spawn_insurgents` | `spawn_insurgents = { size = 800 capture_fortress = yes }` | — |
| 2411 | `raise_troops` | dynasty, realm | `province`: область province; `branch`: infantry \| cavalry \| artillery \| irregular; `count`: число; `tag`: regular \| levy \| guard | `tooltip.effect.raise_troops` | `raise_troops = { province = scope:estate branch = infantry count = 1000 tag = regular }` | — |
| 2412 | `disband_troops` | province | `owner`: crown \| dynasty \| rebels \| any | `tooltip.effect.disband_troops` | `disband_troops = rebels` | — |
| 2413 | `adjust_army_morale` | dynasty, province | `delta`: число | `tooltip.effect.adjust_army_morale` | `adjust_army_morale = 5` | — |
| 2414 | `adjust_army_supply` | dynasty, province | `delta`: число | `tooltip.effect.adjust_army_supply` | `adjust_army_supply = -10` | — |
| 2415 | `kill_troops` | dynasty, province | `fraction_pm`: число | `tooltip.effect.kill_troops` | `kill_troops = 50` | — |
| 2416 | `set_front_state` | realm | `state`: peace \| tension \| war \| truce | `tooltip.effect.set_front_state` | `set_front_state = war` | — |
| 2417 | `adjust_front_pressure` | realm | `delta`: число | `tooltip.effect.adjust_front_pressure` | `adjust_front_pressure = 4` | — |
| 2418 | `adjust_front_enemy` | realm | `delta`: число | `tooltip.effect.adjust_front_enemy` | `adjust_front_enemy = -3` | — |
| 2419 | `set_fortress` | province | `level`: число; `holder`: owner \| rebels; `garrison`: число; `stores`: число | `tooltip.effect.set_fortress` | `set_fortress = { level = 2 holder = owner garrison = 500 stores = 60 }` | — |
| 2440 | `set_ai_tier` | dynasty | `tier`: число; `days`: число | `tooltip.effect.set_ai_tier` | `set_ai_tier = { tier = 1 days = 90 }` | — |
| 2441 | `add_ai_goal_bias` | dynasty | `goal`: gain_office \| secure_line \| grow_wealth \| gain_favor \| protect_self \| prepare_plot \| keep_order; `value`: число; `days`: число | `tooltip.effect.add_ai_goal_bias` | `add_ai_goal_bias = { goal = gain_office value = 200 days = 180 }` | — |
| 2442 | `set_ai_archetype` | dynasty | `archetype`: ambitious \| loyalist \| steward \| schemer \| acquisitive \| pious \| warrior \| reformer | `tooltip.effect.set_ai_archetype` | `set_ai_archetype = ambitious` | — |
| 2490 | `set_faith_stance` | dynasty | `stance`: support \| schism | `tooltip.effect.set_faith_stance` | `set_faith_stance = schism` | — |
| 2491 | `add_church_favor` | dynasty | `delta`: число | `tooltip.effect.add_church_favor` | `add_church_favor = 5` | — |
| 2492 | `adjust_church_state` | realm | `field`: authority \| unity \| dependence \| veto_heat; `delta`: число | `tooltip.effect.adjust_church_state` | `adjust_church_state = { field = authority delta = 3 }` | — |
| 2493 | `set_church_policy` | realm | `level`: tolerance \| normal \| persecution; `lock_months`: число | `tooltip.effect.set_church_policy` | `set_church_policy = { level = tolerance lock_months = 24 }` | — |
| 2494 | `add_faith_share` | province | `faith`: orthodox \| old_believers; `delta_pm`: число | `tooltip.effect.add_faith_share` | `add_faith_share = { faith = old_believers delta_pm = 50 }` | — |
| 2495 | `set_church_head` | realm | `form`: locum \| patriarch \| synod | `tooltip.effect.set_church_head` | `set_church_head = patriarch` | — |
| 2496 | `open_church_council` | realm | `form`: locum \| patriarch \| synod | `tooltip.effect.open_church_council` | `open_church_council = patriarch` | — |
| 2497 | `add_council_support` | realm | `delta`: число | `tooltip.effect.add_council_support` | `add_council_support = 5` | — |
| 2520 | `record_key_decision` | любая | `weight`: число | `tooltip.effect.record_key_decision` | `record_key_decision = { weight = 5 }` | — |

## Операции состояния (13)

| Код | Имя | Области | Аргументы | Ключи тултипа | Пример | Примечание |
|---:|---|---|---|---|---|---|
| 2202 | `trigger_event` | любая | `id`: имя (event); `days`: число (необяз.); `months`: число (необяз.); `years`: число (необяз.); `scope`: область (необяз.); `force`: yes/no (необяз.); `respect_cooldown`: yes/no (необяз.) | `tooltip.effect.trigger_event` | `trigger_event = { id = estate.audit_result  months = 3 }` | — |
| 2203 | `set_flag` | любая | `name`: имя; `days`: число (необяз.); `months`: число (необяз.); `years`: число (необяз.) | `tooltip.effect.set_flag` | `set_flag = { name = audit_pending  months = 6 }` | — |
| 2204 | `remove_flag` | любая | `name`: имя | `tooltip.effect.remove_flag` | `remove_flag = audit_pending` | — |
| 2205 | `set_variable` | любая | `name`: имя; `value`: число | `tooltip.effect.set_variable` | `set_variable = { name = debt_count  value = 0 }` | — |
| 2206 | `change_variable` | любая | `name`: имя; `add`: число (необяз.); `multiply`: число (необяз.); `min`: число (необяз.); `max`: число (необяз.) | `tooltip.effect.change_variable` | `change_variable = { name = debt_count  add = 1 }` | — |
| 2207 | `add_modifier` | любая | `name`: имя (event_modifier); `days`: число (необяз.); `months`: число (необяз.); `years`: число (необяз.) | `tooltip.effect.add_modifier` | `add_modifier = { name = estate.ignored_theft  months = 12 }` | — |
| 2208 | `remove_modifier` | любая | `name`: имя (event_modifier) | `tooltip.effect.remove_modifier` | `remove_modifier = estate.ignored_theft` | — |
| 2209 | `start_chain` | любая | `name`: имя | `tooltip.effect.start_chain` | `start_chain = theft_story` | — |
| 2210 | `set_chain_step` | любая | `name`: имя; `step`: число | `tooltip.effect.set_chain_step` | `set_chain_step = { name = theft_story  step = 2 }` | — |
| 2211 | `end_chain` | любая | `name`: имя | `tooltip.effect.end_chain` | `end_chain = theft_story` | — |
| 2212 | `set_global_flag` | любая | `name`: имя | `tooltip.effect.set_global_flag` | `set_global_flag = poltava_won` | — |
| 2213 | `remove_global_flag` | любая | `name`: имя | `tooltip.effect.remove_global_flag` | `remove_global_flag = poltava_won` | — |
| 2214 | `notify` | character, dynasty, province | `key`: имя; `a`: область (необяз.); `b`: область (необяз.); `urgency`: critical \| important \| info (необяз.) | `tooltip.effect.notify` | `notify = { key = harvest_failed  a = root  urgency = important }` | — |

## Списки итераторов (6)

Список перебирают `any_<список>`, `all_<список>`, `count_<список>` в условиях и значениях, `every_`, `random_`, `ordered_` в эффектах. **Граница** — лимит fan-out: итератор получает не больше min(граница, 256) элементов в порядке §5.2 (по `id` ↑, дети и братья-сёстры — по дате рождения); длиннее — список усекается, растёт счётчик `truncated`. Перебора всего мира нет (`EV107`).

| Код | Имя | Из | Элементы | Граница | Пример |
|---:|---|---|---|---:|---|
| 1 | `living_member` | dynasty | character | 256 | `any_living_member = { count >= 2 … }` |
| 2 | `child` | character | character | 32 | `any_child = { count >= 2 … }` |
| 3 | `sibling` | character | character | 32 | `any_sibling = { count >= 2 … }` |
| 4 | `owned_province` | dynasty | province | 128 | `any_owned_province = { count >= 2 … }` |
| 5 | `realm_dynasty` | realm | dynasty | 128 | `any_realm_dynasty = { count >= 2 … }` |
| 6 | `claimant` | dynasty | character | 4 | `any_claimant = { count >= 2 … }` |

