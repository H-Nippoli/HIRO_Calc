#pragma once
#include "dentaku_config.hpp"
#include "control_style.hpp"
#include "number_format.hpp"
#include "result_format.hpp"
#include "history_time.hpp"
#include "battery_indicator.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <iterator>
#include <functional>
#include <string>
#include <stdexcept>
#include <vector>

namespace dentaku::ui {
enum class Screen {
    Calculate,
    Graph,
    History,
    Settings,
    Home,
    Science,
    Licenses,
    Advanced,
    Keymap,
    Units,
    SdApps,
    Storage,
    Clock,
    Debug,
    DeviceInfo,
    Memory
};
enum class GraphAction {
    None,
    ZoomOut,
    AutoScale,
    ZoomIn,
    EditFunctions,
    PanLeft,
    PanRight,
    PanUp,
    PanDown,
    Tools,
    ResetView
};
enum class Setting {
    Memory,
    Appearance,
    Brightness,
    MathText,
    CursorBlink,
    IdleGifTimeout,
    NumericMode,
    ResultFormat,
    AngleUnit,
    PiHandling,
    ImaginaryUnit,
    Derivative,
    Clock,
    Storage,
    UsbPower,
    Keymap,
    Calibration,
    DeviceInfo,
    Debug,
    Licenses,
    Count
};
enum class SettingAction {
    None,
    CalibrationTest,
    Licenses,
    Keymap,
    Storage,
    Clock,
    Debug,
    DeviceInfo,
    Memory
};
struct HistoryEntry {
    std::string input, result, conditions;
    std::string parameters;
    int64_t timestampUtc = 0;
    int16_t timezoneOffsetMinutes = 0;
};
struct Palette {
    uint16_t background, panel, raised, border, text, muted, accent, warning;
    uint16_t positive, danger, disabled, selection;
};
constexpr uint16_t rgb565(unsigned r, unsigned g, unsigned b) {
    return uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}
constexpr uint16_t mix565(uint16_t base, uint16_t tint, unsigned weight) {
    return uint16_t(
        (((((base >> 11) & 31) * (16 - weight) + ((tint >> 11) & 31) * weight) / 16) << 11) |
        (((((base >> 5) & 63) * (16 - weight) + ((tint >> 5) & 63) * weight) / 16) << 5) |
        (((base & 31) * (16 - weight) + (tint & 31) * weight) / 16));
}
inline Palette palette(bool light) {
    return light ? Palette{rgb565(237, 242, 249), rgb565(255, 255, 255), rgb565(222, 233, 246),
                           rgb565(148, 166, 190), rgb565(18, 34, 56),    rgb565(69, 90, 117),
                           rgb565(0, 92, 145),    rgb565(133, 76, 0),    rgb565(0, 105, 70),
                           rgb565(177, 34, 58),   rgb565(82, 105, 133),  rgb565(222, 233, 246)}
                 : Palette{rgb565(11, 16, 27),    rgb565(20, 29, 44),    rgb565(29, 42, 61),
                           rgb565(57, 73, 96),    rgb565(240, 245, 255), rgb565(171, 188, 209),
                           rgb565(80, 211, 238),  rgb565(255, 199, 92),  rgb565(101, 224, 164),
                           rgb565(255, 135, 151), rgb565(102, 118, 138), rgb565(29, 50, 70)};
}
inline uint16_t appAccent(Screen screen, bool light, bool surface = false) {
    switch (screen) {
    case Screen::Advanced:
        return light ? rgb565(101, 54, 166) : rgb565(191, 168, 255);
    case Screen::Units:
        return light ? rgb565(0, 107, 86) : rgb565(98, 223, 181);
    case Screen::History:
        return light ? rgb565(130, 76, 0) : rgb565(255, 204, 110);
    case Screen::Graph:
        return surface ? (light ? rgb565(162, 38, 103) : rgb565(255, 155, 196))
                       : (light ? rgb565(0, 94, 163) : rgb565(116, 194, 255));
    case Screen::Science:
        return light ? rgb565(57, 105, 24) : rgb565(137, 213, 133);
    case Screen::SdApps:
        return light ? rgb565(160, 61, 22) : rgb565(255, 174, 130);
    case Screen::Settings:
    case Screen::Keymap:
    case Screen::Licenses:
    case Screen::Clock:
    case Screen::DeviceInfo:
    case Screen::Debug:
        return light ? rgb565(62, 87, 125) : rgb565(176, 197, 222);
    default:
        return palette(light).accent;
    }
}
// Geometry is shared by drawing, touch and physical-key focus handling.
struct ShellGeometry {
    static constexpr int headerHeight = 24, tabHeight = 26, contentTop = 28;
    int width = config::width, height = config::height;
    int top = contentTop, margin = 10, footer = 22;
    int settingsRowHeight = 32;
    int graphHeight() const {
        return height - top - footer - 24;
    }
    int editorHeight() const {
        return (height - top - footer) / 2;
    }
    int resultTop() const {
        return top + editorHeight() + 2;
    }
    // Keep ten visible pixels below mathematical content, plus two for strokes.
    int editorMathHeight() const {
        return std::max(8, editorHeight() - 41);
    }
    int resultMathHeight() const {
        return std::max(8, height - footer - resultTop() - 41);
    }
    int historyRows() const {
        return 4;
    }
    int historyRowHeight() const {
        return std::max(1, (historyNavigationTop() - top) / historyRows());
    }
    int historyNavigationTop() const {
        return actionBarTop(*this);
    }
};
class CalculatorShell {
  public:
    static constexpr std::size_t settingCount = static_cast<std::size_t>(Setting::Count);
    static constexpr std::size_t settingIndex(Setting setting) {
        return static_cast<std::size_t>(setting);
    }
    inline static constexpr std::array<Screen, 10> homeScreens{
        {Screen::Calculate, Screen::Advanced, Screen::Units, Screen::History, Screen::Graph,
         Screen::Graph, Screen::Science, Screen::Settings, Screen::SdApps, Screen::Storage}};
    static constexpr std::size_t homePageSize = 8;
    std::size_t homePageStart() const {
        return selection / homePageSize * homePageSize;
    }
    static constexpr std::size_t homeIndex(Screen screen) {
        for (std::size_t i = 0; i < homeScreens.size(); ++i)
            if (homeScreens[i] == screen)
                return i;
        return 0;
    }
    Screen screen = Screen::Home;
    bool light = false, largeMath = false, cursorBlink = true;
    unsigned idleGifSeconds = 300;
    unsigned brightness = 10;
    bool backlightAvailable = true;
    bool sdReady = false, busy = false, statusError = false;
    bool graphSurface = false;
    bool engineeringImaginary = false, certifiedNumbers = false, degrees = false;
    bool piNumeric = false;
    bool decimalResults = false, resultRounded = false;
    unsigned certifiedDigits = 32;
    bool graphAreaMode = false;
    unsigned surfaceGesture = 0;     // trace, rotate, move
    unsigned keyMode = 0;            // Exclusive latched mode; KEY1..4, normal = 0.
    std::uint8_t alphaModifiers = 0; // bit0: next capital, bit1: next Greek letter.
    bool usbAdapterPower = false;
    bool usbStorage = false;
    bool internalStorage = false;
    std::size_t selection = 0;
    unsigned derivativeNotation = DENTAKU_DERIVATIVE_NOTATION;
    std::string status = "Ready";
    BatteryIndicator battery;
    ShellGeometry geometry;
    Palette colors() const {
        auto p = palette(light);
        p.accent = appAccent(screen, light, graphSurface);
        p.selection = mix565(p.panel, p.accent, light ? 2 : 3);
        return p;
    }
    const std::deque<HistoryEntry> &history() const {
        return history_;
    }
    std::size_t historySize() const {
        return historyReader_ ? externalHistoryCount_ + history_.size() : history_.size();
    }
    HistoryEntry historyEntry(std::size_t index, bool parameters = false) const {
        if (index < history_.size()) {
            const auto &e = history_.at(index);
            return {e.input,        e.result,
                    e.conditions,   parameters ? e.parameters : "",
                    e.timestampUtc, e.timezoneOffsetMinutes};
        }
        if (historyReader_ && index - history_.size() < externalHistoryCount_)
            return historyReader_(index - history_.size(), parameters);
        throw std::out_of_range("History reference outside history");
    }
    void archiveHistory(std::size_t count, std::function<HistoryEntry(std::size_t)> reader) {
        externalHistoryCount_ = count;
        historyReader_ = [reader = std::move(reader)](std::size_t i, bool) { return reader(i); };
        std::deque<HistoryEntry>().swap(history_);
        historyBytes_ = 0;
        selection = 0;
    }
    void attachHistoryArchive(std::size_t count, std::function<HistoryEntry(std::size_t)> reader) {
        externalHistoryCount_ = count;
        historyReader_ = [reader = std::move(reader)](std::size_t i, bool) { return reader(i); };
    }
    void attachHistoryArchive(std::size_t count,
                              std::function<HistoryEntry(std::size_t, bool)> reader) {
        externalHistoryCount_ = count;
        historyReader_ = std::move(reader);
    }
    void archiveHistory(std::size_t count, std::function<HistoryEntry(std::size_t, bool)> reader) {
        attachHistoryArchive(count, std::move(reader));
        std::deque<HistoryEntry>().swap(history_);
        historyBytes_ = 0;
        selection = 0;
    }
    void acknowledgeOldestHistory() {
        if (history_.empty())
            return;
        const auto &entry = history_.back();
        historyBytes_ -= entry.input.size() + entry.result.size() + entry.conditions.size() +
                         entry.parameters.size();
        history_.pop_back();
    }
    std::size_t historyBytes() const {
        return historyBytes_;
    }
    void detachHistoryArchive() {
        externalHistoryCount_ = 0;
        historyReader_ = {};
        selection = 0;
    }
    void navigate(Screen next) {
        screen = next;
        selection = 0;
        statusError = false;
    }
    void move(int delta) {
        std::size_t count = screen == Screen::Home      ? homeScreens.size()
                            : screen == Screen::History ? historySize()
                                                        : settingCount;
        if (!count) {
            selection = 0;
            return;
        }
        selection = static_cast<std::size_t>(std::clamp(int(selection) + delta, 0, int(count) - 1));
    }
    void moveHome(int horizontal, int vertical) {
        if (screen != Screen::Home || homeScreens.empty())
            return;
        constexpr std::size_t columns = 2;
        if (vertical < 0) {
            if (selection >= columns)
                selection -= columns;
        } else if (vertical > 0) {
            const auto nextRow = (selection / columns + 1) * columns;
            if (nextRow < homeScreens.size()) {
                const auto nextPage = homePageStart() + homePageSize;
                if (nextRow >= nextPage && nextPage < homeScreens.size())
                    selection = nextPage;
                else
                    selection = std::min(nextRow + selection % columns, homeScreens.size() - 1);
            }
        } else if (horizontal < 0) {
            if (selection % columns)
                --selection;
        } else if (horizontal > 0) {
            if (selection % columns == 0 && selection + 1 < homeScreens.size())
                ++selection;
        }
    }
    void addHistory(std::string input, std::string result, std::string conditions,
                    std::string parameters = {}, int64_t timestampUtc = 0,
                    int16_t timezoneOffsetMinutes = 0) {
        HistoryEntry entry{std::move(input),      std::move(result), std::move(conditions),
                           std::move(parameters), timestampUtc,      timezoneOffsetMinutes};
        auto bytes = entry.input.size() + entry.result.size() + entry.conditions.size() +
                     entry.parameters.size();
        if (bytes > 524256)
            return;
        history_.push_front(std::move(entry));
        historyBytes_ += bytes;
        while (history_.size() > config::historyEntries ||
               historyBytes_ > std::max(config::historyBytes, bytes)) {
            const auto &old = history_.back();
            historyBytes_ -= old.input.size() + old.result.size() + old.conditions.size() +
                             old.parameters.size();
            history_.pop_back();
        }
        selection = 0;
    }
    bool handleSettingsNavigation(int horizontal, int vertical) {
        if (screen != Screen::Settings || (!horizontal && !vertical))
            return false;
        if (vertical)
            move(vertical < 0 ? -1 : 1);
        return true;
    }
    struct HomeTile {
        int x, y, width, height;
    };
    HomeTile homeTile(std::size_t index) const {
        const int rowHeight = (geometry.historyNavigationTop() - geometry.top - 8) / 4;
        const int columnWidth = (geometry.width - 18) / 2;
        index %= homePageSize;
        return {6 + int(index % 2) * (columnWidth + 6), geometry.top + int(index / 2) * rowHeight,
                columnWidth, rowHeight - 6};
    }
    bool selectedHomeTileTouch(int x, int y) const {
        if (screen != Screen::Home || selection >= homeScreens.size())
            return false;
        const auto tile = homeTile(selection);
        return x >= tile.x && x < tile.x + tile.width && y >= tile.y && y < tile.y + tile.height;
    }
    bool touchNavigation(int x, int y) {
        if (x < 0 || x >= geometry.width || y < 0 || y >= geometry.height)
            return false;
        if (x >= geometry.width - 36 && y < 24) {
            navigate(Screen::Home);
            return true;
        }
        if (screen == Screen::Home) {
            if (y >= actionBarTop(geometry) && y < geometry.height - geometry.footer) {
                if (previousControl(geometry).contains(x, y)) {
                    if (homePageStart())
                        selection = homePageStart() - homePageSize;
                    return true;
                }
                if (nextControl(geometry).contains(x, y)) {
                    if (homePageStart() + homePageSize < homeScreens.size())
                        selection = homePageStart() + homePageSize;
                    return true;
                }
                return false;
            }
            for (std::size_t i = homePageStart();
                 i < std::min(homePageStart() + homePageSize, homeScreens.size()); ++i) {
                auto tile = homeTile(i);
                if (x >= tile.x && x < tile.x + tile.width && y >= tile.y &&
                    y < tile.y + tile.height) {
                    selection = i;
                    return true;
                }
            }
            return false;
        }
        const int navigationTop = geometry.historyNavigationTop();
        if ((screen == Screen::History ||
             (screen == Screen::Settings && settingCount > std::size_t(listRows()))) &&
            y >= navigationTop && (y < geometry.height - geometry.footer)) {
            if (backControl(geometry).contains(x, y)) {
                navigate(Screen::Home);
                return true;
            }
            if (previousControl(geometry).contains(x, y)) {
                if (pageStart() > 0)
                    move(-listRows());
                return true;
            }
            if (nextControl(geometry).contains(x, y)) {
                const auto count = screen == Screen::History ? historySize() : settingCount;
                if (pageStart() + std::size_t(listRows()) < count)
                    move(listRows());
                return true;
            }
            return false;
        }
        if ((screen == Screen::History || screen == Screen::Settings) && y >= geometry.top &&
            y < navigationTop) {
            int row =
                (y - geometry.top) / (screen == Screen::Settings ? geometry.settingsRowHeight
                                                                 : geometry.historyRowHeight());
            if (row >= listRows())
                return false;
            std::size_t index = pageStart() + row;
            std::size_t count = screen == Screen::Home      ? homeScreens.size()
                                : screen == Screen::History ? historySize()
                                                            : settingCount;
            if (index < count) {
                selection = index;
                return true;
            }
        }
        return false;
    }
    bool selectedListItemTouch(int x, int y) const {
        if ((screen != Screen::Settings && screen != Screen::History) || x < 0 ||
            x >= geometry.width || y < geometry.top || y >= geometry.historyNavigationTop())
            return false;
        const auto row = std::size_t((y - geometry.top) / (screen == Screen::Settings
                                                               ? geometry.settingsRowHeight
                                                               : geometry.historyRowHeight()));
        const auto count = screen == Screen::Settings ? settingCount : historySize();
        return row < std::size_t(listRows()) && pageStart() + row < count &&
               pageStart() + row == selection;
    }
    GraphAction graphAction(int x, int y) const {
        if (x < 0 || x >= geometry.width || screen != Screen::Graph || y < geometry.height - 46 ||
            y >= geometry.height - 22)
            return GraphAction::None;
        const GraphAction actions[] = {GraphAction::EditFunctions, GraphAction::PanLeft,
                                       GraphAction::PanRight,      GraphAction::PanUp,
                                       GraphAction::PanDown,       GraphAction::Tools,
                                       GraphAction::ResetView,     GraphAction::ZoomOut,
                                       GraphAction::AutoScale,     GraphAction::ZoomIn};
        return actions[x * 10 / geometry.width];
    }
    template <class Canvas> void graphControls(Canvas &c, bool surface = false) const {
        auto p = colors();
        const char *names[] = {"F(x)", "<", ">", "^", "v", "OPT", "HOME", "-", "AUTO", "+"};
        if (surface) {
            names[0] = "Fxy";
            names[5] = "XYZ";
        }
        for (int i = 0; i < int(std::size(names)); ++i) {
            int x = i * geometry.width / 10;
            int width = (i + 1) * geometry.width / 10 - x;
            paintButton(c, {x + 1, geometry.height - 46, width - 2, 22}, names[i], p, true,
                        i == 0 || i == 5);
        }
    }
    int listRows() const {
        return screen == Screen::Settings
                   ? std::max(1, (geometry.historyNavigationTop() - geometry.top) /
                                     geometry.settingsRowHeight)
                   : geometry.historyRows();
    }
    std::size_t pageStart() const {
        return selection / static_cast<std::size_t>(listRows()) * listRows();
    }
    SettingAction activateSetting() {
        switch (static_cast<Setting>(selection)) {
        case Setting::Memory:
            return SettingAction::Memory;
        case Setting::Appearance:
            light = !light;
            break;
        case Setting::Brightness:
            if (backlightAvailable)
                brightness = brightness >= 10 ? 1 : std::max(1u, brightness + 1);
            break;
        case Setting::MathText:
            largeMath = !largeMath;
            break;
        case Setting::CursorBlink:
            cursorBlink = !cursorBlink;
            break;
        case Setting::IdleGifTimeout: {
            constexpr unsigned choices[] = {0, 30, 60, 120, 300, 600, 1800};
            std::size_t choice = 0;
            while (choice + 1 < std::size(choices) && choices[choice] != idleGifSeconds)
                ++choice;
            idleGifSeconds = choices[(choice + 1) % std::size(choices)];
            break;
        }
        case Setting::NumericMode:
            if (!certifiedNumbers) {
                certifiedNumbers = true;
                certifiedDigits = 32;
            } else if (certifiedDigits == 32)
                certifiedDigits = 48;
            else
                certifiedNumbers = false;
            break;
        case Setting::ResultFormat:
            decimalResults = !decimalResults;
            break;
        case Setting::AngleUnit:
            degrees = !degrees;
            break;
        case Setting::PiHandling:
            piNumeric = !piNumeric;
            break;
        case Setting::ImaginaryUnit:
            engineeringImaginary = !engineeringImaginary;
            break;
        case Setting::Derivative:
            derivativeNotation = (derivativeNotation + 1) % 3;
            break;
        case Setting::UsbPower:
            usbAdapterPower = !usbAdapterPower;
            break;
        case Setting::Clock:
            return SettingAction::Clock;
        case Setting::DeviceInfo:
            return SettingAction::DeviceInfo;
        case Setting::Debug:
            return SettingAction::Debug;
        case Setting::Storage:
            return SettingAction::Storage;
        case Setting::Keymap:
            return SettingAction::Keymap;
        case Setting::Calibration:
            return SettingAction::CalibrationTest;
        case Setting::Licenses:
            return SettingAction::Licenses;
        default:
            break;
        }
        return SettingAction::None;
    }
    template <class Canvas>
    static void icon(Canvas &c, unsigned item, int x, int y, uint16_t color) {
        if (item == 2 || item == 3) {
            c.fillRect(x, y, 1, 15, color);
            c.fillRect(x, y + 14, 15, 1, color);
            for (int i = 1; i < 14; ++i)
                c.fillRect(x + i, y + 11 - (i < 7 ? i : 14 - i), 1, 2, color);
            if (item == 3)
                c.fillRect(x + 7, y, 1, 14, color);
        } else {
            c.fillRect(x, y, 14, 1, color);
            c.fillRect(x, y + 14, 14, 1, color);
            c.fillRect(x, y, 1, 15, color);
            c.fillRect(x + 13, y, 1, 15, color);
            if (item == 0) {
                c.fillRect(x + 3, y + 3, 8, 2, color);
                for (int j = 0; j < 2; ++j)
                    for (int i = 0; i < 3; ++i)
                        c.fillRect(x + 3 + i * 3, y + 8 + j * 3, 2, 2, color);
            } else
                for (int i = 0; i < 3; ++i)
                    c.fillRect(x + 3, y + 4 + i * 3, 8, 1, color);
        }
    }
    template <class Canvas>
    static void appIcon(Canvas &c, Screen app, int x, int y, uint16_t color, bool surface = false) {
        if (app == Screen::Graph) {
            icon(c, surface ? 3 : 2, x, y, color);
            return;
        }
        if (app == Screen::Calculate) {
            icon(c, 0, x, y, color);
            return;
        }
        if (app == Screen::Advanced) {
            for (int i = 0; i < 3; ++i) {
                c.fillRect(x, y + 2 + i * 5, 15, 1, color);
                c.fillRect(x + (i == 1 ? 9 : 3), y + i * 5, 3, 5, color);
            }
            return;
        }
        if (app == Screen::Settings) {
            c.fillRect(x + 5, y, 5, 3, color);
            c.fillRect(x + 5, y + 12, 5, 3, color);
            c.fillRect(x, y + 5, 3, 5, color);
            c.fillRect(x + 12, y + 5, 3, 5, color);
            for (int i = 0; i < 4; ++i) {
                int dx = (i % 2) * 9, dy = (i / 2) * 9;
                c.fillRect(x + 2 + dx, y + 2 + dy, 2, 2, color);
            }
            c.fillRect(x + 4, y + 3, 7, 2, color);
            c.fillRect(x + 4, y + 10, 7, 2, color);
            c.fillRect(x + 3, y + 4, 2, 7, color);
            c.fillRect(x + 10, y + 4, 2, 7, color);
            return;
        }
        if (app == Screen::Units) {
            c.fillRect(x, y + 3, 15, 1, color);
            c.fillRect(x, y + 12, 15, 1, color);
            c.fillRect(x, y + 3, 1, 10, color);
            c.fillRect(x + 14, y + 3, 1, 10, color);
            for (int i = 3; i < 14; i += 3)
                c.fillRect(x + i, y + 4, 1, i == 6 ? 6 : 3, color);
            return;
        }
        if (app == Screen::History) {
            c.fillRect(x + 3, y, 9, 1, color);
            c.fillRect(x + 3, y + 14, 9, 1, color);
            c.fillRect(x, y + 3, 1, 9, color);
            c.fillRect(x + 14, y + 3, 1, 9, color);
            for (int i = 0; i < 3; ++i) {
                c.fillRect(x + 2 - i, y + 1 + i, 1, 1, color);
                c.fillRect(x + 12 + i, y + 1 + i, 1, 1, color);
                c.fillRect(x + 2 - i, y + 13 - i, 1, 1, color);
                c.fillRect(x + 12 + i, y + 13 - i, 1, 1, color);
            }
            c.fillRect(x + 7, y + 3, 1, 5, color);
            c.fillRect(x + 7, y + 7, 5, 1, color);
            return;
        }
        if (app == Screen::Science) {
            c.fillRect(x + 5, y, 6, 1, color);
            c.fillRect(x + 6, y, 1, 6, color);
            c.fillRect(x + 9, y, 1, 6, color);
            for (int i = 0; i < 5; ++i) {
                c.fillRect(x + 5 - i, y + 6 + i, 2, 2, color);
                c.fillRect(x + 10 + i, y + 6 + i, 2, 2, color);
            }
            c.fillRect(x + 1, y + 12, 14, 2, color);
            c.fillRect(x + 4, y + 9, 8, 2, color);
            return;
        }
        if (app == Screen::SdApps) {
            c.fillRect(x + 3, y, 11, 1, color);
            c.fillRect(x, y + 3, 1, 12, color);
            c.fillRect(x + 13, y, 1, 15, color);
            c.fillRect(x, y + 14, 14, 1, color);
            for (int i = 0; i < 3; ++i)
                c.fillRect(x + i, y + 3 - i, 1, 1, color);
            for (int i = 0; i < 3; ++i)
                c.fillRect(x + 5 + i * 3, y + 2, 1, 4, color);
            c.fillRect(x + 4, y + 9, 6, 3, color);
            return;
        }
        icon(c, 1, x, y, color);
    }
    template <class Canvas> void chrome(Canvas &c, bool showStatus = true) const {
        auto p = colors();
        int w = geometry.width, h = geometry.height;
        const char *names[] = {"Calc",    "Graph",   "History",     "Settings",
                               "DENTAKU", "Science", "Licenses",    "Advanced",
                               "Key map", "Units",   "SD apps",     "Storage",
                               "Clock",   "Debug",   "Device info", "Memory"};
        const bool headerError =
            statusError &&
            (screen == Screen::Home || screen == Screen::History || screen == Screen::Settings ||
             screen == Screen::Licenses || screen == Screen::Keymap || screen == Screen::Storage ||
             screen == Screen::Clock || screen == Screen::Debug || screen == Screen::DeviceInfo ||
             screen == Screen::Memory);
        c.fillRect(0, 0, w, 24, p.panel);
        c.fillRect(0, 23, w, 1, p.border);
        c.fillRect(0, 23, screen == Screen::Home ? w : 108, 1, p.accent);
        if (headerError) {
            c.label(8, 8, "ERR", p.danger);
            c.label(32, 8, status.substr(0, ((battery.enabled ? w - 122 : w - 42) - 32) / 6),
                    p.danger);
            c.fillRect(0, 23, w, 1, p.danger);
        } else {
            if (screen != Screen::Home) {
                appIcon(c, screen, 8, 4, p.accent, graphSurface);
                c.label(28, 8, names[int(screen)], p.text);
            } else
                c.label(10, 8, names[int(screen)], p.text);
            if (screen == Screen::Calculate || screen == Screen::Advanced)
                c.label(w - 172, 8, degrees ? "DEG" : "RAD", p.accent);
            if (battery.enabled) {
                c.label(w - 138, 8, usbStorage ? "USB" : "SD",
                        usbStorage ? p.warning
                        : sdReady  ? p.positive
                                   : p.disabled);
            } else {
                c.label(w - 138, 8, config::shortModel, p.muted);
                c.label(w - 102, 8,
                        usbStorage ? "SD USB"
                        : sdReady  ? "SD OK"
                                   : "SD --",
                        usbStorage ? p.warning
                        : sdReady  ? p.positive
                                   : p.disabled);
            }
            if (keyMode) {
                const char *modes[] = {"N", "S", "A", "K3", "K4"};
                c.fillRoundRect(w - 65, 3, 25, 18, 3, p.selection);
                const char *alpha[] = {"A", "A^", "AG", "AG^"};
                c.label(w - 63, 8,
                        keyMode == 2 ? alpha[alphaModifiers & 3] : modes[std::min(4u, keyMode)],
                        p.accent);
            }
        }
        if (battery.enabled) {
            const int bx = w - 116, by = 7;
            const auto flow = battery.flow;
            const auto color = battery.chargeLocked || flow == BatteryFlow::Fault ||
                                       (battery.percentageValid && battery.percent <= 15)
                                   ? p.danger
                               : flow == BatteryFlow::Charging || flow == BatteryFlow::Full ||
                                       flow == BatteryFlow::ChargeDone
                                   ? p.positive
                                   : p.muted;
            c.fillRect(bx, by, 14, 10, color);
            c.fillRect(bx + 2, by + 2, 10, 6, p.panel);
            c.fillRect(bx + 14, by + 3, 2, 4, color);
            if (battery.chargeLocked) {
                c.fillRect(bx + 6, by + 2, 2, 4, color);
                c.fillRect(bx + 6, by + 7, 2, 1, color);
            } else if (flow != BatteryFlow::Charging && battery.percentageValid &&
                       battery.percent <= 100 && battery.percent)
                c.fillRect(bx + 2, by + 2, int((battery.percent * 10 + 99) / 100), 6, color);
            if (!battery.chargeLocked && flow == BatteryFlow::Charging) {
                c.fillRect(bx + 6, by + 2, 2, 3, color);
                c.fillRect(bx + 5, by + 4, 4, 2, color);
                c.fillRect(bx + 6, by + 6, 2, 2, color);
            }
            c.label(bx + 17, 8, battery.text(), color);
        }
        c.fillRoundRect(w - 34, 3, 30, 18, 4, p.selection);
        // House icon: return to the dedicated menu without covering the workspace.
        for (int i = 0; i < 8; ++i) {
            c.fillRect(w - 27 + i, 11 - i, 2, 2, p.accent);
            c.fillRect(w - 20 + i, 4 + i, 2, 2, p.accent);
        }
        c.fillRect(w - 26, 12, 2, 6, p.accent);
        c.fillRect(w - 14, 12, 2, 6, p.accent);
        c.fillRect(w - 26, 17, 14, 2, p.accent);
        c.fillRect(w - 21, 13, 4, 5, p.accent);
        if (screen == Screen::Graph) {
            for (int i = 0; i < 2; ++i) {
                int x = w - 202 + i * 28;
                c.fillRoundRect(x, 3, 26, 18, 4, graphSurface == bool(i) ? p.selection : p.panel);
                if (graphSurface == bool(i))
                    c.fillRect(x + 4, 19, 18, 2, p.accent);
                c.label(x + 7, 8, i ? "3D" : "2D", graphSurface == bool(i) ? p.accent : p.muted);
            }
            if (!graphSurface) {
                c.fillRoundRect(64, 3, 44, 18, 4, p.selection);
                c.label(70, 8, graphAreaMode ? "AREA" : "TRC", p.accent);
            }
            if (graphSurface) {
                const char *modes[] = {"TRC", "ROT", "MOV"};
                c.fillRoundRect(64, 3, 44, 18, 4, p.selection);
                c.label(77, 8, modes[surfaceGesture % 3], p.accent);
            }
        }
        c.fillRect(0, h - geometry.footer, w, geometry.footer, p.background);
        c.drawFastHLine(10, h - geometry.footer, w - 20, p.border);
        if (screen == Screen::History ||
            (screen == Screen::Settings && settingCount > std::size_t(listRows()))) {
            int count = screen == Screen::History ? int(historySize()) : int(settingCount);
            int pages = (count + listRows() - 1) / listRows();
            int current = pages ? int(pageStart()) / listRows() + 1 : 0;
            paintBackControl(c, geometry, p);
            paintPageControls(c, geometry, p, unsigned(std::max(0, current - 1)),
                              unsigned(std::max(1, pages)));
        } else if (screen == Screen::Settings || screen == Screen::Licenses ||
                   screen == Screen::Keymap || screen == Screen::SdApps ||
                   screen == Screen::Storage || screen == Screen::Clock ||
                   screen == Screen::Debug || screen == Screen::DeviceInfo ||
                   screen == Screen::Memory) {
        } else if (screen == Screen::Home) {
            paintPageControls(c, geometry, p, unsigned(homePageStart() / homePageSize),
                              unsigned((homeScreens.size() + homePageSize - 1) / homePageSize));
        } else if (showStatus) {
            const auto stateColor = statusError ? p.danger : busy ? p.warning : p.muted;
            if (statusError || busy)
                c.fillRoundRect(5, h - geometry.footer + 7, 3, 10, 1, stateColor);
            c.label(12, h - geometry.footer + 8, status.substr(0, (w - 24) / 6), stateColor);
        }
    }
    template <class Canvas> void editorPanels(Canvas &c) const {
        auto p = colors();
        int w = geometry.width;
        c.fillRoundRect(6, geometry.top, w - 12, geometry.editorHeight() - 3, 7, p.panel);
        c.label(16, geometry.top + 8, "EXPRESSION", p.muted);
        c.fillRect(6, geometry.top + 8, 2, 18, p.accent);
        c.fillRoundRect(6, geometry.resultTop(), w - 12,
                        geometry.height - geometry.footer - geometry.resultTop() - 5, 7, p.raised);
        c.fillRect(6, geometry.resultTop() + 8, 2, 20, p.positive);
        c.label(16, geometry.resultTop() + 8, resultRounded ? "RESULT ~" : "RESULT", p.positive);
    }
    template <class Canvas> void page(Canvas &c) const {
        auto p = colors();
        int w = geometry.width;
        c.fillScreen(p.background);
        if (screen == Screen::Home) {
            const char *titles[] = {"Calculator", "Advanced", "Units",    "History", "Graph 2D",
                                    "Graph 3D",   "Science",  "Settings", "SD apps", "USB drive"};
            const char *details[] = {"Everyday math",  "Parameters & CAS", "Unit conversion",
                                     "Saved answers",  "Functions",        "Touch surfaces",
                                     "SD references",  "Preferences",      "Load from SD",
                                     "MicroSD / flash"};
            for (std::size_t i = homePageStart();
                 i < std::min(homePageStart() + homePageSize, homeScreens.size()); ++i) {
                const auto tile = homeTile(i);
                const bool active = selection == i;
                const auto color = appAccent(homeScreens[i], light, i == 5);
                const auto tint = mix565(p.panel, color, active ? 3 : 1);
                c.fillRoundRect(tile.x, tile.y, tile.width, tile.height, 7,
                                active ? color : p.border);
                c.fillRoundRect(tile.x + 1, tile.y + 1, tile.width - 2, tile.height - 2, 6, tint);
                const int badgeY = tile.y + (tile.height - 28) / 2;
                c.fillRoundRect(tile.x + 7, badgeY, 28, 28, 6,
                                mix565(p.panel, color, light ? 2 : 4));
                appIcon(c, homeScreens[i], tile.x + 13, badgeY + 6, color, i == 5);
                c.text(tile.x + 43, tile.y + tile.height / 2 - 12, titles[i], p.text, 14);
                c.label(tile.x + 43, tile.y + tile.height / 2 + 7, details[i], p.muted);
                if (active)
                    c.fillRect(tile.x + 4, tile.y + 9, 2, tile.height - 18, color);
            }
        } else if (screen == Screen::History) {
            if (historySize() == 0) {
                c.drawRoundRect(geometry.width / 2 - 18, geometry.top + 28, 36, 40, 5, p.border);
                c.label(geometry.width / 2 - 72, geometry.top + 90, "Your calculations appear",
                        p.muted);
                c.label(geometry.width / 2 - 51, geometry.top + 104, "here after EXE.", p.muted);
            }
            for (int row = 0; row < geometry.historyRows(); ++row) {
                std::size_t index = pageStart() + row;
                if (index >= historySize())
                    break;
                const auto entry = historyEntry(index);
                const int rowHeight = geometry.historyRowHeight();
                int y = geometry.top + row * rowHeight;
                bool active = index == selection;
                paintListRow(c, 6, y, w - 12, rowHeight - 4, active, p);
                const int lineGap = std::clamp(rowHeight / 3, 14, 20);
                const auto timestamp =
                    historyTimestamp(entry.timestampUtc, entry.timezoneOffsetMinutes);
                const int textTop = y +
                                    (rowHeight - (lineGap + 8 + (timestamp.empty() ? 0 : 14))) / 2 +
                                    (timestamp.empty() ? 0 : 14);
                c.label(16, textTop, std::to_string(index + 1) + ".", p.accent);
                if (!timestamp.empty())
                    c.label(46, textTop - 14, timestamp, p.muted);
                c.label(46, textTop, entry.input.substr(0, (w - 64) / 6), p.muted);
                std::string resultText = entry.result;
                bool rounded = false;
                if (decimalResults)
                    try {
                        auto result =
                            presentResult(*Parser(tokenize(entry.result, true), 64).parse(), true);
                        resultText = astToString(*result.expression);
                        rounded = result.rounded;
                    } catch (const std::exception &) {
                    }
                c.label(
                    46, textTop + lineGap,
                    ((rounded ? "~ " : "= ") + displayImaginary(resultText, engineeringImaginary))
                        .substr(0, (w - 64) / 6),
                    p.positive);
            }
        } else if (screen == Screen::Settings) {
            const char *labels[] = {
                "Memory",           "Appearance",    "Brightness", "Math text",   "Cursor blink",
                "GIF idle timeout", "Numeric mode",  "Result format", "Angle unit", "Pi handling",
                "Imaginary unit",   "Derivative",    "Clock",      "USB drive",   "USB power",
                "Key map",          "Calibration test", "Device info", "Debug",    "Licenses"};
            const std::string brightnessValue =
                backlightAvailable ? std::to_string(std::clamp(brightness, 1u, 10u)) : "N/A";
            const std::string values[] = {
                "OPEN",
                light ? "PAPER" : "MIDNIGHT",
                brightnessValue,
                largeMath ? "LARGE" : "STANDARD",
                cursorBlink ? "ON" : "OFF",
                idleGifSeconds == 0     ? "OFF"
                : idleGifSeconds < 60   ? std::to_string(idleGifSeconds) + "s"
                : idleGifSeconds == 1800 ? "30min"
                                          : std::to_string(idleGifSeconds / 60) + "min",
                certifiedNumbers ? (certifiedDigits == 48 ? "CERT48" : "CERT32") : "NORMAL",
                decimalResults ? "DECIMAL" : "FRACTION",
                degrees ? "DEG" : "RAD",
                certifiedNumbers ? (certifiedDigits == 48 ? "CERT48" : "CERT32")
                                 : (piNumeric ? "NUMERIC" : "SYMBOLIC"),
                engineeringImaginary ? "j" : "i",
                derivativeNotation == 0   ? "LAGRANGE"
                : derivativeNotation == 1 ? "LEIBNIZ"
                                          : "PARTIAL",
                "OPEN",
                internalStorage ? "INTERNAL" : "MicroSD",
                usbAdapterPower ? "5V CHARGER" : "PC",
                "OPEN",
                "OPEN",
                "OPEN",
                "OPEN",
                "OPEN"};
            static_assert(std::size(labels) == std::size(values),
                          "Setting labels and values must match");
            static_assert(std::size(labels) == settingCount, "Setting count must match painter");
            for (int row = 0; row < listRows(); ++row) {
                auto i = pageStart() + row;
                if (i >= std::size(labels))
                    break;
                int y = geometry.top + row * geometry.settingsRowHeight;
                paintListRow(c, 6, y, w - 12, geometry.settingsRowHeight - 4,
                             selection == std::size_t(i), p);
                c.label(16, y + 12, labels[i], p.text);
                const bool unavailable =
                    i == settingIndex(Setting::Brightness) && !backlightAvailable;
                const bool numeric = i == settingIndex(Setting::NumericMode) && certifiedNumbers;
                c.label(w - 90, y + 12, values[i],
                        unavailable ? p.disabled
                        : numeric   ? p.positive
                                    : p.accent);
                if (i == settingIndex(Setting::Brightness) && backlightAvailable) {
                    for (unsigned level = 1; level <= 10; ++level)
                        c.fillRect(w - 90 + int(level - 1) * 7, y + 24, 5, 2,
                                   level <= brightness ? p.accent : p.border);
                }
            }
        }
        chrome(c);
    }

  private:
    std::deque<HistoryEntry> history_;
    std::size_t historyBytes_ = 0;
    std::size_t externalHistoryCount_ = 0;
    std::function<HistoryEntry(std::size_t, bool)> historyReader_;
};
} // namespace dentaku::ui
