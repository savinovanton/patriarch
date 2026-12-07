# Музыкальные ассеты

## «Перед советом» / Before the Council

Первая оригинальная тема главного меню в ре миноре. В 64 тактах звучат виолончель,
две скрипичные партии, контрабас и клавесин. Партитура длится 206,98068 с,
рендер с хвостом помещения — 210,18068 с. Исходная композиция и исполнение
с seed 1703 сохранены. Сжатая поставка подготовлена из исходного авторского WAV.

- В `assets/audio/music/before-the-council.opus` лежит Ogg Opus 96 кбит/с VBR,
  стерео 48 кГц.
- Редактируемая партитура хранится в `tools/soundtrack/score.py`, а экспорт MIDI
  в `tools/soundtrack/before-the-council.mid` (SMF Type 1).
- WAV 44,1 кГц / 24 бит, сэмплы, ZIP и FFmpeg в git не включаются.

## Повторение

Запустите команды из корня репозитория с Python 3.10 или новее.

```powershell
python tools/soundtrack/soundtrack.py midi
python tools/soundtrack/soundtrack.py fetch
python tools/soundtrack/soundtrack.py render
python tools/soundtrack/soundtrack.py encode
```

Выход и кэш находятся в `out/soundtrack/`. `fetch` проверяет SHA-256 и Git blob SHA-1
каждой из 25 записей, включая существующий кэш. `render` повторно проверяет
банк перед использованием. URL закреплены на commit, без плавающей ветки.
Сохранённый банк можно использовать без сети через `--sample-dir`.
`midi` не требует записей и работает без сети. Seed меняет только нюансы исполнения.

Для `encode` нужен FFmpeg с libopus. При необходимости передайте путь через
`python tools/soundtrack/soundtrack.py --ffmpeg <ffmpeg.exe> encode`.
Команда читает готовый WAV и пишет Opus в `--out`. Для исходного авторского WAV
достаточно выполнить `encode`. FFmpeg измеряет WAV и затем корректирует сигнал
с `loudnorm=I=-18:TP=-1.5:LRA=20`.
Поставка создана FFmpeg 9.1 (Gyan essentials) из архива с SHA-256
`b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd`
по опубликованному файлу контрольной суммы поставщика.
При обновлении поставки скопируйте готовый Opus в `assets/audio/music/` и обновите
MIDI рядом с партитурой. Версия кодера и платформенные вычисления с плавающей
точкой могут менять байты аудио.

Проверьте инструменты и реестр ассетов.

```powershell
python -m unittest discover -s tools/soundtrack -p "test_*.py" -v
python tools/check_assets.py
git diff --check
```

## Происхождение и права

| Материал | Источник и закреплённая версия | Права |
| --- | --- | --- |
| Мелодия, аранжировка, код, MIDI и итоговая тема | Оригинальная работа для Patriarch; [задача #877](https://github.com/savinovanton/patriarch/issues/877) | `Original`, корневой `LICENSE` |
| Виолончельная секция, сольная скрипка, сольный контрабас | [VSCO 2 Community Edition, 440300901dfe9275fd84e0b7763af1f8443ae62e](https://github.com/sgossner/VSCO-2-CE/tree/440300901dfe9275fd84e0b7763af1f8443ae62e) | [CC0 1.0, закреплённый LICENSE](https://github.com/sgossner/VSCO-2-CE/blob/440300901dfe9275fd84e0b7763af1f8443ae62e/LICENSE) |
| Фламандский клавесин, верхний мануал | [VCSL, c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e](https://github.com/sgossner/VCSL/tree/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e) | [CC0 1.0, закреплённый LICENSE](https://github.com/sgossner/VCSL/blob/c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e/LICENSE) |

Записи подготовили Versilian Studios, Sam Gossner и Simon Dalzell.
В подготовке VSCO участвовал Elan Hickler. Точные файлы, ноты, коррекции настройки, SHA-256, Git blob,
commit и ссылки на лицензии находятся в `tools/soundtrack/sample-bank.json`.
CC0 разрешает коммерческое использование записей и не требует указания авторов.
Права на оригинальную композицию сохраняются за проектом. Строка итогового
Opus в `assets/LICENSES.csv` содержит оба источника и обе версии.

## Громкость, окончание и повтор в меню

При подготовке задана цель −18 LUFS integrated и потолок −1,5 dBTP перед сжатием.
После кодирования с потерями возможны небольшие отклонения. Рендер до мастеринга
нормализован по sample peak до −1,5 dBFS. Параметр LRA 20 сохраняет широкий
динамический диапазон камерной пьесы. Второй проход перед кодированием
дал −18,0 LUFS, −3,1 dBTP и сохранил LRA 8,4 LU.

Композиция имеет самостоятельную каденцию и не является бесшовной петлёй.
В будущем меню следует проигрывать её от 0 до конца (210,18068 с), сохраняя
хвост 206,98068–210,18068 с, затем начинать заново. Для гарантированного
мягкого стыка предлагается fade-out 208,18068–210,18068 с и fade-in первых
0,25 с следующего проигрывания. Эти огибающие в файл не запечены.
При выходе из меню предлагается fade-out 1 с. Громкость музыки должна
управляться пользовательской настройкой.
