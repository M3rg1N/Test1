# IL2CPP metadata v29

Сборка из корня проекта в PowerShell с MSVC x64, Windows SDK и CMake 3.24+ в PATH.

```powershell
.\build.cmd
.\build\Release\bs_metadata.exe .\global-metadata.dat Player
.\build\Release\bs_metadata.exe .\global-metadata.dat '*'
.\build\Release\bs_metadata.exe build\synthetic-v29.dat Player build\synthetic-layout.tsv
```

По умолчанию запрос Player. Точное имя чувствительно к регистру, выводятся все совпадения. Звёздочка выводит все типы. Для Actor и GameManager замените Player. Вывод UTF-8. Коды выхода 0 — найдено, 1 — ошибка чтения или формата, 2 — неверные аргументы, 3 — совпадений нет. Последний пример использует только данные, создаваемые metadata_tests в каталоге сборки.

## Библиотека memory_reader

```cpp
#include "metadata.hpp"
#include <iostream>

bool PrintPlayer(const bs::metadata::Metadata& data) {
    auto matches = data.Find("Player");
    for (auto i : matches) {
        const auto& t = data.types[i];
        std::cout << i << " " << t.nameSpace << " " << t.name << '\n';
        for (const auto& f : data.FieldsOf(i)) {
            std::cout << f.name << " typeIndex=" << f.def.typeIndex
                      << " type=" << f.typeName.value_or("unknown")
                      << " instance_offset=";
            if (f.instanceOffset) std::cout << *f.instanceOffset;
            else std::cout << "unknown";
            std::cout << '\n';
        }
    }
    return !matches.empty();
}

bool ReadPlayer(bs::ProcessMemory& process, const bs::GuestMapping& mapping,
                std::uint64_t metadataBase, std::uint64_t metadataLength) {
    std::string error;
    auto data = bs::metadata::FromGuest(process, mapping, metadataBase, metadataLength, error);
    if (!data) { std::cerr << error << '\n'; return false; }
    return PrintPlayer(*data);
}
```

Для файла используется bs::metadata::FromFile(path, error). Универсальная точка входа Parse(read, size, error) принимает bs::ReadBytes со смещением в байтах от начала magic. Callback обязан заполнить весь буфер при true. Требуется стабильный источник на время разбора. FromGuest принимает гостевой VA начала отображения **самого dat** и точную длину. Все байты отображения должны покрываться переданной картой. Адрес ELF, load bias и размер libil2cpp.so не определяют эти параметры. Снимок живой памяти не атомарен.

## Границы формата

Использована схема Unity 2022.3.8f1 из [GlobalMetadataFileInternals.h](https://github.com/MlgmXyysd/libil2cpp/blob/master/libil2cpp/Unity_2022.3/2022.3.8f1/vm/GlobalMetadataFileInternals.h). Поддержан обычный little-endian v29 с заголовком 256 байт. Для иной версии требуется отдельная схема заголовка, размеров записей и индексов с образцом из соответствующей сборки. Другие номера отвергаются. Модифицированный формат с тем же номером нельзя надёжно распознать только по magic и версии.

Проверяются границы, пересечения и кратность размеров 31 секции, диапазоны литералов, ссылки на имена, диапазоны членов TypeDef и принадлежность полей. Содержимое неиспользуемых таблиц, токены и ссылки во внешние таблицы полностью не верифицируются. Ограничения парсера — до 1 млн типов, 3 млн полей, 4 млн литералов, по 128 МиБ на strings и суммарный бюджет имён, 65535 байт на имя.

Имена берутся из Strings. StringLiteral описывает литералы программы. Выводятся собственные поля, включая статические, без обхода родителей. record_file_offset обозначает начало FieldDef в dat. При прямом совпадении typeIndex с byvalTypeIndex выводится имя определения. Для остальных индексов нужен внешний источник. Таблицы types и fieldOffsets входят в [Il2CppMetadataRegistration](https://github.com/MlgmXyysd/libil2cpp/blob/master/libil2cpp/Unity_2022.3/2022.3.8f1/il2cpp-class-internals.h).

## Необязательный импорт раскладки

ApplyLayout принимает доверенный TSV до 16 МиБ из той же сборки и ABI. UTF-8 без BOM и заголовка, одна строка на поле, девять колонок через табуляцию. Числа десятичные.

1. Глобальный индекс TypeDef с нуля.
2. Глобальный индекс FieldDef с нуля.
3. Токен TypeDef.
4. Токен FieldDef.
5. typeIndex поля.
6. Имя поля.
7. Смещение в байтах от начала экземпляра или дефис для неизвестного, статического либо константного поля.
8. Размер экземпляра в байтах или 0 при дефисе.
9. Полное имя типа поля.

Разрешён частичный список. Совпадение индексов, токенов и имён не доказывает идентичность сборки. Сверьте происхождение экспорта, платформу и ABI до импорта. Проверяется попадание начала поля в экземпляр, ширина поля извне неизвестна. При ошибке изменения не применяются. Нулевое смещение сохраняется. Автоматического извлечения раскладки из ELF нет.
