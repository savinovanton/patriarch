# Patriarch

[![CI](https://github.com/savinovanton/patriarch/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/savinovanton/patriarch/actions/workflows/ci.yml)

Околополитический симулятор-стратегия о династии в России начала XVIII века (старт 1703). Одиночная игра, PC (Windows), **объёмная 3D-карта в стиле Victoria 3**, собственный движок на C++20 (Direct3D 11, RmlUi).

## Для Codex

Начните с [AGENTS.md](AGENTS.md), затем [docs/dev/status.md](docs/dev/status.md) — там состояние проекта, правила, команды сборки и ближайшие задачи.

## Сборка

Подробная инструкция — [docs/dev/setup.md](docs/dev/setup.md). Коротко (нужны MSVC, CMake и vcpkg с `VCPKG_ROOT`):

```powershell
cmake --preset win-msvc
cmake --build --preset win-msvc-debug
ctest --preset win-msvc-debug
```

Для проверки логики без графики есть пресет `win-msvc-logic`. Окна и движок можно собирать и проверять отдельно через `patriarch_ui_tests`. [Команды для обеих групп](docs/dev/setup.md#3-сборка-и-тесты).

## Документация

| Файл | Содержание |
|---|---|
| [docs/00-vision.md](docs/00-vision.md) | Концепт, лор, столпы дизайна |
| [docs/01-tz.md](docs/01-tz.md) | Техническое задание (требования с ID) |
| [docs/adr/0001-stack.md](docs/adr/0001-stack.md) | Выбор стека |
| [docs/adr/0002-performance.md](docs/adr/0002-performance.md) | Архитектура производительности |
| [docs/dev/e2-spike-report.md](docs/dev/e2-spike-report.md) | Итоги E2: измеренные факты, решения по исполнению/событиям/снапшотам и открытые риски |
| [docs/adr/0003-3d-terrain-map.md](docs/adr/0003-3d-terrain-map.md) | Объёмная 3D-карта-ландшафт (стиль Victoria 3) |
| [docs/dev/save-format.md](docs/dev/save-format.md) | Формат сохранений: контейнер, реестры разделов и тегов команд, политика версий и совместимости ([ADR-0011](docs/adr/0011-saves.md)) |
| [docs/dev/marriage-succession-model.md](docs/dev/marriage-succession-model.md) | Модель данных браков и наследования (E8): таблицы, команды 64…83, формулы, регентство, спор, мост UI |
| [docs/dev/event-engine.md](docs/dev/event-engine.md) | Движок событий (E11, [ADR-0008](docs/adr/0008-event-engine.md)): формат `.pd`, байткод и ВМ, каталоги триггеров/эффектов/on-action, состояние, команды 96…109, очередь игрока, `contentlint`, пакеты контента |
| [docs/dev/court-model.md](docs/dev/court-model.md) | Модель двора (E10, [ADR-0009](docs/adr/0009-court.md)): таблицы должностей, вакансий, челобитных, слуг, милости и партий, команды 128…143, формулы назначения, деньги без новых кодов ведомости, мост UI; §20 — портфели должностей (курсы и приказы, [GDD 04 §19](docs/gdd/04-court-intrigue.md)) |
| [docs/dev/throne-crisis-model.md](docs/dev/throne-crisis-model.md) | Модель императора, стабильности и кризиса (E12, [ADR-0010](docs/adr/0010-throne-crisis.md)): таблицы `Realm`, подозрения, претензий, заговоров, доносов и позиций родов, команды 144…163, формулы стабильности из 8 вкладов, фаз, претензий, ИИ императора, доноса, заговора и переворота, мост UI |
| [docs/dev/army-model.md](docs/dev/army-model.md) | Модель армий и войны (E16, [ADR-0012](docs/adr/0012-army-war.md)): таблицы армий, приказов, крепостей, осад, фронта и отчётов о боях, команды 176…191, четыре рода войск, формулы движения, снабжения, боя, осад и штурма, содержания, фронта и бунтов с числовыми примерами, связь с E9/E12, мост UI |
| [docs/dev/diplomacy-model.md](docs/dev/diplomacy-model.md) | Модель дипломатии между родами (E15, [ADR-0014](docs/adr/0014-diplomacy.md)): отношения, мнение с разложением, доверие и обиды, четыре договора и залог на счёте короны, предложения и согласие с числовыми примерами, подарок и услуга, реакции на журнал E8/E12, ИИ → игрок, команды 200…211, сейв, каталог E11 и контракты с соседями |
| [docs/dev/religion-model.md](docs/dev/religion-model.md) | Модель религии и Церкви (E31, [ADR-0015](docs/adr/0015-religion.md)): Церковь-актор с повесткой и политикой гонения, Собор (патриарх или Синод) с согласием императора, позиция рода и переход, благосклонность и пожертвования, доли вер в ‰ с числовыми примерами, швы с E8/E9/E10/E12/E15/E17, команды 216…223, сейв, каталог E11 и контракты с соседями |
| [docs/dev/ai-model.md](docs/dev/ai-model.md) | Модель ИИ династий (E17, [ADR-0013](docs/adr/0013-dynasty-ai.md)): интерфейс агента, режимы родов и видимость, бюджет WU и рамки, очки внимания и тиры, утилити (7 целей, 8 архетипов, 3 уровня сложности) с числовыми примерами, контракты планировщиков с E8/E9/E10/E11/E12/E15/E16/E31, ИИ → игрок, команды 192…197, сейв и AI-only харнес |
| [docs/dev/house-relations-model.md](docs/dev/house-relations-model.md) | Модель отношений и вражды внутри рода (E7-T25, GDD 01 §8.4): уровни из направленных мнений, каталог причин без ГСЧ, последствия, посредничество и дар, команды 22…24, раздел сейва 8, on-action 26…28, мост UI |
| [docs/dev/influence-model.md](docs/dev/influence-model.md) | Ресурс «Влияние» и ресурсы рода в верхней панели HUD (E7-T38): запас или показатель, доход с разложением, предел, траты и цены, `pay`, команда 28, раздел сейва 10, часть хеша 40, мост HUD, задачи |
| [docs/dev/economy-model.md](docs/dev/economy-model.md) | Модель данных экономики (E9): таблицы, проводки, ведомость, формулы |
| [docs/dev/status.md](docs/dev/status.md) | Состояние проекта и ближайшие шаги |
| [docs/dev/store-pages.md](docs/dev/store-pages.md) | Путь к вишлисту: чеклист страниц Steam, VK Play, EGS (условия, ассеты, сроки, ИИ-отметка, статусы) |
| [docs/dev/capture-howto.md](docs/dev/capture-howto.md) | Режим съёмки спайка: пресеты камеры, пакет кадров, пролёт, 4K, сборка mp4, чеклист (E5-A14) |
| [docs/dev/agents-workflow.md](docs/dev/agents-workflow.md) | Работа Codex и техническая координация через Issues, метки, вехи, PR |
| [docs/gdd/01-dynasty.md](docs/gdd/01-dynasty.md) | GDD: Династия и персонажи (E7, E8, E30) |
| [docs/gdd/02-throne-crisis.md](docs/gdd/02-throne-crisis.md) | GDD: Престол, стабильность и кризис (E12, E18) |
| [docs/gdd/03-holdings-economy.md](docs/gdd/03-holdings-economy.md) | GDD: Владения и экономика (E9, E19, E21) |
| [docs/gdd/04-court-intrigue.md](docs/gdd/04-court-intrigue.md) | GDD: Двор, должности и интриги (E10, E14, E20) |
| [docs/gdd/05-religion-church.md](docs/gdd/05-religion-church.md) | GDD: Религия и Церковь (E31) |
| [docs/gdd/06-army-war.md](docs/gdd/06-army-war.md) | GDD: Армия и война (E16, E18, E32) |
| [docs/gdd/07-diplomacy-ai.md](docs/gdd/07-diplomacy-ai.md) | GDD: Дипломатия и ИИ династий (E15, E17) |
| [docs/gdd/08-events-content.md](docs/gdd/08-events-content.md) | GDD: События, правила и контент (E4, E11, E22, E25, E30) |
| [docs/02-epics-roadmap.md](docs/02-epics-roadmap.md) | Эпики и дорожная карта |
| [docs/epics/README.md](docs/epics/README.md) | Задачи M0 (E0–E3): индекс, порядок, оценки |
| [docs/dev/setup.md](docs/dev/setup.md), [docs/dev/code-style.md](docs/dev/code-style.md), [docs/dev/code-duplication-audit.md](docs/dev/code-duplication-audit.md) | Настройка среды, соглашения по коду и карта общих утилит, аудит дублей кода (#541), [аудит CI](docs/dev/ci-audit.md) (#608) |
| [assets/README.md](assets/README.md) | Реестр лицензий ассетов |
| [docs/03-open-questions.md](docs/03-open-questions.md) | Открытые вопросы |
