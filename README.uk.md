# Enshrouded Chest Sorter

[English](README.md) · **Українська**

[![CI](https://github.com/CodeNoob53/enshrouded-chest-sorter/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/CodeNoob53/enshrouded-chest-sorter/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/CodeNoob53/enshrouded-chest-sorter?include_prereleases)](https://github.com/CodeNoob53/enshrouded-chest-sorter/releases)
[![License](https://img.shields.io/github/license/CodeNoob53/enshrouded-chest-sorter)](LICENSE)

Мод для [Enshrouded](https://store.steampowered.com/app/1203620/Enshrouded/), з
яким рідна кнопка **сортування** групує предмети за змістом, а ще підказує, як
розкласти їх по всіх зачарованих ящиках бази.

![Три змішані ящики стають трьома ящиками з одним видом речей у кожному](docs/images/plan.uk.svg)

> [!IMPORTANT]
> Сортування **всередині** ящика працює. Розкладання **між** ящиками, як на
> малюнку, поки є лише попереднім переглядом: мод пише план у лог і нічого не
> переносить.

## Можливості

| | Стан |
| --- | --- |
| Сортування ящика чи рюкзака за групами: руда, злитки, готова їжа, зілля… | працює |
| План для всіх зачарованих ящиків бази, без відкривання кожного | перегляд, лише лог |
| Назви ящиків мовою, якою ви граєте | перегляд, лише лог |
| Власні групи, назви, переклади й баланс у текстових файлах | працює |
| Справжнє перенесення речей і перейменування ящиків | [заплановано](https://github.com/users/CodeNoob53/projects/2) |

Сама гра сортує за категорією, рідкістю й номером предмета. Майже всі матеріали
мають одну категорію, тому в ящику з ними порядок виходить випадковим.

## Встановлення

Мод є плагіном і сам не запускається. Йому **обов'язково потрібен
[Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)**: окрема
безкоштовна програма, яка завантажує плагіни в гру.

| Файл | Чий | Що робить |
| --- | --- | --- |
| `dinput8.dll` | **Ultimate ASI Loader** | гра підхоплює його під час запуску, а він завантажує плагіни з теки `plugins` |
| `plugins\chest-sorter.asi` | **цей мод** | сортує ящики |

1. Закрийте гру і [скопіюйте сейви](#де-лежать-сейви).
2. **Завантажувач.** Візьміть `Ultimate-ASI-Loader_x64.zip` на
   [його сторінці](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases)
   і покладіть `dinput8.dll` з архіву поруч з `enshrouded.exe`. Якщо він у вас уже
   є для інших модів, цей крок пропустіть.
3. **Мод.** Візьміть архів на сторінці
   [Releases](https://github.com/CodeNoob53/enshrouded-chest-sorter/releases)
   і покладіть теку `plugins` з нього туди ж.

```
Enshrouded\
├─ enshrouded.exe
├─ dinput8.dll             завантажувач
└─ plugins\
   ├─ chest-sorter.asi     мод
   ├─ chest-sorter.ini     групи та перемикачі
   └─ chest-names.csv      назви та переклади
```

> [!NOTE]
> Мод не містить `dinput8.dll` і не замінює його. Файли гри теж не змінюються:
> `dinput8.dll` є частиною Windows, а не гри. Завантажувач лише займає його місце в
> теці гри й передає виклики справжньому.

**Оновлення з 0.1.0:** лише та версія сама була файлом `dinput8.dll`. Замініть його
на завантажувач і видаліть старий `chest-sorter.ini` поруч із грою.

**Видалення:** приберіть `plugins\chest-sorter.asi`. Завантажувач можна лишити для інших
модів.

## Користування

Відкрийте ящик і натисніть **сортування**.

Якщо це зачарований ящик біля вашого вогнища, план для всієї бази з'явиться у
файлі `plugins\chest-sorter.log`:

```
Chests of this base: 3
    #1031 "Припаси": 22 of 24 slots used, new name, now none, groups: [Raw food] [Potions] [Supplies]
    #1129 "Руда": 23 of 24 slots used, groups: [Ore]
    #1032 "мій ящик": 3 of 24 slots used, name is not a group, left alone
Would move: 1 stacks
    25 x Material_T2_Ore_Copper: #1031 "Припаси" -> #1129 "Руда"
Nothing was moved, this version only writes the log
```

## Налаштування

Усе лежить у двох текстових файлах. Вони перечитуються під час кожного
сортування, тож перезапускати гру не треба.

| Я хочу… | Де |
| --- | --- |
| змінити групи або їхній порядок | `[groups]` у `chest-sorter.ini` |
| зберегти назви, які я дав ящикам | `rename_my_names = 0` |
| вирішити, які групи ділять ящик | `[affinity]` |
| перекласти або перейменувати групу | `chest-names.csv` |
| вимкнути план | `log_plan = 0` |

Усі параметри з прикладами: **[Налаштування](docs/CONFIGURATION.uk.md)**.

## Запитання

### Чи можу я втратити речі?

Мод змінює лише порядок, у якому гра кладе предмети назад у ящик. Самих
предметів, їхньої кількості та файлів гри він не чіпає. Але це рання версія, тож
тримайте копію сейвів.

### Де лежать сейви?

| | Тека |
| --- | --- |
| Світи | `%USERPROFILE%\Saved Games\keen games\Enshrouded` |
| Персонажі | `<Steam>\userdata\<id>\1203620\remote` |

### Чи працює у спільній грі?

Не перевірено. Сортування виконує сервер, тому на чужому сервері мод,
найімовірніше, не діятиме.

### Що буде після оновлення гри?

Мод шукає потрібні йому функції гри. Якщо якась змінилася, ця частина вимкнеться
сама і напише про це в лог.

### Чи працює з іншими модами?

- **Моди-плагіни `.asi`:** так. Усі вони лежать у `plugins`, і їх завантажує один
  спільний завантажувач.
- **Мод, який сам є файлом `dinput8.dll`:** він займає місце завантажувача.
  Перейменуйте файл того мода на `dinput8Hooked.dll`, а поруч покладіть `dinput8.dll`
  завантажувача. Він запустить і той мод, і плагіни.

## Сумісність

| Мод | Ревізія гри | Збірка Steam | Перевірено |
| --- | --- | --- | --- |
| 0.2.0 і новіші | 1326332 | 27410447 | у грі, одиночний світ, Ultimate ASI Loader 10.1.4 |
| 0.1.0 | 1326332 | 27410447 | лише тести на exe |

## Розробка

Потрібні Visual Studio 2022 з компонентом C++ і CMake 3.21 або новіший.

```
cmake -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Тести можуть використати і вашу копію гри. Вона лише відображається в пам'ять, а
не запускається:

```
build\Release\sorter_tests.exe config\chest-sorter.ini "<тека гри>\enshrouded.exe"
```

| Документ | Про що |
| --- | --- |
| [Налаштування](docs/CONFIGURATION.uk.md) | усі параметри |
| [Internals](docs/INTERNALS.md) | як сортує гра і де втручається мод (англійською) |
| [Releasing](docs/RELEASING.md) | версії та випуски (англійською) |
| [Changelog](CHANGELOG.md) | що змінилося (англійською) |

## Ліцензія

[MIT](LICENSE). Неофіційний мод, не пов'язаний з Keen Games.
