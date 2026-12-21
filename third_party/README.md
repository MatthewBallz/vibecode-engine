# Исходные зависимости vkengine

Эти файлы входят в Git. Компилятор читает их напрямую из стабильных каталогов
без номера версии. Системные зависимости перечислены в [README](../README.md).

| Каталог | Версия и источник | Назначение | Лицензия |
| --- | --- | --- | --- |
| `imgui/` | [Dear ImGui v1.92.5](https://github.com/ocornut/imgui/tree/v1.92.5) | Панели редактора, SDL3, Vulkan, ввод через std::string | [MIT](imgui/LICENSE.txt) |
| `cgltf/` | [cgltf v1.15](https://raw.githubusercontent.com/jkuhlmann/cgltf/v1.15/cgltf.h) | Импорт GLB | MIT, текст в конце cgltf.h |
| `miniaudio/` | [miniaudio 0.11.23](https://raw.githubusercontent.com/mackron/miniaudio/0.11.23/miniaudio.h) | Звук и микшер | Unlicense или MIT-0, текст в конце miniaudio.h |
| `stb/` | [stb](https://github.com/nothings/stb), stb_image 2.34 и stb_image_write 1.19 | Чтение и запись изображений | MIT или public domain, текст в заголовках |
| `vulkan-headers/` | [Khronos Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers), 1.4.370 | Заголовки C для Vulkan и vk_video | Apache-2.0 или MIT по SPDX в заголовках |

Версии stb и Vulkan указаны по самим заголовкам. Точные исходные коммиты для
них не зафиксированы. Загрузчик и драйвер Vulkan устанавливаются отдельно.

Из [архива ImGui](https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.92.5)
взяты ядро, внутренние заголовки, `imconfig.h`, `imstb_*.h`, пары файлов
`backends/imgui_impl_{sdl3,vulkan}`, `misc/cpp/imgui_stdlib` и лицензия.
SHA-256 архива — `0eb50fe9aeba1a51f96b5843c7f630a32ed2e9362d693c61b87e4fa870cf826d`.

## Проверка и обновление

Из корня репозитория запусти проверку по [SHA256SUMS](SHA256SUMS).

```sh
(cd third_party && sha256sum --check --strict --quiet SHA256SUMS)
```

1. Выбери релиз или коммит в исходном репозитории. Проверь источник и лицензию.
2. Замени только используемые файлы, удали устаревшие. Сохрани лицензии и уведомления
   об авторских правах. Не применяй к этим файлам форматирование проекта.
3. Обнови таблицу и сведения об архиве. Проверь изменения перед пересчётом хешей.
4. Пересоздай список из корня проекта и проверь разницу в Git.

```sh
(cd third_party && find cgltf imgui miniaudio stb vulkan-headers -type f -print0 |
  LC_ALL=C sort -z | xargs -0 sha256sum > SHA256SUMS)
git diff -- third_party/SHA256SUMS
./build.sh rebuild test
```

CI проверяет файлы по списку. Windows сравнивает список с копией в каталоге
сборки для обновления кеша внешних библиотек. Для локальных правок до обновления
списка используй `build.bat rebuild`. Включай исходники, лицензии, документацию
и хеши в один коммит. При поставке бинарников сохраняй требуемые уведомления.
