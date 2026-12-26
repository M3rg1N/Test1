#pragma once
#include "elf.hpp"
#include <array>
#include <filesystem>
#include <string_view>

namespace bs {
class ProcessMemory;
class GuestMapping;
namespace metadata {
// Схема Unity 2022.3.8f1, vm/GlobalMetadataFileInternals.h, little-endian.
enum SectionId : std::size_t {
    StringLiteral, // Дескрипторы литералов
    StringLiteralData, // Байты литералов
    Strings, // Строки имён UTF-8
    Events, // События
    Properties, // Свойства
    Methods, // Методы
    ParameterDefaultValues, // Значения параметров по умолчанию
    FieldDefaultValues, // Значения полей по умолчанию
    DefaultData, // Данные значений по умолчанию
    FieldMarshaledSizes, // Размеры полей при маршалинге
    Parameters, // Параметры методов
    Fields, // Определения полей
    GenericParameters, // Параметры обобщений
    GenericParameterConstraints, // Ограничения обобщений
    GenericContainers, // Контейнеры обобщений
    NestedTypes, // Индексы вложенных типов
    Interfaces, // Реализованные интерфейсы
    VtableMethods, // Закодированные методы виртуальной таблицы
    InterfaceOffsets, // Смещения интерфейсов
    TypeDefinitions, // Определения типов
    Images, // Образы сборок
    Assemblies, // Сборки
    FieldRefs, // Ссылки на поля
    ReferencedAssemblies, // Ссылки на сборки
    AttributeData, // Содержимое атрибутов
    AttributeDataRange, // Границы атрибутов
    UnresolvedIndirectCallParameterTypes, // Типы параметров косвенных вызовов
    UnresolvedIndirectCallParameterRanges, // Диапазоны параметров косвенных вызовов
    WindowsRuntimeTypeNames, // Имена типов WinRT
    WindowsRuntimeStrings, // Строки WinRT
    ExportedTypeDefinitions, // Экспортированные типы
    SectionCount
};
struct Section {
    std::int32_t offset; // В байтах от начала файла
    std::int32_t size;   // Длина в байтах
};
struct Header {
    std::uint32_t magic; // Сигнатура файла
    std::int32_t version; // Версия сериализации
    std::array<Section, SectionCount> sections; // Порядок задан SectionId
};
struct Literal {
    std::uint32_t length; // Число байтов, возможны встроенные нули
    std::int32_t dataIndex; // Начало в StringLiteralData
};
struct FieldDef {
    std::int32_t nameIndex; // Имя в Strings
    std::int32_t typeIndex; // Индекс в таблице типов регистрации
    std::uint32_t token; // Токен поля внутри образа
};
struct TypeDef {
    std::int32_t nameIndex; // Имя в Strings
    std::int32_t namespaceIndex; // Пространство имён в Strings
    std::int32_t byvalTypeIndex; // Индекс типа при передаче по значению
    std::int32_t declaringTypeIndex; // Внешний тип
    std::int32_t parentIndex; // Базовый тип
    std::int32_t elementTypeIndex; // Тип элемента
    std::int32_t genericContainerIndex; // Контейнер обобщения
    std::uint32_t flags; // Атрибуты типа
    std::int32_t fieldStart; // Первое поле
    std::int32_t methodStart; // Первый метод
    std::int32_t eventStart; // Первое событие
    std::int32_t propertyStart; // Первое свойство
    std::int32_t nestedTypesStart; // Первый вложенный тип
    std::int32_t interfacesStart; // Первый интерфейс
    std::int32_t vtableStart; // Первый слот виртуальной таблицы
    std::int32_t interfaceOffsetsStart; // Первая запись смещений интерфейсов
    std::uint16_t methodCount; // Число методов
    std::uint16_t propertyCount; // Число свойств
    std::uint16_t fieldCount; // Число собственных полей
    std::uint16_t eventCount; // Число событий
    std::uint16_t nestedCount; // Число вложенных типов
    std::uint16_t vtableCount; // Число слотов
    std::uint16_t interfaceCount; // Число интерфейсов
    std::uint16_t offsetCount; // Число смещений интерфейсов
    std::uint32_t bitfield; // Упаковка и признаки типа
    std::uint32_t token; // Токен типа внутри образа
};
static_assert(sizeof(Header)==256 && sizeof(TypeDef)==88 && sizeof(FieldDef)==12 && sizeof(Literal)==8);
struct Field {
    FieldDef def;
    std::string name;
    std::uint64_t recordOffset; // Адрес записи в файле, не в объекте
    std::optional<std::string> typeName;
    std::optional<std::uint32_t> instanceOffset; // Байты от начала экземпляра
};
struct Type {
    TypeDef def;
    std::string name, nameSpace;
};
struct Metadata {
    Header header;
    std::vector<Type> types;
    std::vector<Field> fields;
    std::vector<std::size_t> Find(std::string_view name) const;
    std::span<const Field> FieldsOf(std::size_t typeIndex) const;
};
// read получает смещение от magic и возвращает true только при полном чтении.
std::optional<Metadata> Parse(const ReadBytes& read, std::uint64_t size, std::string& error);
bool ApplyLayout(Metadata&, const std::filesystem::path&, std::string& error);
std::optional<Metadata> FromFile(const std::filesystem::path&, std::string& error);
std::optional<Metadata> FromGuest(ProcessMemory&, const GuestMapping&, std::uint64_t base,
                                  std::uint64_t size, std::string& error);
}
}
