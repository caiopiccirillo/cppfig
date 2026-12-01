#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace cppfig {

/// @brief Converts configuration values to and from their flat text representation.
///
/// Specialize this template for custom types. Both operations are used only
/// during initialization or migration, never by Configuration::Get.
template <typename T>
struct ConfigTraits {
    static auto FromString(std::string_view text) -> std::optional<T> = delete;
    static auto ToString(const T& value) -> std::string = delete;
};

/// @brief Types with complete non-throwing flat-text conversion traits.
template <typename T>
concept Configurable = requires(const T& value, std::string_view text) {
    { ConfigTraits<T>::FromString(text) } -> std::same_as<std::optional<T>>;
    { ConfigTraits<T>::ToString(value) } -> std::same_as<std::string>;
};

namespace detail {

    template <typename T>
    struct IntegerTraits {
        static auto FromString(std::string_view text) -> std::optional<T>
        {
            if (text.empty()) {
                return std::nullopt;
            }
            T value {};
            const char* first = text.data();
            const char* last = std::to_address(text.end());
            const auto result = std::from_chars(first, last, value);
            if (result.ec != std::errc {} || result.ptr != last) {
                return std::nullopt;
            }
            return value;
        }

        static auto ToString(T value) -> std::string
        {
            // Every digit of the largest value, and a sign.
            std::array<char, std::numeric_limits<T>::digits10 + 2> buffer {};
            const auto result = std::to_chars(buffer.data(), std::to_address(buffer.end()), value);
            return std::string(buffer.data(), result.ptr);
        }
    };

    /// Character types hold text, not numbers, so they get no integer traits.
    template <typename T>
    concept CharacterType = std::is_same_v<T, char> || std::is_same_v<T, wchar_t> || std::is_same_v<T, char8_t>
        || std::is_same_v<T, char16_t> || std::is_same_v<T, char32_t>;

    template <typename T>
    concept ConfigurableInteger = std::is_integral_v<T> && !std::is_same_v<T, bool> && !CharacterType<T>;

    /// Floating-point types the standard library can convert with from_chars/to_chars.
    template <typename T>
    concept ConfigurableFloating = std::is_floating_point_v<T> && requires(const char* text, char* buffer, T value) {
        std::from_chars(text, text, value, std::chars_format::general);
        std::to_chars(buffer, buffer, value, std::chars_format::general);
    };

    /// Room for the shortest text that reads back as the same value, for every
    /// floating-point type including long double.
    inline constexpr std::size_t kMaxFloatingTextSize = 160;

    template <typename T>
    struct FloatingTraits {
        static auto FromString(std::string_view text) -> std::optional<T>
        {
            if (text.empty()) {
                return std::nullopt;
            }
            if constexpr (std::is_same_v<T, long double>) {
                // libstdc++ parses long double with code that, for "inf" and
                // "nan", reads past the end of the range. Values are views
                // into larger text, so parse a terminated copy instead. float
                // and double use a parser that stays within the range.
                const std::string terminated(text);
                return Parse(terminated);
            }
            else {
                return Parse(text);
            }
        }

        static auto ToString(T value) -> std::string
        {
            std::array<char, kMaxFloatingTextSize> buffer {};
            const auto result = std::to_chars(buffer.data(), std::to_address(buffer.end()), value, std::chars_format::general);
            return std::string(buffer.data(), result.ptr);
        }

    private:
        static auto Parse(std::string_view text) -> std::optional<T>
        {
            T value {};
            const char* first = text.data();
            const char* last = std::to_address(text.end());
            const auto result = std::from_chars(first, last, value, std::chars_format::general);
            if (result.ec != std::errc {} || result.ptr != last) {
                return std::nullopt;
            }
            return value;
        }
    };

}  // namespace detail

template <>
struct ConfigTraits<bool> {
    static auto FromString(std::string_view text) -> std::optional<bool>
    {
        if (text == "true" || text == "1" || text == "yes" || text == "on") {
            return true;
        }
        if (text == "false" || text == "0" || text == "no" || text == "off") {
            return false;
        }
        return std::nullopt;
    }

    static auto ToString(bool value) -> std::string { return value ? "true" : "false"; }
};

/// Every standard integer type except bool and the character types.
/// Parsing is exact: no sign for unsigned types, no prefixes, no trailing text,
/// and out-of-range values are rejected.
template <detail::ConfigurableInteger T>
struct ConfigTraits<T> : detail::IntegerTraits<T> { };

/// Every floating-point type the standard library can convert exactly.
template <detail::ConfigurableFloating T>
struct ConfigTraits<T> : detail::FloatingTraits<T> { };

template <>
struct ConfigTraits<std::string> {
    static auto FromString(std::string_view text) -> std::optional<std::string> { return std::string(text); }
    static auto ToString(const std::string& value) -> std::string { return value; }
};

/// @brief One enumerator and its name in a .conf file, for EnumTraits.
template <typename E>
    requires std::is_enum_v<E>
struct EnumName {
    E value;
    std::string_view name;
};

namespace detail {

    /// True when no two entries of an EnumTraits table share a name or a value.
    template <const auto& Names>
    [[nodiscard]] consteval auto EnumNamesAreUnique() -> bool
    {
        using Entry = std::ranges::range_value_t<decltype(Names)>;
        return std::ranges::all_of(Names, [](const Entry& entry) {
            return std::ranges::count(Names, entry.name, &Entry::name) == 1 && std::ranges::count(Names, entry.value, &Entry::value) == 1;
        });
    }

}  // namespace detail

/// @brief ConfigTraits for an enum, mapping enumerators to names through a
/// constexpr table. Names are matched exactly; anything else fails to parse.
///
/// @code
/// enum class Level { kDebug, kInfo };
/// inline constexpr std::array<cppfig::EnumName<Level>, 2> kLevelNames { {
///     { .value = Level::kDebug, .name = "debug" },
///     { .value = Level::kInfo, .name = "info" },
/// } };
/// template <>
/// struct cppfig::ConfigTraits<Level> : cppfig::EnumTraits<kLevelNames> { };
/// @endcode
///
/// An enumerator missing from the table is written as its underlying number,
/// which the table then fails to parse back; list every value a setting can hold.
template <const auto& Names>
struct EnumTraits {
    using Entry = std::ranges::range_value_t<decltype(Names)>;
    using value_type = decltype(Entry::value);

    static_assert(std::size(Names) > 0, "EnumTraits needs at least one name");
    static_assert(detail::EnumNamesAreUnique<Names>(), "EnumTraits names and values must each be unique");

    static auto FromString(std::string_view text) -> std::optional<value_type>
    {
        const auto entry = std::ranges::find(Names, text, &Entry::name);
        if (entry == std::ranges::end(Names)) {
            return std::nullopt;
        }
        return entry->value;
    }

    static auto ToString(const value_type& value) -> std::string
    {
        const auto entry = std::ranges::find(Names, value, &Entry::value);
        if (entry != std::ranges::end(Names)) {
            return std::string(entry->name);
        }
        return ConfigTraits<std::underlying_type_t<value_type>>::ToString(static_cast<std::underlying_type_t<value_type>>(value));
    }
};

}  // namespace cppfig
