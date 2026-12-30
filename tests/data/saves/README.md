# Фикстуры сохранений

Цепочка схем и порядок добавления новой фикстуры описаны в §3.1 и §7.4 справочника формата. Для старых файлов PSV v1 ожидаемые хеши после загрузки перечислены в `expected_hashes.txt`. Для PSV v2 тест берёт ожидаемый хеш из сводки, если в `expected_hashes.txt` нет отдельной записи. [Справочник формата](../../../docs/dev/save-format.md)

## Схемы 5–10

В каждом указанном коммите собрали `stressgen` и сохранили синтетический мир на 1 января 1703 года. Seed 7, два рода, четыре провинции, 16 живых и три архивных персонажа. В исторических версиях этой команды состояние экономики по умолчанию. Сценарий, seed и число отыгранных дней указаны в имени `dynasty_seed7_day0.psv`.

```powershell
cmake --build --preset win-msvc-debug --target stressgen
out/win-msvc/tools/stressgen/Debug/stressgen.exe --profile year1 --seed 7 --provinces 4 --characters 16 --dynasties 2 --archived 3 --armies 0 --schemes 0 --contracts 0 --events 0 --output dynasty_seed7_day0.psv
```

| Схема | Коммит исходного писателя | Исходный `WorldHash::total` | SHA-256 сохранённого файла |
|---:|---|---|---|
| 5 | `bbc690076e985f28c94eaf301ded54cb794f0921` | `cf52a9a413135d0e` | `f4ee860d5bd25cda9f60495bc07bcacdce0aaa9c2aafb565c23b570914eff8ec` |
| 6 | `463cfbc38539020bde7b76c79535726b8db55b61` | `f05fd6ada51242f7` | `73b6e253291deb73f3465a8a76bf7d949f8feb27e875f05e7d06d70bab5744d4` |
| 7 | `0e1ab83e4f3e21fac456cbae0fbab88dab3aecf7` | `f05fd6ada51242f7` | `f55be0812cca7ef31aab0e9843e71ee3fdce2d3b18a9a4841c835a5c791e931c` |
| 8 | `6e74846c729cda4ce8f24c46c947bc475a705538` | `70155422a8fdb06f` | `4c6d4d96ddad05315fe232789030806deda9fa0c803857750d6cf1fbb05a9cb6` |
| 9 | `265712b07bb8db3801d0dc53932dccef64a78527` | `70155422a8fdb06f` | `27f50c20e1ffed7c6a677db330726d2599b4b0cd45af7ce956048fb1fbd06806` |
| 10 | `0cb8d73922b80ee1e332a8147926fa80a26d55e2` | `70155422a8fdb06f` | `7dd3398d312f9623f2e0efa7f225b7fc698040f66d0c442fb8ed4402b879ba03` |

## Схема 15

`15/m1_seed7_day365.psv` записана через `tools/make_save_fixture` с писателем и сценарием `m1` из `a74a5b06f3ff834820bde1599d30a7274b78477e`. Исходный `WorldHash::total` — `78e46c0cfc066e9e`. SHA-256 файла — `5b52edbfe19835f9433aad3437e1275bb1c49d2258a2f5d57c708c63b78d28da`. Эквивалентная команда на исходном checkout после сборки `simcli` в Debug:

```powershell
out/win-msvc/tools/Debug/simcli.exe --scenario m1 --seed 7 --days 365 --save m1_seed7_day365.psv --hash-only
```

## Схема 16

`16/m1_seed7_day365.psv` записана через `tools/make_save_fixture` с писателем и сценарием `m1` из `98a930b950b9197aea118ec9f29f342ae9d31f80`. Исходный `WorldHash::total` — `78e46c0cfc066e9e`. SHA-256 файла — `3967818cce56dcaf6339d2394b4ac972cd67996d64c718b41b0fae742fedc2f5`. Эквивалентная команда на исходном checkout после сборки `simcli` в Debug:

```powershell
out/win-msvc/tools/Debug/simcli.exe --scenario m1 --seed 7 --days 365 --save m1_seed7_day365.psv --hash-only
```

Миграцию списка игроков E11 в `GameSetup` (16 → 17) проверяет `dynasty_v16_players.psv` ([генератор и исходные хеши](generate_dynasty_v16_players.md)).

## Схема 17

`17/m1_seed7_day365.psv` записана через `tools/make_save_fixture` с писателем и сценарием `m1` из `51469ef92a225efb9b7c47aa49a677c620450523` (E16-T02 слит, таблицы армий есть в памяти, но не сохраняются). Исходный `WorldHash::total` — `78e46c0cfc066e9e`. SHA-256 файла — `0d0265565a176b3973b3d6ce1896897f35104736fd474d8b1d81c0e539cbc05a`. Эквивалентная команда на исходном checkout после сборки `simcli` в Debug:

```powershell
out/win-msvc/tools/Debug/simcli.exe --scenario m1 --seed 7 --days 365 --save m1_seed7_day365.psv --hash-only
```

Миграцию 17 → 18 (армий нет, прежний хеш) проверяет `tests/army_save_test.cpp`.

## Схема 18

`dynasty_v18_army.psv` — мир режима династии, у которого непусты все таблицы армий (армия на ребре с приказами и путём, ополчение в обучении, осада крепости, занятой повстанцами, спорная провинция, армия на фронте, вклад двух родов, три отчёта о боях). Её строит `make_army_world()` в `tests/army_save_test.cpp`; запись — `PAT_REGEN_SAVE_FIXTURES=1 patriarch_tests -tc="army save: regenerate*"`, закреплённые хеши частей 50…56 — в том же файле. После следующего подъёма схемы файл историческая фикстура и не пересоздаётся.

`18/m1_seed7_day365.psv` записана через `tools/make_save_fixture` с писателем и сценарием `m1` из `2f1f9aec8f354f5e71f778d638e86a4e8e58f1a9` (E17-T02 слит, таблицы ИИ есть в памяти, но не сохраняются). Исходный `WorldHash::total` — `7255b74200c4c61b`. SHA-256 файла — `39093ccc4d9b57579fd49c9c0df9e74a4a73d34d3403ada52411b6c6bbfb8343`. Эквивалентная команда на исходном checkout после сборки `simcli` в Debug:

```powershell
out/win-msvc/tools/Debug/simcli.exe --scenario m1 --seed 7 --days 365 --save m1_seed7_day365.psv --hash-only
```

Миграцию 18 → 19 (ИИ нет, прежний хеш) проверяет `tests/ai_save_test.cpp`.

## Схема 19

`dynasty_v19_ai.psv` — мир режима династии с партией игрока (род 3), у которого непусты все таблицы ИИ (включён ИИ со сложностью Ruthless, четыре агента: повышенный тир, обязательство, род игрока в режиме Player; цели со смещением; рамка посреди прохода; перезарядки двух агентов; полное кольцо журнала из 64 записей после 70 добавленных, короткое кольцо и ещё одно). Её строит `make_ai_world()` в `tests/ai_save_test.cpp`; запись — `PAT_REGEN_SAVE_FIXTURES=1 patriarch_tests -tc="ai save: regenerate*"`, закреплённые хеши частей 58…61 — в том же файле. После следующего подъёма схемы файл историческая фикстура и не пересоздаётся.

## Схема 20

`19/m1_seed7_day365.psv` записана через `tools/make_save_fixture` с писателем и сценарием `m1` из `72896f8891213b1c34bee0e4ee1682a452e4c786` (E15-T02 слит, таблицы дипломатии есть в памяти, но не сохраняются). Исходный `WorldHash::total` — `7255b74200c4c61b`. SHA-256 файла — `825e334cd19062350e2a21e5f857b5344bd846835d7ec0746d696d4237d4cbcd`. Эквивалентная команда на исходном checkout после сборки `simcli` в Debug:

```powershell
out/win-msvc/tools/Debug/simcli.exe --scenario m1 --seed 7 --days 365 --save m1_seed7_day365.psv --hash-only
```

Миграцию 19 → 20 (дипломатии нет, прежний хеш, строки ведомости 206…209 нулевые) проверяет `tests/diplomacy_save_test.cpp`.

`dynasty_v20_diplomacy.psv` — мир режима династии с экономикой, у которого непусты все таблицы дипломатии (союз, залог мира с суммой на счёте короны, брачный договор, поддержка претензии, четыре открытых предложения, модификаторы, долги услуг, полное кольцо журнала из 64 записей после 70 добавленных). Её строит `make_dipl_world()` в `tests/diplomacy_save_test.cpp`; запись — `PAT_REGEN_SAVE_FIXTURES=1 patriarch_tests -tc="diplomacy save: regenerate*"`, закреплённый хеш части 62 — в том же файле. После следующего подъёма схемы файл историческая фикстура и не пересоздаётся.

## Схема 21: фикстура предшественника

`20/m1_seed7_day365.psv` записана через `tools/make_save_fixture` с писателем и сценарием `m1` из базового коммита E10-T14 `0761c568ed52601f97b2934c194911cc097145ae` (схема 20, до изменения раздела милости). Исходный `WorldHash::total` — `7255b74200c4c61b`. SHA-256 файла — `8408f3133cdaf67e38013ccad95b4ee2580fefe12502ad2814b9536d6d8d4e70`.

Команда из корня ветки E10-T14 после сборки `simcli` в Debug из указанного коммита (`$schema20_checkout` — путь к его отдельной рабочей копии):

```powershell
python tools/make_save_fixture --simcli "$schema20_checkout/out/fixture-v20/tools/Debug/simcli.exe" --scenario m1 --seed 7 --days 365
```

Загрузку схемы 20 текущим читателем с сохранением исходного хеша проверяет `save fixtures: all supported schemas load with their pinned hashes` в `tests/save_fixture_test.cpp`; ожидаемый хеш берётся из сводки PSV v2, дополнительная запись в `expected_hashes.txt` не нужна.

## Схема 22. Партия из предыдущей версии

Файл `21/m1_seed7_day365.psv` создал `simcli` с писателем схемы 21 и сценарием из базы E31-T03 (`8e0922e9c8dc1c71020e868395bf8c37249eb41d`). В использованной рабочей копии поверх базы были изменения интерфейса UI-D22. Симуляция и `simcli` совпадают с базой. Игра продолжалась 365 дней с seed 7. Хеш мира равен `7255b74200c4c61b`. SHA-256 файла равен `ed54eb1b4dba8572bf74af191366ce4504d28113f0d435569b3c8d3a05ae7dbc`.

Команда для генерации с собранным `simcli` из предыдущей версии

```powershell
python tools/make_save_fixture --simcli "$schema21_checkout/out/win-msvc/tools/Debug/simcli.exe" --scenario m1 --seed 7 --days 365
```

Тест `save_fixture_test.cpp` сверяет хеш восстановленной партии со сводкой PSV. Старые контрольные значения сохранены.

## Схема 23. Совместимость с предыдущей версией

Файл `22/m1_seed7_day365.psv` создал `simcli` схемы 22 из локальной сборки E8-T20 до добавления раздела 25. Код записи мира совпадает с базой #1072. Хеш мира равен `7255b74200c4c61b`. SHA-256 файла равен `bffd42cbde8dd704849bc48ef98c9a74496b4494ead7e4bad0c1963692e69641`.

```powershell
python tools/make_save_fixture --simcli "$schema22_checkout/out/win-msvc-logic/tools/RelWithDebInfo/simcli.exe" --scenario m1 --seed 7 --days 365
```

Отдельный тест `marriage envoy: evicted refusals` проверяет отказы, сохранившиеся в последних 64 исходах старой партии, и отсутствие сведений о более ранних отказах.

## Схема 24. Позиции поиска брачных пар

Файл `23/m1_seed7_day365.psv` создан штатным `simcli` схемы 23 с предыдущим писателем мира, до добавления раздела 26. Хеш мира равен `7255b74200c4c61b`. SHA-256 файла равен `e73b58b0c1110b4701937152e4324fb29ced037a32bce9454da14816eda6ba9d`.

```powershell
python tools/make_save_fixture --simcli "$schema23_checkout/out/win-msvc/tools/Debug/simcli.exe" --scenario m1 --seed 7 --days 365
```

При загрузке старого мира позиции поиска пусты и не влияют на хеш. Тесты `marriage search save` проверяют сохранение позиции при переходе персонажа в архив, а также обработку повреждённых записей.

## Схема 25. Дополнение журнала ключевых решений

Файл `24/m1_seed7_day365.psv` записал штатный `simcli` схемы 24 из сборки RelWithDebInfo до E30-T14 (#438). Хеш мира равен `7255b74200c4c61b`. SHA-256 файла равен `2f36e5f69eede75ae8d105b0c6bc6cde41a3089a58a768db1d35cc8ee84ac349`.

```powershell
python tools/make_save_fixture --simcli "$schema24_checkout/out/win-msvc/tools/RelWithDebInfo/simcli.exe" --scenario m1 --seed 7 --days 365
```

Общий тест исторических фикстур сверяет хеш загруженного мира со сводкой PSV. `tests/game_save_test.cpp` отдельно проверяет строки старой версии раздела 86 с неизвестной милостью и сохранением прежнего хеша.

## Схема 26. Отчество основателя

Файл `25/m1_seed7_day365.psv` записал штатный `simcli` схемы 25 из сборки RelWithDebInfo E30-T14 (#438) с прежними данными M1. Хеш мира равен `7255b74200c4c61b`. SHA-256 файла равен `0885b2ad753ebf1d884621b86432242404f5ab842af69a292f89a8708a26a84c`.

```powershell
python tools/make_save_fixture --simcli "$schema25_checkout/out/win-msvc/tools/RelWithDebInfo/simcli.exe" --scenario m1 --seed 7 --days 365
```

`tests/game_save_test.cpp` отдельно проверяет обе версии раздела 84, чтение старого основания рода без вымышленного отчества и отклонение повреждённых ссылок.

## Схема 27. Оплаченный вес челобитной

Файл `26/m1_seed7_day365.psv` записал штатный `simcli` схемы 26 в сборке Debug после подключения полной M1 (#423). Хеш мира равен `4faccd642db1f72b`. SHA-256 файла равен `e6e269fa26ab5e8484cc1335a68d265ebffdfaa7e77e0161520d88afd9bf78ee`.

```powershell
python tools/make_save_fixture --simcli "$schema26_checkout/out/win-msvc/tools/Debug/simcli.exe" --scenario m1 --seed 7 --days 365
```

В разделе 67 без оплаченного веса сохраняется прежняя запись. Тесты в `tests/court_save_test.cpp` отдельно проверяют старые услуги и сохранение уже оплаченного веса без повторной оплаты.

## Схема 28 и ранения командиров

Файл `27/m1_seed7_day365.psv` записал штатный `simcli` схемы 27 в сборке RelWithDebInfo до добавления сроков ранений. Хеш мира равен `0717ff68ab6a0170`. SHA-256 файла равен `5d09c2e33b78fc85576d97786185ce43c8917f30da9bb04486d22152854056a5`.

```powershell
python tools/make_save_fixture --simcli "$schema27_checkout/out/win-msvc/tools/RelWithDebInfo/simcli.exe" --scenario m1 --seed 7 --days 365
```

`tests/army_save_test.cpp` загружает исходный образец схемы 18, сверяет хеш и восстанавливает срок ранения из отчёта о бое. Отдельная проверка заполняет всё кольцо следующими боями и загружает действующий срок из версии 2 раздела 102. Исходный образец остаётся прежним.
