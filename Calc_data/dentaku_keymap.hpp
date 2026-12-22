#pragma once
#include <array>
#include <cstdint>

namespace dentaku::keypad {
enum class Action { Command, Home, Execute, Shift, Alpha, Custom1, Custom2 };
struct Binding {
    const char *label;
    const char *command;
    Action action = Action::Command;
};
// KEY1..57 legends follow the shared 57 + independent power layout.
// KEY58..64 are outside the populated keyboard.
// TCA8418 has a fixed ten-column stride: ROW0/COL0=1, ROW1/COL0=11.
inline constexpr std::array<Binding, 64> bindings{{{"SHIFT", "", Action::Shift},
                                                   {"ALPHA", "", Action::Alpha},
                                                   {"KEY3", "", Action::Custom1},
                                                   {"KEY4", "", Action::Custom2},
                                                   {"HOME", "menu"},
                                                   {"UP", "up"},
                                                   {"HIST", "history"},
                                                   {"LEFT", "left"},
                                                   {"RIGHT", "right"},
                                                   {"BACK", "cancel"},
                                                   {"VARS", "vars"},
                                                   {"DOWN", "down"},
                                                   {"GRAPH", "graph"},
                                                   {"a/b", "frac"},
                                                   {"sqrt", "root"},
                                                   {"x^y", "power"},
                                                   {"log", "function log"},
                                                   {"ln", "function ln"},
                                                   {"Abs", "function abs"},
                                                   {"sin", "function sin"},
                                                   {"cos", "function cos"},
                                                   {"tan", "function tan"},
                                                   {"(", "text ("},
                                                   {")", "text )"},
                                                   {",", "text ,"},
                                                   {"x", "text x"},
                                                   {"pi", "text pi"},
                                                   {"i", "text i"},
                                                   {"[", "text ["},
                                                   {"]", "text ]"},
                                                   {"=", "text ="},
                                                   {"d/dx", "diff"},
                                                   {"INTEGRAL", "integral"},
                                                   {"nPr", "function npr"},
                                                   {"nCr", "function ncr"},
                                                   {"n!", "function factorial"},
                                                   {"S<=>D", "resultformat toggle"},
                                                   {"7", "text 7"},
                                                   {"8", "text 8"},
                                                   {"9", "text 9"},
                                                   {"DEL", "del"},
                                                   {"AC", "clear"},
                                                   {"4", "text 4"},
                                                   {"5", "text 5"},
                                                   {"6", "text 6"},
                                                   {"*", "text *"},
                                                   {"/", "text /"},
                                                   {"1", "text 1"},
                                                   {"2", "text 2"},
                                                   {"3", "text 3"},
                                                   {"+", "text +"},
                                                   {"-", "text -"},
                                                   {"0", "text 0"},
                                                   {".", "text ."},
                                                   {"x10^n", "times10"},
                                                   {"Ans", "text A1"},
                                                   {"EXE", "exe"},
                                                   {"--", ""},
                                                   {"--", ""},
                                                   {"--", ""},
                                                   {"--", ""},
                                                   {"--", ""},
                                                   {"--", ""},
                                                   {"--", ""}}};
inline constexpr const Binding *binding(std::uint8_t key) {
    return key >= 1 && key <= bindings.size() ? &bindings[key - 1] : nullptr;
}
// KEY1..57 physical positions from the current schematic; KEY65 is BQ TS/MR.
// TCA event codes use a ten-column stride and are not physical KEY numbers.
inline constexpr std::array<std::uint8_t, 57> physicalEvents{
    {1,  2,  3,  4,  5,  6,  20, 7,  8,  70, 19, 9,  69, 18, 28, 38, 48, 58, 68,
     17, 27, 37, 47, 57, 67, 16, 26, 36, 46, 56, 66, 15, 25, 35, 45, 55, 65, 14,
     24, 34, 54, 64, 13, 23, 33, 53, 63, 12, 22, 32, 52, 62, 11, 21, 31, 51, 61}};
inline constexpr auto matrixKeys = [] {
    std::array<std::uint8_t, 71> result{};
    for (std::size_t i = 0; i < physicalEvents.size(); ++i)
        result[physicalEvents[i]] = std::uint8_t(i + 1);
    return result;
}();
inline constexpr std::uint8_t keyForMatrixEvent(std::uint8_t event) {
    return event < matrixKeys.size() ? matrixKeys[event] : 0;
}
} // namespace dentaku::keypad
