# Производственные постройки · #994

Пять авторских этюдов для карты начала XVIII века. Геометрия и материалы создаются кодом проекта, внешних текстур и моделей нет. Источники помогают выбрать типы построек. Планировки, декор, цвет и относительные размеры остаются художественными допущениями. Это статичные модели для карты, историческая датировка отдельных деталей требует проверки.

## Верфь

![Корпус на стапеле](industry-yard.jpg)

Стапель выходит к реке. У корпуса видны шпангоуты, киль и частичная обшивка. По бокам стоят леса, за корпусом — навес с досками. [Исторический контекст приладожских верфей](https://www.permgaspi.ru/deyatelnost/doklady-romanovskie-chteniya-2023/reformy-imperatora-petra-i-istoricheskoe-nasledie-i-sovremennost/bazarova-t-a-priladozhskie-sudostroitelnye-verfi-nachalo-istorii.html).

## Водяная лесопилка

![Лесопилка](industry-sawmill.jpg)

Открытый рабочий настил под тесовой кровлей, пильная рама, водяное колесо, штабели брёвен и досок. [П. Любомиров об истории лесопиления](https://www.booksite.ru/forest/forest/lesopilka/1.htm).

## Солеварня

![Солеварня](industry-salt.jpg)

Низкая варница с четырёхскатной крышей, вытяжным проёмом, рассольной башней, желобами и ларём. [Соликамский краеведческий музей](https://skm.solkam.ru/o-muzee/публикации/istoriya-solikamska/uznavaemyie-mesta-solevarennyie-zavodyi-na-usolke/) описывает историю промысла и более поздние аналоги. Форму башни и внешний вид ларя для 1703 года следует уточнить.

## Суконная мануфактура

![Полотна на рамах](industry-cloth.jpg)

Двухэтажный корпус с частыми окнами и рамами для полотен. [Материалы об истории Суконного двора](https://www.mos.ru/upload/documents/files/1938/AktSofiiskayanab.pdf#page=6). Полотна остаются в зимней сцене. Их палитра на стенде шире, чем у общего шейдера карты.

## Кирпичный завод

![Кирпичный завод](industry-brick.jpg)

Печь под отдельной крышей, навес для сушки, топливо и штабели кирпича. [Контекст петербургского производства стройматериалов](https://www.oboznik.ru/science_journal/2026/proizvodstvo-stroitelnyh-materialov-dlya-peterburga-pervoy-chetverti-xviii-veka.php).

## Сравнение на стенде D3D11

![Детализация и зимний вид](industry-seasons.jpg)

По колонкам идут верфь, лесопилка, солеварня, суконная мануфактура и кирпичный завод. Сверху вниз показаны детальный летний вид, облегчённый летний вид и детальный зимний вид. Для каждой колонки камера фиксирована. На сравнении лесопилка снята под углом 44° по горизонтали. Крупные кадры обрезаны по краям.

| Объект | Треугольники вблизи | Облегчённая сетка | После экспорта | Вершины | Байты геометрии |
|---|---:|---:|---:|---:|---:|
| Верфь | 7 782 | 2 070 | 2 070 | 4 222 | 147 524 |
| Лесопилка | 8 234 | 1 150 | 1 148 | 2 282 | 79 912 |
| Солеварня | 16 324 | 630 | 630 | 1 264 | 44 228 |
| Суконный двор | 14 994 | 532 | 532 | 1 130 | 39 352 |
| Кирпичный завод | 9 580 | 886 | 886 | 1 776 | 62 148 |

Подсчёт исходных сеток до модификаторов Blender, без фоновой плоскости и декорации Shore. Для двух прибрежных моделей высота в таблице отсчитывается от уровня грунта, вода на стенде ниже него на 1,14 м. Экспортёр отсекает нижние грани под землёй. Стоимость геометрии рассчитана по 32 байта на ModelVertex и два байта на индекс. Масштаб для просмотра составляет 0,18 единицы карты на метр. Выбор LOD ручной. Атлас, BuildingKind и движок не менялись.

## Воспроизведение

Python 3.10+ для тестов, Windows с D3D11 для PNG. Запуск из корня проекта. Для заголовка и пакета Blender выберите новые имена.

```powershell
python tools/asset_pipeline/test_industry.py
python tools/asset_pipeline/industry.py yard D:/Projects/patriarch-artifacts/yard.png --size 1800
python tools/asset_pipeline/industry.py sawmill D:/Projects/patriarch-artifacts/sawmill.png --view back
python tools/asset_pipeline/industry.py salt D:/Projects/patriarch-artifacts/salt.png --view map --compact
python tools/asset_pipeline/industry.py cloth D:/Projects/patriarch-artifacts/cloth.png --view snow
python tools/asset_pipeline/industry.py brick D:/Projects/patriarch-artifacts/brick.png
python tools/asset_pipeline/industry_map.py D:/Projects/patriarch-artifacts/industry.hpp
blender -b --factory-startup --python-exit-code 1 -P tools/asset_pipeline/export_industry.py -- D:/Projects/patriarch-artifacts/industry-994
```

Десять летних вариантов проверены в памяти Blender 4.5.17 LTS, включая UV и материалы. Пакетный скрипт предусматривает сохранение и повторное открытие .blend. В текущей сессии запись на D недоступна. Дорожки, вода и зимнее покрытие на кадрах отрисованы на стенде D3D11.
