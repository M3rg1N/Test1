# Проверка поставки

## Файлы

- `include/process_memory.hpp`, `src/process_memory.cpp`: RAII-дескриптор, идентификация процесса и `Read<T>`.
- `include/elf.hpp`, `src/elf.cpp`: независимый разбор ELF32/ELF64 и `DT_SONAME`.
- `include/scanner.hpp`, `src/scanner.cpp`: ограниченное сканирование host-памяти.
- `include/guest_mapping.hpp`, `src/guest_mapping.cpp`: конфигурация сеанса, перевод диапазонов и чтение guest-памяти по предоставленному маппингу.
- `src/main.cpp`: CLI `identity`, `scan`, `probe` и пример тестового чтения.
- `tests/reader_tests.cpp`: изолированные проверки.
- `CMakeLists.txt`, `build.cmd`, `.gitignore`, `README.md`, `VALIDATION.md`.

## Сборка

Рабочий каталог: корень проекта.

Измеренная среда: MSVC **19.52.37032.0**, x64, Visual Studio **18 2026**, Windows SDK **10.0.26100.0**. Генератор сообщил целевую версию установленной Windows **10.0.26300**. Использованы C++20, `/W4 /WX /permissive- /utf-8 /EHsc`.

Точные команды PowerShell, выполненные для конфигурации и сборки:

```powershell
& 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' -S . -B build -G 'Visual Studio 18 2026' -A x64 -DBUILD_TESTING=ON
& 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' --build build --config Release
```

Обе команды завершились с кодом **0**. Получены `build/Release/bs_memory.exe`, `build/Release/memory_reader.lib`, `build/Release/reader_tests.exe`.

Проверен и окончательный `build.cmd`:

```powershell
$env:PATH = 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;' + $env:PATH
& .\build.cmd
exit $LASTEXITCODE
```

Код **0**: конфигурация, сборка Release и CTest выполнены успешно. `build.cmd` сохранён в ASCII/CRLF для cmd.exe; комментарии C++ — на русском.

## Изолированные проверки

```powershell
.\build\Release\reader_tests.exe
& 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe' --test-dir build -C Release --output-on-failure
```

Результат прямого запуска: **`PASS: 75 checks`**, код **0**. CTest: **1/1 passed**, код **0**. Внутренние проверки активны в Release и не зависят от `assert`.

Проверены типизированное чтение, недоступные адреса/страницы, процесс не найден, неверное имя образа, завершение собственного дочернего процесса, ELF32/64, SONAME, повреждённые заголовки, арифметические границы, сигнатура на границе блоков, ограничение сканирования, перевод несмежных host-буферов, разрывы/перекрытия, устаревшая идентичность сеанса, конфигурационный файл и отсутствие публикации частичного guest-чтения.

`ERROR_ACCESS_DENIED` не был воспроизведён отдельным тестом. Проверка SONAME не заменяет проверку принадлежности реальному гостевому процессу.

## Проверка на запущенном HD-Player.exe

```powershell
.\build\Release\bs_memory.exe identity
```

Код **0**. Получены:

```text
host_pid 4560
host_creation 134427940032351657
host_image_size 27242496
host_image_timestamp 1756922423
host_image_base 0x7ff6f1710000
path C:\Program Files\BlueStacks_nxt\HD-Player.exe
```

Это измерения одного сеанса, не значения для повторного использования после перезапуска.

Через локальный `FileVersionInfo` измерены `FileVersion=5.22.104.1008`, `ProductVersion=5.22.104.1008`. Из аргумента `--instance` командной строки процесса получено **`Pie64`**. Поэтому тест не обозначен как проверка на Nougat 64-bit.

Точная команда ограниченного сканирования с сохранением кода приложения:

```powershell
.\build\Release\bs_memory.exe scan --pid 4560 --max-bytes 268435456 --timeout-ms 10000
$scanExitCode = $LASTEXITCODE
Write-Output "APPLICATION_EXIT_CODE=$scanExitCode"
exit $scanExitCode
```

Результат последнего запуска:

```text
candidates=0 bytes_attempted=268435456 bytes_read=268435456 failed_bytes=0 next_address=0x1ee0c5a9000
complete=no reason=Read budget reached
APPLICATION_EXIT_CODE=3
```

Прочитано **256 MiB** host-памяти без отказов. Сканирование остановлено по заданному бюджету; остальные диапазоны не исследованы. База `libil2cpp.so` в реальном Android-процессе **не найдена и не подтверждена**. Изменяемая память между двумя ограниченными проходами дала другой `next_address`; это не стабильный адрес библиотеки.

## Что не проверено и чего не хватает

На реальном **Nougat 64-bit** не запускал. В игре не проверял. Чтение реального гостевого поля `libil2cpp.so` и реальная трансляция guest VA → host VA не проверены. Перевод проверен на собственных синтетических буферах, не выданных за адреса BlueStacks.

Для проверки именно запрошенного сценария нужны работающий инстанс Nougat 64-bit, идентичность гостевого процесса, guest VA его ELF-заголовка и подтверждённая таблица соответствия guest VA ↔ host VA для текущего сеанса и всех `PT_LOAD` библиотеки. Для произвольного тестового поля также нужен его установленный ELF virtual address и ожидаемый тип. Затем можно выполнить `probe --mapping <реальный файл>`; без `--offset` тестовым значением служит ELF magic.

Если таблицы трансляции нет, кратчайшая корректная альтернатива — измерить библиотеку из собственного Android-приложения через его `/proc/self/maps` и `dl_iterate_phdr`, экспортируя нужные значения из гостевой среды. Это подтверждает guest-адреса, но само по себе не устанавливает host-адреса. Источники и границы метода приведены в README.
