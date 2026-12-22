#include "board_config.hpp"
#include "display.hpp"
#include "tca8418.hpp"
#include "tca8418_wire.hpp"
#include "bq25186.hpp"
#include "bq27427.hpp"
#include "battery_status.hpp"
#include "battery_debug.hpp"
#include "battery_energy.hpp"
#include "gif_player.hpp"
#if __has_include("private_gifs.hpp")
#include "private_gifs.hpp"
#endif
#include "battery_debug_export.hpp"
#include "ui/battery_debug_view.hpp"
#include "bq27427_profile.hpp"
#include "battery_probe_safety.hpp"
#include "charge_completion.hpp"
#include "usb_link.hpp"
#include "usb_storage.hpp"
#include "usb_identity.hpp"
#include "device_identity.hpp"
#include "named_memory_store.hpp"
#include "ui/device_info_view.hpp"
#include "flash_storage.hpp"
#include "sd_diagnostics.hpp"
#include "sd_gpio_probe.hpp"
#include "sd_drive_probe.hpp"
#include "sd_line_probe.hpp"
#include "sd_presence.hpp"
#include "storage_write_probe.hpp"
#include "storage_file_bounds.hpp"
#include "storage_export.hpp"
#include "sd_mount_policy.hpp"
#include "backlight.hpp"
#include <dentaku_keymap.hpp>
#include "touch_calibration.hpp"
#include "touch_input.hpp"
#include "ui/calculator_shell.hpp"
#include "ui/science_library.hpp"
#include "ui/license_viewer.hpp"
#include "ui/keymap_viewer.hpp"
#include "ui/units_app.hpp"
#include "ui/sd_apps.hpp"
#include "ui/graph_painter.hpp"
#include "ui/graph_region_selection.hpp"
#include "ui/graph_editor.hpp"
#include "ui/graph_configuration.hpp"
#include "ui/graph_tools.hpp"
#include "ui/editor_scene.hpp"
#include "ui/math_viewport.hpp"
#include "ui/workspace_view.hpp"
#include "ui/history_archive.hpp"
#include "ui/shutdown_image.hpp"
#include "ui/startup_screen.hpp"
#include "ui/shutdown_confirmation.hpp"
#include "ui/low_battery.hpp"
#include "ui/battery_safety_dialog.hpp"
#include "battery_safety.hpp"
#include "rx8900.hpp"
#include "ui/clock_view.hpp"
#include "ui/named_memory_view.hpp"
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
#include "usb_msc_sync_compat.hpp"
#endif
#include "ui/storage_view.hpp"
#include <Arduino.h>
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
#include <USB.h>
#include <tusb.h>
#endif
#include <DentakuPortable.h>
#if DENTAKU_WITH_GIAC
#include <DentakuGiac.h>
#endif
#include <Preferences.h>
#include <SD_MMC.h>
#if DENTAKU_EXFAT
#include <ff.h>
static_assert(FF_FS_EXFAT == 1 && FF_USE_LFN >= 1, "exFAT requires rebuilt FatFs with LFN");
#endif
#include <SPI.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <cfloat>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_mac.h>
#include <esp_attr.h>
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
#include <esp_log.h>
#include <cstdarg>
#include <cstdio>
#include <soc/lp_system_reg.h>
#include <soc/soc.h>
#include "panic_capture.hpp"
#include "long_double_math.hpp"
#endif
#include "ui/history_references.hpp"
#include "ui/number_format.hpp"
#include "ui/surface_orientation.hpp"
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <utime.h>

namespace {
// One writer per retained stage (worker/UI respectively). Captured only during
// setup, before those tasks start; no flash/NVS writes on the calculation path.
RTC_NOINIT_ATTR volatile std::uint32_t retainedDiagnosticMagic;
RTC_NOINIT_ATTR volatile std::uint32_t retainedWorkerStage;
RTC_NOINIT_ATTR volatile std::uint32_t retainedUiStage;
RTC_NOINIT_ATTR volatile std::uint32_t retainedPowerWake;
RTC_NOINIT_ATTR volatile std::uint32_t retainedLowBatteryLock;
RTC_NOINIT_ATTR volatile std::uint32_t retainedBatterySafety;
bool powerButtonResume = false;
std::uint32_t previousWorkerStage = 0, previousUiStage = 0;
bool previousDiagnosticValid = false;
using dentaku::ui::Key;
dentaku::flash_storage::Backend flashStorage;
bool internalStorageSelected = false;
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
bool prototypeUsbOnly = false;
bool prototypeLowLoad = false;
#endif
fs::FS &storageFiles() {
    return internalStorageSelected ? flashStorage.filesystem() : static_cast<fs::FS &>(SD_MMC);
}
void endStorage() {
    if (internalStorageSelected)
        flashStorage.endLocal();
    else
        SD_MMC.end();
}
dentaku::usb::SdUsbStorage usbStorage;
dentaku::storage::SdMountProfile mountedSdProfile{};
dentaku::platform::Backlight backlight;
unsigned dimEntries = 0, gifDimEntries = 0;
std::atomic<bool> sdAppCancelled{false};
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
USBCDC console(0);
dentaku::usb::Link usbLink;
portMUX_TYPE usbStateMux = portMUX_INITIALIZER_UNLOCKED;
bool usbConfigured = false, usbSuspended = false, usbReady = false;
bool knownUsbAdapter = false;
std::atomic<std::uint32_t> usbInputEpoch{0};
void invalidateUsbInput(bool lostBytes = false) {
    for (unsigned n = 0; n < dentaku::config::serialRxBytes && console.available(); ++n)
        console.read();
    auto previous = usbInputEpoch.load(std::memory_order_relaxed);
    while (!usbInputEpoch.compare_exchange_weak(
        previous, ((previous + 2) & ~1u) | unsigned(lostBytes), std::memory_order_release,
        std::memory_order_relaxed)) {
    }
}
void usbEvent(void *, esp_event_base_t base, int32_t event, void *) {
    if (base == ARDUINO_USB_EVENTS) {
        portENTER_CRITICAL(&usbStateMux);
        if (event == ARDUINO_USB_STARTED_EVENT) {
            usbConfigured = true;
            usbSuspended = false;
        }
        if (event == ARDUINO_USB_STOPPED_EVENT) {
            usbConfigured = false;
            usbSuspended = false;
        }
        if (event == ARDUINO_USB_SUSPEND_EVENT)
            usbSuspended = true;
        if (event == ARDUINO_USB_RESUME_EVENT)
            usbSuspended = false;
        portEXIT_CRITICAL(&usbStateMux);
        if (event == ARDUINO_USB_STOPPED_EVENT || event == ARDUINO_USB_SUSPEND_EVENT)
            invalidateUsbInput();
    } else if (base == ARDUINO_USB_CDC_EVENTS) {
        if (event == ARDUINO_USB_CDC_DISCONNECTED_EVENT)
            invalidateUsbInput();
        if (event == ARDUINO_USB_CDC_RX_OVERFLOW_EVENT)
            invalidateUsbInput(true);
    }
}
bool usbChargingAllowed(bool stopping) {
    bool configured, suspended;
    portENTER_CRITICAL(&usbStateMux);
    configured = usbConfigured;
    suspended = usbSuspended;
    portEXIT_CRITICAL(&usbStateMux);
    return usbReady && usbLink.canCharge(configured, suspended, stopping, knownUsbAdapter);
}
void serviceUsbLink() {
    if (!usbReady)
        return;
    if (usbLink.sample(digitalRead(board::usbDetect) == HIGH, millis())) {
        if (usbLink.present())
            tud_connect();
        else {
            tud_disconnect();
            invalidateUsbInput();
            portENTER_CRITICAL(&usbStateMux);
            usbConfigured = false;
            usbSuspended = false;
            portEXIT_CRITICAL(&usbStateMux);
        }
    }
}
#else
HardwareSerial &console = Serial0;
void serviceUsbLink() {}
bool usbChargingAllowed(bool) {
    return false;
}
#endif
uint16_t background = 0x0843;
uint16_t foreground = 0xef7d;
uint16_t accent = 0x4ed8;
constexpr int graphTop = dentaku::ui::ShellGeometry::contentTop;
constexpr int graphHeight = board::height - graphTop - 46;
SPIClass spi(FSPI);
Tca8418WireBus keypadBus(Wire, board::keypadAddress);
dentaku::keypad::Tca8418<Tca8418WireBus> keypad(keypadBus);
dentaku::platform::SdPresence sdPresence;
bool keypadReady = false;
TaskHandle_t inputWorkerHandle = nullptr;
void IRAM_ATTR keypadInterrupt() {
    BaseType_t wake = pdFALSE;
    if (inputWorkerHandle)
        vTaskNotifyGiveFromISR(inputWorkerHandle, &wake);
    if (wake == pdTRUE)
        portYIELD_FROM_ISR();
}
Tca8418WireBus chargerBus(Wire, board::chargerAddress);
dentaku::power::Bq25186<Tca8418WireBus> charger(chargerBus);
class BatteryI2cGuard : public BoardI2cGuard {
  public:
    BatteryI2cGuard() : BoardI2cGuard(5) {}
};
// TI requires >=66us between packets addressed to this gauge. Keep the
// pacing local to the gauge so keypad/RTC transactions retain their latency.
class BatteryWireBus : public dentaku::i2c::RegisterBus<TwoWire, BatteryI2cGuard> {
    using Base = dentaku::i2c::RegisterBus<TwoWire, BatteryI2cGuard>;

  public:
    using Base::Base;
    template <class Buffer> bool readBlock(std::uint8_t reg, Buffer &values, std::size_t count) {
        const bool ok = Base::readBlock(reg, values, count);
        delay(1);
        return ok;
    }
    template <class Buffer>
    bool writeBlock(std::uint8_t reg, const Buffer &values, std::size_t count) {
        const bool ok = Base::writeBlock(reg, values, count);
        delay(1);
        return ok;
    }
};
using BoardBattery = dentaku::battery::Bq27427<BatteryWireBus>;
BatteryWireBus batteryBus(Wire, BoardBattery::address);
BoardBattery batteryGauge(batteryBus);
struct BatteryProfileClock {
    void delayMs(unsigned ms) {
        delay(ms);
    }
} batteryProfileClock;
Tca8418WireBus batteryProfileBus(Wire, BoardBattery::address);
using BoardBatteryProfile = dentaku::battery::Bq27427Profile<Tca8418WireBus, BatteryProfileClock>;
BoardBatteryProfile batteryProfile(batteryProfileBus, batteryProfileClock);
BoardBatteryProfile::Inspection batteryProfileInspection;
bool batteryProfileEnabled = false, batteryProfileVerified = false,
     batteryProfileRestorePending = false;
bool batteryFlowConfirmed = false;
bool batteryRestoreChargingAllowed = false;
dentaku::battery::BatterySafety batterySafety;
bool batterySafetyShutdownWaiting = false;
bool batterySafetyShutdownIssued = false;
std::uint32_t batterySafetyRetryAt = 0;
dentaku::platform::ChargeCompletionGuard chargeCompletion;
dentaku::ui::LowBatteryProtection lowBattery;
bool lowBatteryShutdownPending = false;
std::uint32_t lowBatteryLockedAt = 0;
std::uint32_t lowBatteryShipRetryAt = 0;
unsigned batteryProfileRestoreAttempts = 0;
std::uint32_t batteryProfileRetryAt = 0;
unsigned batteryChargePositiveSamples = 0, batteryDischargeNegativeSamples = 0;
bool batteryChargeProbeActive = false;
std::uint32_t batteryChargeProbeStarted = 0;
unsigned batteryChargeProbeNegativeSamples = 0;
unsigned batteryChargeProbeCpuMhz = 0;
BoardBattery::Snapshot batterySample;
bool batteryAvailable = false, batteryIdentified = false, batteryPolled = false;
dentaku::battery::GaugeReadHealth gaugeHealth;
bool batteryHasSample = false, batteryRetryPending = false;
std::uint32_t batteryBusyReads = 0, batteryFailedReads = 0;
std::uint16_t batteryDeviceType = 0;
std::uint32_t lastBatteryPoll = 0, lastBatterySuccess = 0;
bool batteryOnlyActive = false;
std::uint32_t batteryOnlySince = 0, batteryOnlyLongestMs = 0, batteryOnlySessions = 0;
unsigned batteryOnlyMinimumMv = 0;
using BoardRtc = dentaku::rtc::Rx8900<Tca8418WireBus>;
Tca8418WireBus rtcBus(Wire, BoardRtc::address);
BoardRtc rtc(rtcBus);
bool rtcBusStarted = false, rtcPresent = false, rtcTimeValid = false;
int rtcOffsetMinutes = 540;
std::int64_t lastHistoryTimestampUtc = 0;
int lastHistoryOffsetMinutes = 540;
dentaku::ui::ClockView clockView;
dentaku::power::Status chargerStatus;
bool chargerStatusValid = false;
dentaku::battery::debug::Logger batteryDebugLog;
dentaku::ui::BatteryDebugView batteryDebugView;
dentaku::battery::debug::Sample batteryDebugLatest;
bool batteryDebugHasSample = false;
bool batteryDebugApplyStarted = false;
std::uint32_t lastBatteryDebugRefresh = 0;
bool batteryDebugRefreshStarted = false;
dentaku::power::ShipSequence powerSequence;
dentaku::power::WakeRequest powerWakeRequest;
portMUX_TYPE powerIrqMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool powerIrqPending = false;
bool powerOffRequested = false, powerSuspended = false;
dentaku::animation::Player screenAnimation;
enum class AnimationUse { None, Idle, Shutdown, TvOff };
std::uint32_t tvOffStarted = 0, tvOffLastFrame = 0;
AnimationUse animationUse = AnimationUse::None;
bool animationDecoding = false, animationAbortRequested = false;
bool shutdownGifPending = false, shutdownHadCard = false;
std::uint32_t shutdownFallbackUntil = 0;
bool batteryCacheRestorePending = false;
std::uint32_t lastUserActivity = 0;
bool automaticIdle = false;
std::uint32_t automaticIdleSince = 0;
bool wakeTouchHeld = false;
std::uint32_t batterySampleSequence = 0;
struct BatteryEnduranceRun {
    bool armed = false, running = false, failed = false, complete = false;
    bool interrupted = false;
    unsigned phase = 0, minutes = 60, calculation = 0, calculations = 0;
    std::uint32_t armedAt = 0, disconnectedAt = 0, startedAt = 0, elapsedMs = 0;
    std::uint32_t lastSequence = 0, lastValidAt = 0, lastFlushAt = 0, lastOverlayAt = 0;
    std::uint32_t phaseDurationMs = 1200000, expectedHash = 2166136261u;
    std::uint64_t bytes = 0;
    std::string path, reason;
    File log;
    unsigned savedMhz = 0;
    bool clockTest() const { return minutes == 6; }
    unsigned phases() const { return clockTest() ? 6u : 3u; }
    unsigned targetMhz() const { return 360u >> (phase / 2); }
    std::array<dentaku::battery::energy::Accumulator, 6> energy{
        dentaku::battery::energy::Accumulator{}, dentaku::battery::energy::Accumulator{},
        dentaku::battery::energy::Accumulator{},
        dentaku::battery::energy::Accumulator{}, dentaku::battery::energy::Accumulator{},
        dentaku::battery::energy::Accumulator{}};
    bool active() const {
        return armed || running;
    }
};
BatteryEnduranceRun batteryEndurance;
bool beginScreenAnimation(AnimationUse use);
bool wakeIdleAnimation();
void stopScreenAnimation(bool repaint = false);
void serviceScreenAnimation(bool preview = false);
bool previewIdleGif();
void serviceBatteryEndurance();
void stopBatteryEndurance(const char *reason, bool requestShip);
void armBatteryEndurance(unsigned minutes);
void printBatteryEndurance();
dentaku::ui::ShutdownConfirmation shutdownConfirmation;
std::uint32_t powerStartedAt = 0, lastPowerPoll = 0, lastPowerRetry = 0;
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
std::uint32_t powerKeyTestUntil = 0;
bool powerSuspendDiagnostics = false;
#endif
void IRAM_ATTR powerInterrupt() {
    portENTER_CRITICAL_ISR(&powerIrqMux);
    powerIrqPending = true;
    portEXIT_CRITICAL_ISR(&powerIrqMux);
}
LcdPanel lcd(&spi, board::lcdDc, board::lcdCs, board::lcdReset);
DisplayBuffer canvas;
dentaku::ui::MathEditor editor, inactiveEditor;
std::shared_ptr<const std::vector<std::string>> namedMemoryNames;
dentaku::workspace::CalculationWorkspace workspace;
dentaku::workspace::MemoryBudget workspaceBudget;
dentaku::ui::WorkspaceView workspaceView;
bool advancedActive = false, casCacheEnabled = true, workspaceDirty = false;
std::optional<dentaku::ui::HistoryArchive> historyArchive, workspaceArchive;
bool workspaceOnSD = false;
std::string workspaceStorageError;
std::optional<dentaku::graph::SurfaceView> suspendedSurfaceView;
dentaku::ui::MathRenderer renderer(dentaku::config::layoutEntries, dentaku::config::layoutBytes);
dentaku::ui::MathRenderer resultRenderer(dentaku::config::resultEntries,
                                         dentaku::config::resultBytes);
dentaku::graph::GraphPlot graph;
std::optional<dentaku::graph::SurfacePlot> surfaceGraph;
std::optional<dentaku::graph::SurfaceTrace> surfaceTrace;
dentaku::ui::GraphFunctionEditor graphEditor;
std::vector<dentaku::graph::CurveDefinition> graphDefinitions(dentaku::config::graphFunctions);
dentaku::ui::GraphTools graphTools;
dentaku::ui::GraphRegionSelection selectedGraphRegions;
std::string graphAreaMessage;
std::size_t traceCurve = 0;
std::optional<double> traceParameter;
unsigned graphGeneration = 0;
std::optional<dentaku::graph::AnalysisRequest> graphOverlay;
bool graphEditing = false, graphRedrawPending = false;
EngineLimits demoLimits() {
    EngineLimits limits;
    limits.maxInputLength = dentaku::config::expressionInputLength;
    limits.maxTokens = dentaku::config::expressionTokens;
    limits.maxNodes = dentaku::config::p4 ? 1024 : 256;
    limits.maxTreeDepth = dentaku::config::p4 ? 48 : 24;
    limits.maxOutputLength = 2048;
    return limits;
}
#if DENTAKU_WITH_GIAC
GiacBackend giacBackend;
bool giacEnabled = true;
CalculatorEngine engine(demoLimits(), &giacBackend);
#else
bool giacEnabled = false;
CalculatorEngine engine(demoLimits());
#endif
dentaku::ui::CalculatorShell shell;
dentaku::ui::EditorScene editorScene;
bool performanceLogs = DENTAKU_PERFORMANCE_LOGS != 0;
bool cursorVisible = true;
bool setupDemonstration = false;
uint32_t lastCursorBlink = 0;

struct CalculationJob {
    std::string sdProgram, sdProgramId, sdInputSnapshot, sdResultText;
    std::vector<std::string> sdInputs, sdInputNames;
    unsigned sdGeneration = 0;
    std::unique_ptr<AstNode> sdResult;
    std::string sdError;
    std::unique_ptr<AstNode> input;
    std::unique_ptr<AstNode> resolvedInput;
    std::unique_ptr<dentaku::workspace::CalculationWorkspace> parameters;
    bool advanced = false;
    bool recordHistory = true;
    bool batteryEndurance = false;
    std::string expectedResult;
    bool certified = false;
    unsigned certifiedDigits = 32;
    AngleMode angleMode = AngleMode::Radians;
    PiMode piMode = PiMode::Symbolic;
    bool measureMemory = false, memoryValid = false;
    std::size_t internalBefore = 0, internalAfter = 0, internalPeak = 0;
    std::size_t psramBefore = 0, psramAfter = 0, psramPeak = 0;
    std::vector<std::string> referenceConditions;
    std::optional<Result<CalculationResult>> output;
    uint32_t elapsed = 0;
    uint32_t submittedAt = 0;
};
struct GraphAnalysisJob {
    std::vector<dentaku::graph::CurveProgram> programs;
    dentaku::graph::Viewport view;
    dentaku::graph::AnalysisRequest request;
    dentaku::graph::AnalysisResult output;
    bool regionPick = false;
    double tapX = 0, tapY = 0;
    std::optional<dentaku::graph::Region> region;
    unsigned generation;
    uint32_t elapsed = 0;
};
struct GraphCompileJob {
    std::vector<dentaku::graph::CurveDefinition> definitions;
    dentaku::graph::Viewport view;
    std::optional<dentaku::graph::GraphPlot> output;
    std::optional<dentaku::graph::SurfacePlot> surface;
    std::string error;
    unsigned generation = 0;
    bool save = false;
    bool refreshNamedMemory = false;
    bool refreshNamedMemorySurface = false;
    AngleMode angleMode = AngleMode::Radians;
    PiMode piMode = PiMode::Symbolic;
    uint32_t elapsed = 0;
};
QueueHandle_t graphRequests = nullptr, graphResults = nullptr;
QueueHandle_t graphCompileRequests = nullptr, graphCompileResults = nullptr;
bool graphCompilePending = false;
bool namedMemoryGraphDirty = false;
bool namedMemoryPlanarDirty = false, namedMemorySurfaceDirty = false;
unsigned graphCompileGeneration = 0;
bool awaitingDisplay = false;
uint32_t pendingDisplayStart = 0;
void hidePendingDisplay() {
    if (!awaitingDisplay)
        return;
    console.printf("DISPLAY shown=0 ready_us=%u frame_us=0 lcd_us=0 pixels=0\n",
                   unsigned(micros() - pendingDisplayStart));
    awaitingDisplay = false;
}
// Only the UI task switches the P4 clock. Boost before handing work to
// the other core and keep that rate until the UI receives the result.
unsigned clockChanges = 0, clockFailures = 0, workerMhz = 0, graphMhz = 0;
bool clockFallback = false;
void activityClock(bool boost = false, bool input = false) {
#if CONFIG_IDF_TARGET_ESP32P4
    if (powerSuspended || batteryChargeProbeActive || batteryEndurance.active())
        return;
#if DENTAKU_USB_DEV_REBOOT
    if (prototypeLowLoad)
        return;
#endif
    const bool full = boost || clockFallback || shell.busy || graphCompilePending ||
                      graphTools.busy || usbStorage.session.active || shutdownGifPending ||
                      powerOffRequested || batterySafetyShutdownWaiting;
    const bool interactive = input || (animationUse != AnimationUse::Idle &&
                                        millis() - lastUserActivity < 2000u);
    const unsigned target = full ? 360u : (interactive ? 180u : 90u);
    if (getCpuFrequencyMhz() == target)
        return;
    if (setCpuFrequencyMhz(target) && getCpuFrequencyMhz() == target) {
        ++clockChanges;
        return;
    }
    ++clockFailures;
    clockFallback = true;
    setCpuFrequencyMhz(360);
#endif
}

struct IdleTiming {
    std::uint32_t last = 0, expected = 0, intervals = 0, slow = 0, maxError = 0;
    std::uint32_t shortest = UINT32_MAX, longest = 0, offClock = 0;
    std::uint64_t total = 0, scheduled = 0;
    void record(std::uint32_t now, std::uint32_t delayMs) {
        if (getCpuFrequencyMhz() != 90)
            ++offClock;
        if (expected) {
            const auto delta = now - last;
            ++intervals;
            total += delta;
            scheduled += expected;
            shortest = std::min(shortest, delta);
            longest = std::max(longest, delta);
            maxError = std::max(maxError, delta > expected ? delta - expected : expected - delta);
            if (delta > expected + 20)
                ++slow;
        }
        last = now;
        expected = delayMs;
    }
} idleTiming;

QueueHandle_t calculationRequests = nullptr, calculationResults = nullptr;
TaskHandle_t calculationWorkerHandle = nullptr;
// Publish before waking: every queue shares this worker, so graph requests need
// the same immediate wake-up as calculations. Failed submissions must not wake it.
template <class Job> bool submitWorkerJob(QueueHandle_t queue, Job *job) {
#if CONFIG_IDF_TARGET_ESP32P4
    activityClock(true);
    workerMhz = getCpuFrequencyMhz();
#endif
    if (!queue || !calculationWorkerHandle || xQueueSend(queue, &job, 0) != pdTRUE)
        return false;
    xTaskNotifyGive(calculationWorkerHandle);
    return true;
}
void logCalculationStart(bool diagnostics) {
    if (!diagnostics)
        return;
    console.printf("CAS_START stack_free=%u\n", unsigned(uxTaskGetStackHighWaterMark(nullptr)));
}
void releaseCalculationCacheUnderPressure() {
    constexpr auto caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    if (heap_caps_get_free_size(caps) < dentaku::config::cacheInternalReserve ||
        heap_caps_get_largest_free_block(caps) < dentaku::config::cacheInternalBlockReserve)
        engine.clearResultCache();
}
void calculationWorker(void *) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        CalculationJob *job = nullptr;
        if (xQueueReceive(calculationRequests, &job, 0) == pdTRUE) {
            retainedWorkerStage = 1;
            uint32_t start = micros();
            if (!job->sdProgramId.empty()) {
                try {
                    dentaku::extensions::Limits limits;
                    auto program = dentaku::extensions::parseProgram(job->sdProgram, limits);
                    std::string().swap(job->sdProgram);
                    if (program.id != job->sdProgramId ||
                        program.inputs.size() != job->sdInputNames.size())
                        throw std::runtime_error("SD app changed; reopen before RUN");
                    std::vector<dentaku::extensions::Value> arguments;
                    arguments.reserve(job->sdInputs.size());
                    std::size_t argumentValues = 0;
                    std::function<std::size_t(const dentaku::extensions::Value &)> countValues =
                        [&](const auto &v) {
                            std::size_t count = 1;
                            if (v.isArray())
                                for (const auto &child : v.array()) {
                                    const auto add = countValues(child);
                                    if (add > limits.maxValues - count)
                                        throw std::length_error(
                                            "SD app input value limit exceeded");
                                    count += add;
                                }
                            return count;
                        };
                    for (std::size_t i = 0; i < job->sdInputs.size(); ++i) {
                        if (program.inputs[i].name != job->sdInputNames[i])
                            throw std::runtime_error("SD app inputs changed; reopen");
                        auto argument = dentaku::extensions::parseValue(job->sdInputs[i], limits);
                        const auto count = countValues(argument);
                        if (count > limits.maxValues - argumentValues)
                            throw std::length_error("SD app input value limit exceeded");
                        argumentValues += count;
                        arguments.push_back(std::move(argument));
                    }
                    uint32_t yieldedAt = micros();
                    auto value = dentaku::extensions::run(program, arguments, limits, [&] {
                        if (micros() - yieldedAt >= 5000u) {
                            vTaskDelay(1);
                            yieldedAt = micros();
                        }
                        return sdAppCancelled.load(std::memory_order_relaxed) ||
                               micros() - start > 10000000u;
                    });
                    job->sdResultText = value.toString();
                    job->sdResult = value.toAst();
                } catch (const std::exception &e) {
                    job->sdError = e.what();
                } catch (...) {
                    job->sdError = "SD app failed";
                }
                std::string().swap(job->sdProgram);
                job->elapsed = micros() - start;
                xQueueSend(calculationResults, &job, portMAX_DELAY);
                retainedWorkerStage = 0;
            } else {
                constexpr auto internalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
                if (job->measureMemory) {
                    job->internalBefore = heap_caps_get_free_size(internalCaps);
                    job->psramBefore = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
                    job->memoryValid = heap_caps_monitor_local_minimum_free_size_start() == ESP_OK;
                }
                engine.setCertifiedMode(job->certified);
                engine.setCertifiedDigits(job->certifiedDigits);
                engine.setAngleMode(job->angleMode);
                engine.setPiMode(job->piMode);
                if (job->advanced && (heap_caps_get_free_size(internalCaps) < 24 * 1024 ||
                                      heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < 512 * 1024))
                    job->output = Result<CalculationResult>::failure(
                        ErrorCode::ExpressionTooLarge,
                        "Insufficient workspace memory; simplify the expression");
                else {
                    retainedWorkerStage = 2;
                    logCalculationStart(job->measureMemory);
                    job->output = job->parameters
                                      ? job->parameters->calculate(engine, *job->resolvedInput)
                                      : engine.executeAst(*job->resolvedInput);
                    if (!job->advanced && job->resolvedInput->type == NodeType::FunctionCall)
                        releaseCalculationCacheUnderPressure();
                    retainedWorkerStage = 3;
                }
                job->elapsed = micros() - start;
                if (job->memoryValid) {
                    auto internalMinimum = heap_caps_get_minimum_free_size(internalCaps);
                    auto psramMinimum = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
                    job->internalPeak = job->internalBefore > internalMinimum
                                            ? job->internalBefore - internalMinimum
                                            : 0;
                    job->psramPeak =
                        job->psramBefore > psramMinimum ? job->psramBefore - psramMinimum : 0;
                    heap_caps_monitor_local_minimum_free_size_stop();
                    job->internalAfter = heap_caps_get_free_size(internalCaps);
                    job->psramAfter = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
                }
                xQueueSend(calculationResults, &job, portMAX_DELAY);
                retainedWorkerStage = 0;
            }
        }
        GraphAnalysisJob *analysis = nullptr;
        if (graphRequests && xQueueReceive(graphRequests, &analysis, 0) == pdTRUE) {
            uint32_t start = micros();
            if (analysis->regionPick) {
                try {
                    dentaku::graph::GraphPlot candidate;
                    candidate.setViewport(analysis->view);
                    for (auto &p : analysis->programs)
                        candidate.add(std::move(p));
                    analysis->region =
                        dentaku::graph::pickRegion(candidate, analysis->tapX, analysis->tapY);
                } catch (const std::exception &) {
                    analysis->region.reset();
                }
            } else
                analysis->output =
                    dentaku::graph::analyze(analysis->programs, analysis->view, analysis->request);
            analysis->elapsed = micros() - start;
            xQueueSend(graphResults, &analysis, portMAX_DELAY);
        }
        GraphCompileJob *graphJob = nullptr;
        if (graphCompileRequests && xQueueReceive(graphCompileRequests, &graphJob, 0) == pdTRUE) {
            const uint32_t start = micros();
            try {
                engine.setCertifiedMode(false);
                engine.setPiMode(graphJob->piMode);
                std::vector<dentaku::graph::CurveDefinition> definitions;
                const auto *compileDefinitions = &graphJob->definitions;
                if (!engine.namedMemory().entries().empty()) {
                    definitions = graphJob->definitions;
                    compileDefinitions = &definitions;
                    const auto expandMemory = [](std::string &text,
                                                 const std::vector<std::string> &protectedNames) {
                        if (text.empty())
                            return;
                        dentaku::ui::MathEditor editor;
                        editor.setNamedMemoryNames(namedMemoryNames);
                        editor.insert(text);
                        auto parsed = editor.expression();
                        auto expanded = engine.namedMemory().resolve(*parsed, protectedNames);
                        text = astToString(*expanded);
                    };
                    for (auto &definition : definitions) {
                        std::vector<std::string> independent;
                        if (definition.mode == dentaku::graph::CurveMode::Surface)
                            independent = {"x", "y"};
                        else
                            independent = {
                                definition.mode == dentaku::graph::CurveMode::Cartesian    ? "x"
                                : definition.mode == dentaku::graph::CurveMode::Parametric ? "t"
                                : definition.mode == dentaku::graph::CurveMode::Sequence   ? "n"
                                                                                         : "theta"};
                        expandMemory(definition.first, independent);
                        expandMemory(definition.second, independent);
                        expandMemory(definition.lower, {});
                        expandMemory(definition.upper, {});
                    }
                }
                const bool surface = std::any_of(
                    compileDefinitions->begin(), compileDefinitions->end(), [](const auto &d) {
                        return !d.first.empty() && d.mode == dentaku::graph::CurveMode::Surface;
                    });
                if (surface) {
                    graphJob->surface = dentaku::ui::compileGraphSurfaces(
                        *compileDefinitions, graphJob->view.width, graphJob->view.height, &engine,
                        graphJob->angleMode);
                    graphJob->surface->render();
                } else
                    graphJob->output = dentaku::ui::compileGraphDefinitions(
                        *compileDefinitions, graphJob->view, &engine, graphJob->angleMode);
            } catch (const std::exception &error) {
                graphJob->error = error.what();
            } catch (...) {
                graphJob->error = "Graph preparation failed";
            }
            graphJob->elapsed = micros() - start;
            xQueueSend(graphCompileResults, &graphJob, portMAX_DELAY);
        }
    }
}
extern bool cardReady;
Preferences settings;
dentaku::platform::NamedMemoryStore namedMemoryStore;
bool namedMemoryMigrated = false;
dentaku::ui::ScienceLibrary scienceLibrary;
dentaku::ui::LicenseViewer licenseViewer;
dentaku::ui::DeviceInfoView deviceInfoView;
dentaku::keypad::KeyModes keyModes;
void syncKeyModeState() {
    shell.keyMode = unsigned(keyModes.mode);
    shell.alphaModifiers = (keyModes.upperPending() ? 1 : 0) | (keyModes.greekPending() ? 2 : 0);
}
dentaku::ui::KeymapViewer keymapViewer;
dentaku::ui::UnitsApp unitsApp;
dentaku::ui::SdApps sdApps;
dentaku::ui::StorageView storageView;
dentaku::ui::NamedMemoryView namedMemoryView;
dentaku::memory::NamedMemory namedMemory;
std::string namedMemoryLoadError;
extern std::string status;
dentaku::ui::Screen storageReturnScreen = dentaku::ui::Screen::Home;
void showScreen(dentaku::ui::Screen next, std::size_t initialSelection = 0);
void redraw();
void setGraphDefinitions(const std::vector<dentaku::graph::CurveDefinition> &definitions,
                         bool save = false, bool refreshNamedMemory = false);
void handleStorageAction(dentaku::ui::StorageAction action);
bool sdAppRunning = false;
std::shared_ptr<const std::vector<std::string>>
makeNamedMemoryNames(const dentaku::memory::NamedMemory &store) {
    std::vector<std::string> names;
    names.reserve(store.entries().size());
    for (const auto &entry : store.entries())
        names.push_back(entry.name);
    return std::make_shared<const std::vector<std::string>>(std::move(names));
}
void applyNamedMemoryNames(const std::shared_ptr<const std::vector<std::string>> &names) noexcept {
    namedMemoryNames = names;
    renderer.setNamedMemoryNames(names);
    resultRenderer.setNamedMemoryNames(names);
    editor.setNamedMemoryNames(names);
    inactiveEditor.setNamedMemoryNames(names);
    graphEditor.setNamedMemoryNames(names);
    unitsApp.setNamedMemoryNames(names);
    sdApps.setNamedMemoryNames(names);
}
void loadNamedMemory() {
    namedMemoryLoadError.clear();
    namedMemoryMigrated = false;
    const bool dedicatedReady = namedMemoryStore.begin();
    auto *source = dedicatedReady ? &namedMemoryStore.preferences() : &settings;
    const bool migrate =
        dedicatedReady && !source->isKey("namedMemory") && settings.isKey("namedMemory");
    if (migrate)
        source = &settings;
    const auto bytes = source->getBytesLength("namedMemory");
    if (!bytes) {
        if (source->isKey("namedMemory")) {
            namedMemoryLoadError = "Named memory type/length invalid; stored data retained";
            return;
        }
        engine.setNamedMemory(namedMemory);
        if (!dedicatedReady)
            namedMemoryLoadError = namedMemoryStore.error();
        return;
    }
    if (bytes > 16384) {
        namedMemoryLoadError = "Named memory exceeds 16 KiB; stored data retained";
        return;
    }
    std::string snapshot(bytes, '\0');
    if (source->getBytes("namedMemory", snapshot.data(), bytes) != bytes) {
        namedMemoryLoadError = "Named memory read failed; stored data retained";
        return;
    }
    try {
        dentaku::memory::NamedMemory candidate;
        candidate.restore(snapshot);
        auto enginePrepared = candidate;
        auto names = makeNamedMemoryNames(candidate);
        if (migrate) {
            auto &destination = namedMemoryStore.preferences();
            std::string verified(bytes, '\0');
            if (destination.putBytes("namedMemory", snapshot.data(), bytes) != bytes ||
                destination.getBytesLength("namedMemory") != bytes ||
                destination.getBytes("namedMemory", verified.data(), bytes) != bytes ||
                verified != snapshot)
                namedMemoryLoadError = "Named memory migration failed; legacy data retained";
            else
                namedMemoryMigrated = true;
        }
        if (!dedicatedReady)
            namedMemoryLoadError = namedMemoryStore.error();
        namedMemory = std::move(candidate);
        engine.setNamedMemory(std::move(enginePrepared));
        applyNamedMemoryNames(names);
    } catch (const std::exception &error) {
        namedMemoryLoadError =
            std::string("Named memory invalid; stored data retained: ") + error.what();
    }
}
void persistNamedMemory(dentaku::memory::NamedMemory candidate) {
    if (shell.busy || graphCompilePending || graphTools.busy || sdAppRunning)
        throw std::runtime_error("Wait for calculations and graph work before saving memory");
    const auto snapshot = candidate.snapshot();
    if (!namedMemoryLoadError.empty())
        throw std::runtime_error("Named memory load failed; stored data retained until repaired");
    if (!namedMemoryStore.ready())
        throw std::runtime_error("Named memory storage unavailable; previous data retained");
    auto &storage = namedMemoryStore.preferences();
    // Prepare both in-memory copies before touching NVS so allocation failure cannot
    // leave the durable catalog newer than the engine's catalog.
    auto enginePrepared = candidate;
    auto names = makeNamedMemoryNames(candidate);
    const auto oldBytes = storage.getBytesLength("namedMemory");
    std::string oldSnapshot;
    if (oldBytes) {
        if (oldBytes > 16384)
            throw std::runtime_error("Existing named memory exceeds 16 KiB; refusing overwrite");
        oldSnapshot.resize(oldBytes);
        if (storage.getBytes("namedMemory", oldSnapshot.data(), oldBytes) != oldBytes)
            throw std::runtime_error("Could not read existing named memory; refusing overwrite");
    }
    std::string verified(snapshot.size(), '\0');
    std::string rollbackCheck(oldBytes, '\0');
    const bool written =
        storage.putBytes("namedMemory", snapshot.data(), snapshot.size()) == snapshot.size();
    if (written) {
        const auto verifyBytes = storage.getBytesLength("namedMemory");
        if (verifyBytes == snapshot.size()) {
            if (storage.getBytes("namedMemory", verified.data(), verifyBytes) == verifyBytes &&
                verified == snapshot) {
                namedMemory = std::move(candidate);
                engine.setNamedMemory(std::move(enginePrepared));
                applyNamedMemoryNames(names);
                namedMemoryLoadError.clear();
                namedMemoryPlanarDirty = true;
                namedMemorySurfaceDirty = true;
                namedMemoryGraphDirty = true;
                return;
            }
        }
    }
    // A failed atomic NVS write may leave the old blob fully intact. Verify
    // that before attempting another write into potentially exhausted space.
    bool restored = storage.getBytesLength("namedMemory") == oldBytes;
    if (restored && oldBytes)
        restored = storage.getBytes("namedMemory", rollbackCheck.data(), oldBytes) == oldBytes &&
                   rollbackCheck == oldSnapshot;
    else if (restored)
        restored = !storage.isKey("namedMemory");
    if (!restored && oldBytes) {
        const bool rollbackWritten =
            storage.putBytes("namedMemory", oldSnapshot.data(), oldBytes) == oldBytes;
        if (rollbackWritten && storage.getBytesLength("namedMemory") == oldBytes) {
            restored =
                storage.getBytes("namedMemory", rollbackCheck.data(), oldBytes) == oldBytes &&
                rollbackCheck == oldSnapshot;
        }
    } else if (!restored) {
        const bool removed = storage.remove("namedMemory");
        restored = removed || storage.getBytesLength("namedMemory") == 0;
    }
    throw std::runtime_error(
        restored ? "Named memory save/readback failed; previous data retained"
                 : "Named memory save/readback failed; previous data restore failed");
}
void handleNamedMemoryAction(dentaku::ui::NamedMemoryView::Action action) {
    using Action = dentaku::ui::NamedMemoryView::Action;
    if (action == Action::Back) {
        showScreen(dentaku::ui::Screen::Settings,
                   dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Memory));
        return;
    }
    if (action == Action::None) {
        redraw();
        return;
    }
    try {
        if (shell.busy || graphCompilePending || graphTools.busy || sdAppRunning)
            throw std::runtime_error("Finish calculation or graph work before editing memory");
        auto candidate = namedMemory;
        if (action == Action::Save)
            candidate.define(namedMemoryView.originalName, namedMemoryView.name,
                             namedMemoryView.expression);
        else
            candidate.erase(namedMemoryView.originalName);
        persistNamedMemory(std::move(candidate));
        namedMemoryView.open(namedMemory);
        status = "Named memory saved";
        console.printf("MEMORY_SAVE entries=%u\n", unsigned(namedMemory.entries().size()));
    } catch (const std::exception &error) {
        namedMemoryView.error = error.what();
        status = namedMemoryView.error;
        console.printf("MEMORY_SAVE failed=%s\n", error.what());
    }
    redraw();
}
bool sdAppMemory = false;
std::string sdAppUpload;
std::string readSdAppFile(const std::string &file, std::size_t limit) {
    if (!cardReady || usbStorage.session.active)
        throw std::runtime_error("MicroSD unavailable; eject USB SD first");
    // File names have also been checked by parseIndex. Keep the reader bounded
    // even when called with a name from a serial command or a future UI.
    if (file.empty() || file.size() > 64 || file.find("..") != std::string::npos ||
        file.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_+-.") !=
            std::string::npos)
        throw std::runtime_error("Invalid SD app filename");
    const auto path = "/dentaku/apps/" + file;
    File data = storageFiles().open(path.c_str(), FILE_READ);
    if (!data || data.isDirectory())
        throw std::runtime_error("Missing " + path);
    if (data.size() > limit)
        throw std::length_error("SD app file exceeds limit");
    std::string text(data.size(), '\0');
    if (data.readBytes(text.data(), text.size()) != text.size())
        throw std::runtime_error("Incomplete SD app read");
    return text;
}
void reloadSdApps() {
    try {
        sdApps.reload(readSdAppFile);
    } catch (const std::exception &e) {
        sdApps.error = e.what();
    }
}
void restoreNormalAllocator() {
    heap_caps_malloc_extmem_enable(dentaku::config::normalPsramThreshold);
}
void sdAppMemoryMode(bool active) {
    if (active == sdAppMemory)
        return;
    if (shell.busy || graphCompilePending || graphTools.busy)
        throw std::runtime_error("Wait for the current calculation before opening SD apps");
    if (active) {
        renderer.configureCache(0, 0);
        resultRenderer.configureCache(0, 0);
        engine.configureResultCache(0, 0);
        scienceLibrary = {};
        heap_caps_malloc_extmem_enable(32);
    } else {
        restoreNormalAllocator();
        renderer.configureCache(dentaku::config::layoutEntries, dentaku::config::layoutBytes);
        resultRenderer.configureCache(dentaku::config::resultEntries, dentaku::config::resultBytes);
        engine.configureResultCache(casCacheEnabled ? dentaku::config::casCacheEntries : 0,
                                    casCacheEnabled ? dentaku::config::casCacheBytes : 0);
    }
    sdAppMemory = active;
    editorScene.invalidate();
}
void reloadUnits() {
    try {
        if (!cardReady)
            throw std::runtime_error("SD absent; loaded units retained");
        File file = storageFiles().open("/dentaku/units.json", FILE_READ);
        if (!file || file.isDirectory())
            throw std::runtime_error("Built-in units; no units.json");
        if (file.size() > 32768)
            throw std::runtime_error("Unit JSON exceeds 32 KiB");
        std::string json(file.size(), '\0');
        if (file.readBytes(json.data(), json.size()) != json.size())
            throw std::runtime_error("Incomplete unit JSON read");
        unitsApp.loadCatalog(json);
    } catch (const std::exception &error) {
        unitsApp.catalogStatus = error.what();
    }
    console.printf("UNITS catalog=%u status=%s\n", unsigned(unitsApp.catalog.size()),
                   unitsApp.catalogStatus.c_str());
}
void reloadKeymap() {
    try {
        if (!cardReady)
            throw std::runtime_error("SD absent (last map retained)");
        File file = storageFiles().open(dentaku::keypad::KeyModes::filePath, FILE_READ);
        if (!file || file.isDirectory())
            throw std::runtime_error("Missing /dentaku/keymap.json");
        const auto bytes = file.size();
        if (bytes > dentaku::keypad::KeyModes::maxFileBytes)
            throw std::runtime_error("Key JSON exceeds 16 KiB");
        std::string json(bytes, '\0');
        if (file.readBytes(json.data(), json.size()) != json.size())
            throw std::runtime_error("Incomplete key JSON read");
        keyModes.load(json);
    } catch (const std::exception &error) {
        keyModes.loadStatus = error.what();
    }
    console.printf("KEYMAP key3=%u key4=%u ram_bytes=%u status=%s\n", unsigned(keyModes.count(0)),
                   unsigned(keyModes.count(1)), unsigned(keyModes.allocatedBytes()),
                   keyModes.loadStatus.c_str());
}
std::string readScienceFile(const std::string &name, std::size_t maximum) {
    if (!cardReady)
        throw std::runtime_error("Insert SD and select RELOAD");
    const auto path = "/dentaku/science/" + name;
    File file = storageFiles().open(path.c_str(), FILE_READ);
    if (!file || file.isDirectory())
        throw std::runtime_error("Missing file: " + path);
    if (file.size() > maximum)
        throw std::runtime_error("Reference file too large");
    std::string text(file.size(), '\0');
    if (file.readBytes(text.data(), text.size()) != text.size())
        throw std::runtime_error("Incomplete SD read");
    return text;
}
bool mountCard();
bool archiveRamHistory();
void reloadScience() {
    // Reloading a reference must not unmount an already mounted volume and
    // detach the history readers. A newly mounted volume needs those readers.
    if (!cardReady && mountCard())
        archiveRamHistory();
    scienceLibrary.index(readScienceFile);
}
void openScience() {
    scienceLibrary.open(readScienceFile, (board::width - 24) / 7);
}
bool graphDegrees = false, surfaceDegrees = false;
bool graphPiNumeric = false, surfacePiNumeric = false;
TouchCalibration calibration;
TouchReading touchReading;
TouchDebounce touchDebounce;
TouchSchedule touchSchedule;
portMUX_TYPE touchIrqMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool touchIrqPending = false;
volatile uint32_t touchIrqCount = 0;
volatile bool touchAdcActive = false;
volatile uint32_t touchIrqIgnored = 0;
bool touchPollMode = false;
uint32_t touchReadCount = 0;

void ARDUINO_ISR_ATTR touchInterrupt() {
    // No SPI, display, allocation or logging from the interrupt handler.
    portENTER_CRITICAL_ISR(&touchIrqMux);
    ++touchIrqCount;
    if (touchAdcActive)
        ++touchIrqIgnored;
    else
        touchIrqPending = true;
    portEXIT_CRITICAL_ISR(&touchIrqMux);
}
bool takeTouchInterrupt() {
    portENTER_CRITICAL(&touchIrqMux);
    bool pending = touchIrqPending;
    touchIrqPending = false;
    portEXIT_CRITICAL(&touchIrqMux);
    return pending;
}
void touchStats() {
    portENTER_CRITICAL(&touchIrqMux);
    uint32_t interrupts = touchIrqCount;
    uint32_t ignored = touchIrqIgnored;
    portEXIT_CRITICAL(&touchIrqMux);
    console.printf("TOUCH mode=%s irq_events=%u spi_reads=%u active_ms=%u idle_ms=%u\n",
                   touchPollMode ? "poll" : "irq", unsigned(interrupts), unsigned(touchReadCount),
                   unsigned(TouchSchedule::activeMs), unsigned(TouchSchedule::idleMs));
    console.printf("TOUCH_IGNORED_DURING_ADC=%u\n", unsigned(ignored));
    console.printf("TOUCH_SAMPLE x=%d y=%d z1=%d z2=%d pressure=%d down=%u irq=%d\n",
                   touchReading.x, touchReading.y, touchReading.z1, touchReading.z2,
                   touchReading.pressure(), unsigned(touchReading.pressed()),
                   digitalRead(board::touchIrq));
}
bool touchDiagnostics = false, calibrationTesting = false;
void calibrationTestScreen();
void startCalibration();
uint32_t lastTouchReport = 0;
uint32_t lcdFrequency = board::lcdClockHz;
bool displayReady = false, cardReady = false, graphMode = false, calibrating = false;
struct BootTiming {
    uint32_t begin = 0, usb = 0, power = 0, storage = 0, workers = 0;
    uint32_t lcd = 0, backlight = 0, ready = 0, loop = 0;
} bootTiming;
uint32_t lcdResetHeldAt = 0;
void printBootTiming() {
    console.printf(
        "BOOT_TIMING begin_ms=%u usb_ms=%u power_ms=%u storage_ms=%u workers_ms=%u lcd_ms=%u backlight_ms=%u ready_ms=%u loop_ms=%u\n",
        unsigned(bootTiming.begin), unsigned(bootTiming.usb), unsigned(bootTiming.power),
        unsigned(bootTiming.storage), unsigned(bootTiming.workers), unsigned(bootTiming.lcd),
        unsigned(bootTiming.backlight), unsigned(bootTiming.ready), unsigned(bootTiming.loop));
}
void markBootStage(const char *name, uint32_t &stamp) {
    stamp = millis();
    console.printf("BOOT_STAGE stage=%s at_ms=%u setup_ms=%u\n", name, unsigned(stamp),
                   unsigned(stamp - bootTiming.begin));
}

bool touchWasDown = false, touchArmed = true;
TouchPoint rawCalibration[3];
const TouchPoint screenCalibration[3] = {
    {24, 64}, {board::width - 24, 64}, {24, board::height - 24}};
unsigned calibrationIndex = 0;
std::string lastInput, lastResult, lastConditions, status = "Ready: help via serial";
bool lastResultHasConstant = false, lastResultApproximate = false;
struct StoredCalculation {
    std::string input, result, conditions;
    bool constant = false, approximate = false;
};
StoredCalculation inactiveCalculation;
std::unique_ptr<dentaku::ui::MathBox> resultBox;
int tracePixel = board::width / 2;
dentaku::ui::MathViewport editorViewport, resultViewport;
dentaku::ui::MathDrag editorDrag, graphInputDrag, resultDrag;
dentaku::ui::MathLayout graphInputLayout;
int lastTouchX = 0, lastTouchY = 0;
void buildResultView(const AstNode &ast, bool hasConstant, bool approximate = false) {
    auto presentation = dentaku::ui::presentResult(ast, shell.decimalResults);
    shell.resultRounded = presentation.rounded || (shell.decimalResults && approximate);
    if (performanceLogs)
        console.printf("RESULT_VIEW mode=%s rounded=%d text=%s%s\n",
                       shell.decimalResults ? "DECIMAL" : "FRACTION", shell.resultRounded,
                       dentaku::ui::displayImaginary(astToString(*presentation.expression),
                                                     shell.engineeringImaginary)
                           .c_str(),
                       hasConstant ? " + 𝒞" : "");
    resultBox = dentaku::ui::boxFromResult(*presentation.expression, hasConstant);
}
void refreshResultView() {
    if (lastResult.empty()) {
        shell.resultRounded = false;
        return;
    }
    try {
        auto ast = Parser(tokenize(lastResult, true), 64).parse();
        buildResultView(*ast, lastResultHasConstant, lastResultApproximate);
    } catch (const std::exception &) { /* Preserve a symbolic result that cannot be reparsed. */
    }
    resultViewport = {};
    editorScene.invalidate();
}

uint16_t *graphBackground = nullptr;
int oldTraceX = -1;
unsigned demoIndex = 0;

bool readRtcTime(std::int64_t &utc);
dentaku::storage::FileTime captureStorageTime() {
    std::int64_t utc = 0;
    return readRtcTime(utc) ? dentaku::storage::FileTime::fromRtc(utc, rtcOffsetMinutes)
                            : dentaku::storage::FileTime{};
}
bool stampStorageFile(const std::string &path, const dentaku::storage::FileTime &time) {
    if (!cardReady || usbStorage.session.active ||
        (path != "/dentaku" && path.rfind("/dentaku/", 0) != 0) ||
        path.find("..") != std::string::npos)
        return false;
    auto &fs = storageFiles();
    const char *mount = fs.mountpoint();
    std::time_t modified = 0;
    if (!mount || !time.fatVfsTime(modified))
        return false;
    const auto physicalPath = std::string(mount) + path;
    const utimbuf times{modified, modified};
    struct stat verified{};
    return utime(physicalPath.c_str(), &times) == 0 && stat(physicalPath.c_str(), &verified) == 0 &&
           verified.st_mtime == modified;
}
void stampArchiveFile(const std::string &path, const dentaku::storage::FileTime &time) {
    // Metadata is ancillary to the journal's commit: never report a committed
    // record as unwritten, which could duplicate it when RAM history is retried.
    if (!stampStorageFile(path, time))
        console.printf("FILE_TIME_ERROR path=%s data_saved=1\n", path.c_str());
}

dentaku::ui::HistoryArchive::Files sdHistoryFiles() {
    return {[](const std::string &path) -> std::size_t {
                if (!cardReady || usbStorage.session.active)
                    throw std::runtime_error("SD not mounted");
                File f = storageFiles().open(path.c_str(), FILE_READ);
                if (!f && storageFiles().exists(path.c_str()))
                    throw std::runtime_error("SD file size read failed");
                return f ? f.size() : 0;
            },
            [](const std::string &path, std::size_t offset, void *buffer, std::size_t size) {
                if (!cardReady || usbStorage.session.active)
                    throw std::runtime_error("SD not mounted");
                if (!dentaku::storage::fileRangeFits(offset, size))
                    throw std::length_error("SD history file exceeds 32-bit File offsets");
                File f = storageFiles().open(path.c_str(), FILE_READ);
                if (!f || !f.seek(offset) || f.read(static_cast<uint8_t *>(buffer), size) != size)
                    throw std::runtime_error("SD history read failed");
            },
            [](const std::string &path, std::size_t offset, const void *buffer, std::size_t size) {
                if (!cardReady || usbStorage.session.active)
                    throw std::runtime_error("SD not mounted");
                if (!dentaku::storage::fileRangeFits(offset, size))
                    throw std::length_error("SD history file exceeds 32-bit File offsets");
                const auto time = captureStorageTime();
                if (!storageFiles().exists("/dentaku")) {
                    if (!storageFiles().mkdir("/dentaku"))
                        throw std::runtime_error("Cannot create SD history directory");
                    stampArchiveFile("/dentaku", time);
                }
                File f = storageFiles().open(path.c_str(),
                                             storageFiles().exists(path.c_str()) ? "r+" : "w+");
                if (!f || !f.seek(offset) ||
                    f.write(static_cast<const uint8_t *>(buffer), size) != size)
                    throw std::runtime_error("SD history write failed");
                f.flush();
                f.close();
                stampArchiveFile(path, time);
            }};
}
bool archiveRamHistory() {
    if (!cardReady)
        return false;
    try {
        if (!historyArchive) {
            dentaku::ui::HistoryArchive candidate(sdHistoryFiles());
            candidate.open();
            historyArchive = std::move(candidate);
        } else
            historyArchive->open();
        shell.attachHistoryArchive(historyArchive->count(), [](std::size_t i, bool parameters) {
            return historyArchive->at(i, parameters);
        });
        while (!shell.history().empty()) {
            historyArchive->append(shell.history().back());
            shell.acknowledgeOldestHistory();
            shell.attachHistoryArchive(historyArchive->count(), [](std::size_t i, bool parameters) {
                return historyArchive->at(i, parameters);
            });
        }
        return true;
    } catch (const std::exception &e) {
        console.printf("SD_HISTORY_ERROR %s; RAM history retained\n", e.what());
        return false;
    }
}
bool readRtcTime(std::int64_t &utc) {
    if (!rtcBusStarted) {
        rtcTimeValid = false;
        return false;
    }
    if (!rtcPresent)
        rtcPresent = rtc.begin();
    rtcTimeValid = rtcPresent && rtc.readUtc(utc);
    return rtcTimeValid;
}
void storeHistory(dentaku::ui::HistoryEntry entry) {
    if (!entry.timestampUtc) {
        std::int64_t utc = 0;
        if (readRtcTime(utc)) {
            entry.timestampUtc = utc;
            entry.timezoneOffsetMinutes = rtcOffsetMinutes;
        }
    }
    lastHistoryTimestampUtc = entry.timestampUtc;
    lastHistoryOffsetMinutes = entry.timezoneOffsetMinutes;
    const bool archiveReady = archiveRamHistory();
    if (archiveReady && historyArchive && shell.history().empty()) {
        try {
            historyArchive->append(entry);
            shell.archiveHistory(historyArchive->count(), [](std::size_t i, bool parameters) {
                return historyArchive->at(i, parameters);
            });
            return;
        } catch (const std::exception &e) {
            console.printf("SD_HISTORY_ERROR %s; RAM history retained\n", e.what());
        }
    }
    shell.addHistory(entry.input, entry.result, entry.conditions, entry.parameters,
                     entry.timestampUtc, entry.timezoneOffsetMinutes);
}
void discoverWorkspaceVariables() {
    if (editor.root().children.empty())
        return;
    try {
        workspace.discover(*editor.expression());
    } catch (const std::exception &e) {
        console.printf("WORKSPACE_INPUT %s\n", e.what());
    }
}
void ensureGraphBackground() {
    if (graphBackground)
        return;
    graphBackground = static_cast<uint16_t *>(
        heap_caps_malloc(board::width * board::height * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!graphBackground)
        throw std::bad_alloc();
}
bool checkpointWorkspace(bool inactive = false) {
    if (!cardReady)
        return false;
    try {
        std::string expression;
        const auto &storedEditor = inactive ? inactiveEditor : editor;
        if (!storedEditor.root().children.empty()) {
            auto ast = storedEditor.expression();
            expression = astToString(*ast);
            dentaku::workspace::CalculationWorkspace::parse(expression, workspaceBudget.limits);
        }
        if (!workspaceArchive) {
            dentaku::ui::HistoryArchive candidate(sdHistoryFiles(), "/dentaku/workspace");
            candidate.open();
            workspaceArchive = std::move(candidate);
        } else
            workspaceArchive->open();
        const auto &storedInput = inactive ? inactiveCalculation.input : lastInput;
        const auto &storedResult = inactive ? inactiveCalculation.result : lastResult;
        const auto &storedConditions = inactive ? inactiveCalculation.conditions : lastConditions;
        const bool matching =
            storedInput == expression && (inactive || (resultBox && !workspaceDirty));
        const auto time = captureStorageTime();
        workspaceArchive->append({expression, matching ? storedResult : "",
                                  matching ? storedConditions : "", workspace.snapshot(), time.utc,
                                  time.offsetMinutes});
        workspaceOnSD = true;
        return true;
    } catch (const std::exception &e) {
        console.printf("SD_WORKSPACE_ERROR %s; working state retained in RAM\n", e.what());
        return false;
    }
}
void restoreWorkspace() {
    workspaceStorageError.clear();
    if (!cardReady) {
        if (workspaceOnSD)
            workspaceStorageError = "Reinsert SD to restore workspace";
        return;
    }
    if (!workspaceOnSD && !workspace.parameters().empty())
        return;
    try {
        if (!workspaceArchive) {
            dentaku::ui::HistoryArchive candidate(sdHistoryFiles(), "/dentaku/workspace");
            candidate.open();
            workspaceArchive = std::move(candidate);
        } else
            workspaceArchive->open();
        if (!workspaceArchive->count())
            return;
        const auto entry = workspaceArchive->at(0);
        dentaku::workspace::CalculationWorkspace candidate(workspaceBudget.variables);
        candidate.restore(entry.parameters);
        dentaku::ui::MathEditor restored;
        restored.configure(workspaceBudget.limits.maxInputLength * 2, true);
        bool hasConstant = false;
        if (!entry.input.empty()) {
            auto ast = dentaku::workspace::CalculationWorkspace::parse(entry.input,
                                                                       workspaceBudget.limits);
            restored.load(*ast);
            hasConstant = ast->type == NodeType::FunctionCall && ast->text == "integrate" &&
                          ast->arguments.size() == 2;
        }
        StoredCalculation result{entry.input, entry.result, entry.conditions, hasConstant};
        inactiveEditor = std::move(restored);
        inactiveCalculation = std::move(result);
        workspace = std::move(candidate);
        workspaceOnSD = false;
    } catch (const std::exception &e) {
        workspaceStorageError = "SD workspace unavailable";
        console.printf("SD_WORKSPACE_ERROR %s; stored files preserved\n", e.what());
    }
}
void switchWorkspace(dentaku::ui::Screen next) {
    const bool entering = next == dentaku::ui::Screen::Advanced;
    if (entering == advancedActive)
        return;
    if (shell.busy || graphCompilePending || graphTools.busy)
        throw std::runtime_error(
            "Wait for the current calculation before switching workspace memory");
    hidePendingDisplay();
    const bool checkpointed = !entering && checkpointWorkspace();
    if (checkpointed) {
        workspace = dentaku::workspace::CalculationWorkspace{};
        editor = dentaku::ui::MathEditor{};
        std::string().swap(lastInput);
        std::string().swap(lastResult);
        std::string().swap(lastConditions);
        lastResultHasConstant = false;
        lastResultApproximate = false;
    }
    // Definitions/history are user data; only their derived models are dropped.
    auto view = graph.viewport();
    graph = dentaku::graph::GraphPlot{};
    graph.setViewport(view);
    if (surfaceGraph)
        suspendedSurfaceView = surfaceGraph->view();
    selectedGraphRegions.clear();
    graphAreaMessage.clear();
    surfaceGraph.reset();
    surfaceTrace.reset();
    graphOverlay.reset();
    graphTools = {};
    graphEditor = {};
    graphInputLayout = {};
    graphInputDrag.end();
    resultDrag.end();
    ++graphGeneration;
    ++graphCompileGeneration;
    heap_caps_free(graphBackground);
    graphBackground = nullptr;
    renderer.configureCache(entering ? 0 : dentaku::config::layoutEntries,
                            entering ? 0 : dentaku::config::layoutBytes);
    resultRenderer.configureCache(entering ? 0 : dentaku::config::resultEntries,
                                  entering ? 0 : dentaku::config::resultBytes);
    renderer.configureDepth(entering ? 132 : 64);
    resultRenderer.configureDepth(entering ? 132 : 64);
    resultBox.reset();
    editorScene.invalidate();
    scienceLibrary = {};
    licenseViewer = {};
    archiveRamHistory();
    engine.configureResultCache(0, 0);
    if (entering) {
        workspaceBudget = dentaku::workspace::MemoryBudget::fromFree(
            heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
            heap_caps_get_free_size(MALLOC_CAP_SPIRAM), dentaku::config::p4);
        if (!workspaceBudget.variables) {
            renderer.configureCache(dentaku::config::layoutEntries, dentaku::config::layoutBytes);
            resultRenderer.configureCache(dentaku::config::resultEntries,
                                          dentaku::config::resultBytes);
            renderer.configureDepth(64);
            resultRenderer.configureDepth(64);
            engine.configureResultCache(casCacheEnabled ? dentaku::config::casCacheEntries : 0,
                                        casCacheEnabled ? dentaku::config::casCacheBytes : 0);
            throw std::runtime_error("Insufficient free RAM for Advanced mode");
        }
        heap_caps_malloc_extmem_enable(32);
        inactiveEditor.configure(workspaceBudget.limits.maxInputLength * 2, true);
        workspace.configure(workspaceBudget.variables);
        restoreWorkspace();
        engine.setLimits(workspaceBudget.limits);
        engine.configureResultCache(0, 0);
    } else {
        restoreNormalAllocator();
        engine.setLimits(demoLimits());
        engine.configureResultCache(casCacheEnabled ? dentaku::config::casCacheEntries : 0,
                                    casCacheEnabled ? dentaku::config::casCacheBytes : 0);
    }
    std::swap(editor, inactiveEditor);
    std::swap(lastInput, inactiveCalculation.input);
    std::swap(lastResult, inactiveCalculation.result);
    std::swap(lastConditions, inactiveCalculation.conditions);
    std::swap(lastResultHasConstant, inactiveCalculation.constant);
    std::swap(lastResultApproximate, inactiveCalculation.approximate);
    advancedActive = entering;
    workspaceView.variables = workspaceView.editing = false;
    workspaceDirty = false;
    shell.geometry.top = entering ? dentaku::ui::ShellGeometry::contentTop + 24
                                  : dentaku::ui::ShellGeometry::contentTop;
    editorViewport = {};
    resultViewport = {};
    if (!lastResult.empty())
        try {
            auto current = editor.expression();
            if (astToString(*current) != lastInput)
                throw std::runtime_error("Edited expression has no matching result");
            auto tokens = tokenize(lastResult, true);
            auto ast = Parser(tokens, 16).parse();
            buildResultView(*ast, lastResultHasConstant, lastResultApproximate);
        } catch (const std::exception &) {
        }
    console.printf(
        "WORKSPACE active=%d free_internal=%u free_psram=%u variables=%u nodes=%u input=%u\n",
        advancedActive, unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), unsigned(workspaceBudget.variables),
        unsigned(engine.limits().maxNodes), unsigned(engine.limits().maxInputLength));
}

void serviceBattery(bool force);
bool configureBatteryProfile(bool persist);
bool inspectBatteryProfile();
bool inspectBatteryChemistry();
void serviceBatterySafety(bool freshGauge);
void handleBatterySafetyKey(unsigned key);
void persistBatterySafetyLock();
void enterBatterySafetyShutdown();
void restoreBatteryProfile();
bool stopBatteryChargeProbe(const char *reason);
void printBatteryStatus() {
    console.printf("BATTERY_DEBUG log=%u samples=%u overwritten=%llu setpoint_ma=%u pending=%u\n",
                   unsigned(batteryDebugLog.enabled()), unsigned(batteryDebugLog.size()),
                   static_cast<unsigned long long>(batteryDebugLog.overwritten()),
                   charger.chargeSetpointMa(), unsigned(settings.getBool("batDbgPend", false)));
    console.printf(
        "BATTERY id=0x%04x identified=%u available=%u present=%u soc_ready=%u raw_soc=%u mv=%u current_ma=%d remaining_mah=%u full_mah=%u flags=0x%04x temp_deci_k=%u age_ms=%u ui=%s\n",
        unsigned(batteryDeviceType), unsigned(batteryIdentified), unsigned(batteryAvailable),
        unsigned(batteryAvailable && batterySample.present),
        unsigned(batteryAvailable && batterySample.socReady),
        unsigned(batterySample.stateOfChargePercent),
        unsigned(batteryAvailable ? batterySample.voltageMillivolts : 0),
        batteryAvailable ? int(batterySample.averageCurrentMilliamps) : 0,
        unsigned(batterySample.remainingCapacityMah), unsigned(batterySample.fullChargeCapacityMah),
        unsigned(batterySample.flags), unsigned(batterySample.temperatureDeciKelvin),
        unsigned(lastBatterySuccess ? millis() - lastBatterySuccess : 0),
        shell.battery.text().c_str());
    console.printf("BATTERY_SAFETY locked=%u reasons=0x%x dialog=%u shutdown=%u\n",
                   unsigned(batterySafety.locked()), batterySafety.reasons(),
                   unsigned(batterySafety.dialog()), unsigned(batterySafetyShutdownWaiting));
    console.printf("BATTERY_SAFETY_OBSERVATION latest=0x%x charge_enabled=%u\n",
                   batterySafety.currentReasons(), unsigned(charger.chargingEnabled()));
    console.printf(
        "BATTERY_POWER active=%u sessions=%u longest_ms=%u minimum_mv=%u status_valid=%u\n",
        unsigned(batteryOnlyActive), unsigned(batteryOnlySessions), unsigned(batteryOnlyLongestMs),
        batteryOnlyMinimumMv, unsigned(chargerStatusValid));
    console.printf(
        "BATTERY_MODEL enabled=%u verified=%u flow_verified=%u charge_samples=%u discharge_samples=%u\n",
        unsigned(batteryProfileEnabled), unsigned(batteryProfileVerified),
        unsigned(batteryFlowConfirmed), batteryChargePositiveSamples,
        batteryDischargeNegativeSamples);
    console.printf("BATTERY_POWER_MEASUREMENT mw=%d\n",
                   batteryAvailable ? int(batterySample.averagePowerMilliwatts) : 0);
    console.printf("BATTERY_READ error=%u tx_status=%u busy=%u failed=%u cached=%u\n",
                   unsigned(batteryBus.lastError()), unsigned(batteryBus.lastTransmissionStatus()),
                   unsigned(batteryBusyReads), unsigned(batteryFailedReads),
                   unsigned(batteryRetryPending && batteryAvailable));
    console.printf("GAUGE_RESPONSE misses=%u error=%u\n", gaugeHealth.misses(),
                   unsigned(gaugeHealth.lost()));
    console.printf("BATTERY_CHARGE_PROBE active=%u elapsed_ms=%u\n",
                   unsigned(batteryChargeProbeActive),
                   unsigned(batteryChargeProbeActive ? millis() - batteryChargeProbeStarted : 0));
}
void info() {
    printBootTiming();
    printBatteryEndurance();
#if CONFIG_IDF_TARGET_ESP32P4
    console.printf("ACTIVITY_CLOCK changes=%u failures=%u worker=%u graph=%u\n",
                   clockChanges, clockFailures, workerMhz, graphMhz);
    console.printf("IDLE_TIMING intervals=%u elapsed_ms=%llu expected_ms=%llu min_ms=%u max_ms=%u max_error_ms=%u late_over_20=%u non90_frames=%u\n",
                   unsigned(idleTiming.intervals), (unsigned long long)idleTiming.total,
                   (unsigned long long)idleTiming.scheduled,
                   unsigned(idleTiming.intervals ? idleTiming.shortest : 0),
                   unsigned(idleTiming.longest), unsigned(idleTiming.maxError),
                   unsigned(idleTiming.slow), unsigned(idleTiming.offClock));
#endif
    console.printf("ANIMATION kind=%u active=%u frames=%u idle_seconds=%u shutdown_pending=%u\n",
                   unsigned(animationUse), unsigned(screenAnimation.active()),
                   unsigned(screenAnimation.frames()), shell.idleGifSeconds,
                   unsigned(shutdownGifPending));
    console.printf("IDLE_SHIP armed=%u elapsed_ms=%u inactivity_ms=%u\n",
                   unsigned(automaticIdle), unsigned(automaticIdle ? millis() - automaticIdleSince : 0),
                   unsigned(millis() - lastUserActivity));
    std::uint32_t memoryChecksum = 2166136261u;
    for (unsigned char byte : namedMemory.snapshot())
        memoryChecksum = (memoryChecksum ^ byte) * 16777619u;
    console.printf("NAMED_MEMORY entries=%u editing=%u load_error=%u checksum=%08lx\n",
                   unsigned(namedMemory.entries().size()), unsigned(namedMemoryView.editing),
                   unsigned(!namedMemoryLoadError.empty()),
                   static_cast<unsigned long>(memoryChecksum));
    console.printf("NAMED_MEMORY_STORE ready=%u migrated=%u error=%u\n",
                   unsigned(namedMemoryStore.ready()), unsigned(namedMemoryMigrated),
                   unsigned(!namedMemoryLoadError.empty()));
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    dentaku::diagnostic::printPreviousPanic(console);
#endif
    console.printf(
        "RESET_REASON=%u UPTIME_MS=%u PREVIOUS_DIAG_VALID=%u PREVIOUS_WORKER_STAGE=%u PREVIOUS_UI_STAGE=%u CAS_STACK_FREE=%u UI_STACK_FREE=%u UI_STACK_BYTES=%u\n",
        unsigned(esp_reset_reason()), unsigned(millis()), unsigned(previousDiagnosticValid),
        unsigned(previousWorkerStage), unsigned(previousUiStage),
        calculationWorkerHandle ? unsigned(uxTaskGetStackHighWaterMark(calculationWorkerHandle))
                                : 0u,
        unsigned(uxTaskGetStackHighWaterMark(nullptr)), unsigned(dentaku::config::uiStackBytes));
    console.printf("USB_DEV_REBOOT=%u\n", unsigned(DENTAKU_USB_DEV_REBOOT));
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
    console.printf("USB_SERIAL=%s\n", USB.serialNumber());
#endif
    console.printf("POWER_BUTTON_RESUME=%u\n", unsigned(powerButtonResume));
    console.printf("SD_FILESYSTEM exfat=%u\n", unsigned(DENTAKU_EXFAT));
    printBatteryStatus();
    console.printf("SD_CARD present=%u local_mounted=%u width=%u clock_khz=%u\n",
                   unsigned(board::sdDetect >= 0 && digitalRead(board::sdDetect) == LOW),
                   unsigned(cardReady && !internalStorageSelected),
                   cardReady && !internalStorageSelected ? mountedSdProfile.width : 0u,
                   cardReady && !internalStorageSelected ? mountedSdProfile.clockKHz : 0u);
    console.printf("STORAGE_SOURCE internal=%u initialized=%u blank=%u capacity_bytes=%llu\n",
                   unsigned(internalStorageSelected), unsigned(flashStorage.initialized()),
                   unsigned(flashStorage.needsInitialization()),
                   static_cast<unsigned long long>(
                       usbStorage.ready() && internalStorageSelected ? flashStorage.capacityBytes()
                       : internalStorageSelected ? flashStorage.localCapacityBytes()
                       : cardReady               ? SD_MMC.cardSize()
                                                 : 0));
    console.printf("UI_SELECTION=%u SD_MOUNTED=%u\n", unsigned(shell.selection),
                   unsigned(cardReady));
    console.printf(
        "MEMORY_POLICY normal_psram_threshold=%u cas_stack_bytes=%u layout_budget=%u result_budget=%u cas_budget=%u history_budget=%u\n",
        unsigned(dentaku::config::normalPsramThreshold), unsigned(dentaku::config::casStackBytes),
        unsigned(dentaku::config::layoutBytes), unsigned(dentaku::config::resultBytes),
        unsigned(dentaku::config::casCacheBytes), unsigned(dentaku::config::historyBytes));
    console.printf(
        "UI_PALETTE=2 UI_LIGHT=%u UI_SCREEN=%u UI_ERROR=%u UI_DECIMAL=%u UI_IMAGINARY_J=%u\n",
        unsigned(shell.light), unsigned(shell.screen), unsigned(shell.statusError),
        unsigned(shell.decimalResults), unsigned(shell.engineeringImaginary));
    console.printf("DEVICE_IDENTITY state=%u lot=%s calculator_id=%s mcu_id=%s\n",
                   unsigned(deviceInfoView.identity.state),
                   deviceInfoView.identity.valid() ? deviceInfoView.identity.record.lot.c_str()
                                                   : "N/A",
                   deviceInfoView.identity.valid()
                       ? dentaku::identity::displayNumber(deviceInfoView.identity.record).c_str()
                       : "N/A",
                   deviceInfoView.chipId.c_str());
    console.printf("CHIP=%s FLASH=%u PSRAM=%u FREE_HEAP=%u FREE_PSRAM=%u\n", ESP.getChipModel(),
                   unsigned(ESP.getFlashChipSize()), unsigned(ESP.getPsramSize()),
                   unsigned(ESP.getFreeHeap()), unsigned(ESP.getFreePsram()));
    console.printf(
        "LARGEST_INTERNAL=%u LARGEST_PSRAM=%u NUMERIC=%s DIGITS=%u ANGLE=%s\n",
        unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)),
        shell.certifiedNumbers ? "certified" : "normal", unsigned(shell.certifiedDigits),
        shell.degrees ? "DEG" : "RAD");
    console.printf("PI_MODE=%s CERT_PRIORITY=%s\n", shell.piNumeric ? "NUMERIC" : "SYMBOLIC",
                   shell.certifiedNumbers ? (shell.certifiedDigits == 48 ? "CERT48" : "CERT32")
                                          : "NONE");
    touchStats();
    console.printf("CPU_MHZ=%u CAS_CORE=%d UI_CORE=%d LP_KEYS=0 KEYPAD=%s SD_BUS=%s WIRING=%s\n",
                   unsigned(getCpuFrequencyMhz()), dentaku::config::casCore,
                   dentaku::config::uiCore, board::prototype ? "GPIO_2" : "TCA8418",
                   mountedSdProfile.width == 1 ? "SDMMC_1BIT" : "SDMMC_4BIT",
                   board::prototype ? "PROTOTYPE" : "PCB");
    console.println(
        "PERF_FEATURES=compact-multiply,exact-diff,cas-cache,axis-values,span-font,partial-scene,polynomial-integral,display-timing,whole-math-cache,visible-math,arrays,graph-editor,graph-pan,graph-analysis,parametric,polar,table");
    console.printf(
        "HISTORY storage=%s total=%u ram_entries=%u ram_bytes=%u WORKSPACE=%d parameters=%u\n",
        historyArchive ? "SD" : "RAM", unsigned(shell.historySize()),
        unsigned(shell.history().size()), unsigned(shell.historyBytes()), advancedActive,
        unsigned(workspace.parameters().size()));
    std::int64_t clockUtc = 0;
    const bool clockValid = readRtcTime(clockUtc);
    console.printf("RTC_STATUS present=%u valid=%u epoch=%lld offset_min=%d\n",
                   unsigned(rtcPresent), unsigned(clockValid),
                   static_cast<long long>(clockValid ? clockUtc : 0), rtcOffsetMinutes);
    std::uint8_t rtcFlags = 0, rtcControl = 0, rtcBackup = 0;
    const bool rtcRegisters = rtcBusStarted && rtcPresent && rtcBus.read(0x0e, rtcFlags) &&
                              rtcBus.read(0x0f, rtcControl) && rtcBus.read(0x18, rtcBackup);
    console.printf("RTC_REGISTERS read=%u flags=0x%02x control=0x%02x backup=0x%02x\n",
                   unsigned(rtcRegisters), unsigned(rtcFlags), unsigned(rtcControl),
                   unsigned(rtcBackup));
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    if (shell.screen == dentaku::ui::Screen::Clock)
        console.printf(
            "CLOCK_EDIT selected=%u year=%d month=%d day=%d hour=%d minute=%d second=%d offset_min=%d\n",
            unsigned(clockView.selectedField()), clockView.field(0), clockView.field(1),
            clockView.field(2), clockView.field(3), clockView.field(4), clockView.field(5),
            clockView.offsetMinutes());
#endif
    console.printf("SESSION_HISTORY_TIME epoch=%lld offset_min=%d\n",
                   static_cast<long long>(lastHistoryTimestampUtc), lastHistoryOffsetMinutes);
    console.printf("SHUTDOWN_CONFIRM=%u POWER_OFF_PENDING=%u\n",
                   unsigned(shutdownConfirmation.active), unsigned(powerOffRequested));
    console.printf("BATTERY_LOW_LOCK=%u BATTERY_LOW_WARNING=%u BATTERY_FULL_HOLD=%u\n",
                   unsigned(lowBattery.locked()), unsigned(lowBattery.warningActive()),
                   unsigned(chargeCompletion.held()));
    console.printf("ALPHA_INPUT upper_next=%u greek_next=%u\n", unsigned(keyModes.upperPending()),
                   unsigned(keyModes.greekPending()));
    console.printf("KEYMODE=%s KEYMAP_KEY3=%u KEYMAP_KEY4=%u KEYMAP_RAM=%u KEY_IRQ_GPIO=%d\n",
                   dentaku::keypad::modeNames[unsigned(keyModes.mode)], unsigned(keyModes.count(0)),
                   unsigned(keyModes.count(1)), unsigned(keyModes.allocatedBytes()),
                   board::keypadIrq);
    console.printf(
        "USB_SD active=%u ready=%u connected=%u ejected=%u failed=%u reads=%u writes=%u errors=%u\n",
        unsigned(usbStorage.session.active), unsigned(usbStorage.ready()),
        unsigned(usbStorage.session.connected), unsigned(usbStorage.session.ejected),
        unsigned(usbStorage.session.failed), unsigned(usbStorage.reads()),
        unsigned(usbStorage.writes()), unsigned(usbStorage.errors()));
    console.printf("CAS_BACKEND=%s\n", giacEnabled ? "auto (Giac + native numerical)" : "native");
    console.printf("BACKLIGHT_GPIO=%d BACKLIGHT_READY=%u BRIGHTNESS=%u\n", board::lcdLed,
                   unsigned(shell.backlightAvailable), shell.brightness);
    console.printf("BACKLIGHT_EFFECTIVE level=%u dim_entries=%u gif_dim_entries=%u\n",
                   backlight.enabled() ? backlight.level() : 0u, dimEntries, gifDimEntries);
    console.printf("SDAPP_RUNNING=%u SDAPP_UPLOAD_BYTES=%u\n", unsigned(sdAppRunning),
                   unsigned(sdAppUpload.size()));
    console.printf("LCD_SPI_HZ=%u TOUCH_CALIBRATED=%d\n", unsigned(lcdFrequency),
                   calibration.valid());
    console.printf("PROFILE=%s LCD=%dx%d\n", dentaku::config::model, board::width, board::height);
    console.printf("POWER_CONTROLLER=%s POWER_VIN=%u POWER_FAULTS=%u\n",
                   charger.ready() ? "BQ25186" : "unavailable", chargerStatus.adapterPresent(),
                   unsigned(chargerStatus.faults));
    console.printf(
        "POWER_STATUS stat0=0x%02x stat1=0x%02x flags=0x%02x ilim=%u vdppm=%u vindpm=%u thermal=%u\n",
        unsigned(chargerStatus.charger), unsigned(chargerStatus.button),
        unsigned(chargerStatus.faults), unsigned(bool(chargerStatus.charger & 0x10)),
        unsigned(bool(chargerStatus.charger & 8)), unsigned(bool(chargerStatus.charger & 4)),
        unsigned(bool(chargerStatus.charger & 2)));
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    console.printf("PROTOTYPE_USB_ONLY=%u LOW_LOAD=%u\n", unsigned(prototypeUsbOnly),
                   unsigned(prototypeLowLoad));
#endif
    console.printf(
        "CONSOLE=%s USB_SEN_GPIO=%d CHARGE_PROFILE=%u CHARGE_ENABLED=%u USB_INPUT_LIMIT_MA=%u\n",
        board::prototype ? "UART_PROTOTYPE" : "USB_OTG_CDC", board::usbDetect,
        unsigned(charger.chargingProfile()), unsigned(charger.chargingEnabled()),
        charger.inputLimitMa());
    for (const auto &contact : board::contacts)
        console.printf("Connector %-5s -> GPIO%-2d : %s\n", contact.devkitLabel, contact.gpio,
                       contact.role);
}
void header(const char *) {
    shell.sdReady = cardReady;
    if (shell.status != status)
        shell.statusError = false;
    shell.status = status;
    shell.chrome(canvas);
}
void footer() {
    header("");
}
void updateTheme() {
    auto colors = shell.colors();
    background = colors.background;
    foreground = colors.text;
    accent = colors.accent;
}
bool editorRedrawPending = false;
bool editorFollowCursor = true;
void renderEditor(bool followCursor = true) {
    editorRedrawPending = true;
    editorFollowCursor = followCursor;
}
void redraw();
void openClockSettings();
void handleClockAction(dentaku::ui::ClockView::Action action);
void openBatteryDebug();
void serviceBatteryDebug();
void refreshBatteryDebugView();
void handleBatteryDebugAction(dentaku::ui::BatteryDebugView::Action action);
bool batteryChargingApprovalHealthy();
bool paintShutdownConfirmation() {
    if (displayReady && batterySafety.dialog() != dentaku::battery::BatterySafety::Dialog::None) {
        canvas.resetClip();
        const bool healthy = batteryChargingApprovalHealthy();
        dentaku::ui::paintBatterySafety(
            canvas, shell,
            batterySafety.dialog() == dentaku::battery::BatterySafety::Dialog::Shutdown,
            batterySafety.mayApprove(healthy), batterySafety.reasonText());
        canvas.flush(lcd);
        return true;
    }
    if (displayReady && (lowBattery.chargeOnly() || lowBattery.warningActive())) {
        canvas.resetClip();
        if (lowBattery.chargeOnly())
            lowBattery.paintChargeOnly(canvas, shell);
        else
            lowBattery.paintWarning(canvas, shell);
        canvas.flush(lcd);
        return true;
    }
    if (!shutdownConfirmation.active || !displayReady)
        return false;
    canvas.resetClip();
    bool usbPowered = false;
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
    usbPowered = usbLink.present();
#endif
    shutdownConfirmation.paint(canvas, shell, usbPowered);
    canvas.flush(lcd);
    return true;
}
void renderEditorNow() {
    if (paintShutdownConfirmation())
        return;
    if (advancedActive && workspaceView.variables) {
        redraw();
        return;
    }
    if (!displayReady)
        return;
    const uint32_t started = micros();
    const auto buildsBefore = renderer.layoutBuilds() + resultRenderer.layoutBuilds();
    const int inputFont = renderer.viewportFontSize(editor.root(), shell.largeMath ? 20 : 16,
                                                    shell.geometry.editorMathHeight());
    auto frame = renderer.update(editor.root(), inputFont, editor.cursorRow(),
                                 editor.cursorOffset(), !shell.cursorBlink || cursorVisible);
    uint32_t measureUs = micros() - started;
    // Follow the cursor into long or tall expressions without changing the expression itself.
    editorViewport.limit(frame.layout.width + 2, frame.layout.height, board::width - 32,
                         shell.geometry.editorMathHeight());
    if (editorFollowCursor)
        for (const auto &stop : frame.layout.stops)
            if (stop.row == editor.cursorRow() && stop.offset == editor.cursorOffset()) {
                editorViewport.follow(stop.bounds, frame.layout.width + 2, frame.layout.height,
                                      board::width - 32, shell.geometry.editorMathHeight());
                break;
            }
    const auto colors = shell.colors();
    auto plan = editorScene.update(bool(frame.dirty), shell.light, inputFont, editorViewport.x,
                                   editorViewport.y, resultBox ? resultBox->id : 0,
                                   resultViewport.x, resultViewport.y);
    if (plan.full) {
        canvas.fillScreen(background);
        shell.editorPanels(canvas);
        if (advancedActive)
            workspaceView.tabs(canvas, shell);
    }
    if (plan.input) {
        canvas.clip(14, shell.geometry.top + 24, board::width - 28,
                    shell.geometry.editorMathHeight() + 4);
        canvas.fillRect(14, shell.geometry.top + 24, board::width - 28,
                        shell.geometry.editorMathHeight() + 4, colors.panel);
        canvas.math(frame.layout, 16 - editorViewport.x, shell.geometry.top + 26 - editorViewport.y,
                    foreground);
        canvas.resetClip();
    }
    if (plan.result) {
        canvas.clip(14, shell.geometry.resultTop() + 22, board::width - 28,
                    shell.geometry.resultMathHeight() + 4);
        canvas.fillRect(14, shell.geometry.resultTop() + 22, board::width - 28,
                        shell.geometry.resultMathHeight() + 4, colors.raised);
        if (resultBox) {
            const uint32_t measureStarted = micros();
            const auto &layout = resultRenderer.measureResult(
                *resultBox, resultRenderer.viewportFontSize(*resultBox, shell.largeMath ? 20 : 16,
                                                            shell.geometry.resultMathHeight()));
            resultViewport.limit(layout.width, layout.height, board::width - 32,
                                 shell.geometry.resultMathHeight());
            measureUs += micros() - measureStarted;
            canvas.math(layout, 16 - resultViewport.x,
                        shell.geometry.resultTop() + 24 - resultViewport.y, foreground);
        } else
            canvas.label(16, shell.geometry.resultTop() + 28, "Press EXE to calculate",
                         colors.muted);
        canvas.resetClip();
    }
    header("");
    const uint32_t layoutDone = micros();
    const uint32_t builds = renderer.layoutBuilds() + resultRenderer.layoutBuilds() - buildsBefore;
    uint32_t transferred = 0;
    if (plan.full) {
        canvas.flush(lcd);
        transferred = canvas.lastPixels();
    } else {
        auto flushRegion = [&](int x, int y, int width, int height) {
            canvas.flush(lcd, x, y, width, height);
            transferred += canvas.lastPixels();
        };
        // Avoid comparing untouched PSRAM across the entire screen on each result.
        flushRegion(0, 0, board::width, dentaku::ui::ShellGeometry::headerHeight);
        if (plan.input)
            flushRegion(14, shell.geometry.top + 24, board::width - 28,
                        shell.geometry.editorMathHeight() + 4);
        if (plan.result)
            flushRegion(14, shell.geometry.resultTop() + 22, board::width - 28,
                        shell.geometry.resultMathHeight() + 4);
        flushRegion(0, board::height - shell.geometry.footer, board::width, shell.geometry.footer);
    }
    const uint32_t finished = micros();
    if (performanceLogs)
        console.printf(
            "FRAME layout_us=%u lcd_us=%u pixels=%u measure_us=%u paint_us=%u layout_builds=%u\n",
            unsigned(layoutDone - started), unsigned(finished - layoutDone), unsigned(transferred),
            unsigned(measureUs), unsigned(layoutDone - started - measureUs), unsigned(builds));
    if (awaitingDisplay) {
        console.printf(
            "DISPLAY shown=1 ready_us=%u frame_us=%u lcd_us=%u pixels=%u measure_us=%u paint_us=%u layout_builds=%u\n",
            unsigned(finished - pendingDisplayStart), unsigned(layoutDone - started),
            unsigned(finished - layoutDone), unsigned(transferred), unsigned(measureUs),
            unsigned(layoutDone - started - measureUs), unsigned(builds));
        awaitingDisplay = false;
    }
}
// Cursor-only update avoids clearing/repainting the whole scene.
void renderCursor() {
    if (paintShutdownConfirmation())
        return;
    const int inputFont = renderer.viewportFontSize(editor.root(), shell.largeMath ? 20 : 16,
                                                    shell.geometry.editorMathHeight());
    auto frame = renderer.update(editor.root(), inputFont, editor.cursorRow(),
                                 editor.cursorOffset(), !shell.cursorBlink || cursorVisible);
    if (!frame.dirty)
        return;
    auto rect = *frame.dirty;
    int left = std::max(14, rect.x + 16 - editorViewport.x);
    int top =
        std::max(shell.geometry.top + 24, rect.y + shell.geometry.top + 26 - editorViewport.y);
    int right = std::min(board::width - 14, rect.x + 16 - editorViewport.x + rect.width);
    int bottom = std::min(shell.geometry.top + 26 + shell.geometry.editorMathHeight() + 2,
                          rect.y + shell.geometry.top + 26 - editorViewport.y + rect.height);
    if (right <= left || bottom <= top)
        return;
    canvas.clip(left, top, right - left, bottom - top);
    canvas.fillRect(left, top, right - left, bottom - top, shell.colors().panel);
    canvas.math(frame.layout, 16 - editorViewport.x, shell.geometry.top + 26 - editorViewport.y,
                foreground);
    canvas.resetClip();
    canvas.flush(lcd, left, top, right - left, bottom - top);
}
std::unique_ptr<AstNode> parseExpression(const std::string &text);
void renderGraphEditor(bool blinkFrame = false) {
    if (paintShutdownConfirmation())
        return;
    if (!displayReady)
        return;
    if (!blinkFrame) {
        cursorVisible = true;
        lastCursorBlink = millis();
    }
    hidePendingDisplay();
    editorScene.invalidate();
    const auto &field = graphEditor.input().root();
    const auto bounds = dentaku::ui::GraphFunctionEditor::previewBounds(shell.geometry);
    graphInputLayout = resultRenderer.measure(
        field, resultRenderer.viewportFontSize(field, shell.largeMath ? 20 : 16, bounds.height));
    const bool showCursor = !shell.cursorBlink || cursorVisible;
    graphEditor.paint(canvas, shell, graphInputLayout, showCursor);
    header("");
    if (blinkFrame)
        canvas.flush(lcd, bounds.x, bounds.y, bounds.width, bounds.height);
    else
        canvas.flush(lcd);
    if (performanceLogs)
        console.printf("GRAPH_CURSOR visible=%u blink=%u\n", unsigned(showCursor),
                       unsigned(shell.cursorBlink));
}
std::vector<dentaku::graph::CurveDefinition> planarDefinitions, surfaceDefinitions;
void selectGraphDimension(bool surface);
void showScreen(dentaku::ui::Screen next, std::size_t initialSelection);
void openGraphEditor() {
    if (advancedActive)
        showScreen(dentaku::ui::Screen::Home);
    ++graphCompileGeneration;
    graphRedrawPending = false;
    graphTools.open = false;
    graphEditor.openDefinitions(shell.graphSurface ? surfaceDefinitions : planarDefinitions);
    graphEditing = true;
    graphMode = false;
    editorRedrawPending = false;
    shell.navigate(dentaku::ui::Screen::Graph);
    status = "Keys / serial: input; PLOT applies";
    renderGraphEditor();
}
void panGraph(int horizontal, int vertical) {
    traceParameter.reset();
    if (shell.graphSurface && surfaceGraph) {
        surfaceGraph->rotate(horizontal * .15, vertical * .1);
        surfaceTrace.reset();
    } else
        graph.panDirection(horizontal, vertical, dentaku::config::graphPanFraction);
    graphRedrawPending = true;
}
void renderSurfaceGraph() {
    activityClock(true);
    graphMhz = getCpuFrequencyMhz();
    if (!displayReady || !surfaceGraph)
        return;
    graphRedrawPending = false;
    hidePendingDisplay();
    editorScene.invalidate();
    const uint32_t start = micros();
    const auto &frame = surfaceGraph->render();
    const uint32_t sampled = micros();
    auto colors = shell.colors();
    canvas.fillScreen(background);
    dentaku::ui::paintGraph(canvas, frame, graphTop, background, colors.panel, colors.muted,
                            dentaku::ui::surfaceSeriesColor(0, shell.light),
                            dentaku::ui::surfaceSeriesColor(1, shell.light), colors.muted);
    dentaku::ui::paintSurfaceOrientation(canvas, surfaceGraph->view(), graphTop, colors);
    if (surfaceTrace) {
        char text[80];
        snprintf(text, sizeof(text), "G%u x=%.3g y=%.3g z=%.3g", unsigned(traceCurve + 1),
                 surfaceTrace->x, surfaceTrace->y, surfaceTrace->z);
        status = text;
        canvas.clip(0, graphTop, board::width, graphHeight);
        canvas.fillCircle(int(std::lround(surfaceTrace->px)),
                          graphTop + int(std::lround(surfaceTrace->py)), 3, colors.text);
        canvas.resetClip();
    } else
        status = "3D: arrows rotate; XYZ trace; HOME resets";
    header("");
    shell.graphControls(canvas, true);
    canvas.flush(lcd);
    if (performanceLogs)
        console.printf("GRAPH3D sample_us=%u draw_lcd_us=%u passes=%u bytes=%u grid=%u\n",
                       unsigned(sampled - start), unsigned(micros() - sampled),
                       unsigned(surfaceGraph->samplePasses()),
                       unsigned(surfaceGraph->storageBytes()), dentaku::config::surfaceGrid);
}
void renderTrace() {
    if (shell.graphSurface && surfaceGraph) {
        renderSurfaceGraph();
        return;
    }
    if (!displayReady || !graphBackground)
        return;
    if (shell.graphAreaMode) {
        char text[90];
        snprintf(text, sizeof(text), "Area[%u] ~%.8g",
                 unsigned(selectedGraphRegions.regions.size()), selectedGraphRegions.total());
        status = graphAreaMessage.empty() ? text : graphAreaMessage;
        footer();
        shell.graphControls(canvas);
        canvas.flush(lcd, 0, board::height - 46, board::width, 46);
        return;
    }
    // Restore the previous trace stripe from the cached graph, not by re-evaluating functions.
    auto restore = [&](int x) {
        if (x < 0)
            return;
        int first = std::max(0, x - 4), last = std::min((board::width - 1), x + 4);
        for (int y = graphTop; y < graphTop + graphHeight; ++y)
            std::memcpy(canvas.pixels() + y * board::width + first,
                        graphBackground + y * board::width + first, (last - first + 1) * 2);
        canvas.flush(lcd, first, graphTop, last - first + 1, graphHeight);
    };
    restore(oldTraceX);
    canvas.fillRect(0, board::height - 46, board::width, 24, background);
    auto point = traceParameter && traceCurve < graph.size()
                     ? graph.program(traceCurve).point(*traceParameter, graph.viewport())
                     : graph.trace(traceCurve, tracePixel);
    if (point) {
        char text[64];
        snprintf(text, sizeof(text), "G%u x=%.5g y=%.5g", unsigned(traceCurve + 1), point->x,
                 point->y);
        if (graph.program(traceCurve).mode != dentaku::graph::CurveMode::Cartesian)
            snprintf(text, sizeof(text), "u=%.4g x=%.4g y=%.4g", point->parameter, point->x,
                     point->y);
        status = text;
        if (point->px >= 0 && point->px < board::width && point->py >= 0 &&
            point->py < graphHeight) {
            canvas.clip(0, graphTop, board::width, graphHeight);
            canvas.fillCircle(int(std::lround(point->px)), graphTop + int(std::lround(point->py)),
                              3, shell.colors().text);
            canvas.resetClip();
        }
    } else
        status = graph.size() ? "Undefined at this parameter" : "No curves: tap F(x)";
    footer();
    shell.graphControls(canvas);
    int nextX =
        point && point->px >= 0 && point->px < board::width ? int(std::lround(point->px)) : -1;
    if (nextX >= 0)
        canvas.flush(lcd, std::max(0, nextX - 4), graphTop,
                     std::min(9, board::width - std::max(0, nextX - 4)), graphHeight);
    canvas.flush(lcd, 0, board::height - 46, board::width, 24);
    canvas.flush(lcd, 0, board::height - shell.geometry.footer, board::width,
                 shell.geometry.footer);
    oldTraceX = nextX;
}
void paintGraphOverlay() {
    if (!graphOverlay || !graphTools.result.ok)
        return;
    const auto &request = *graphOverlay;
    const auto &result = graphTools.result;
    const auto &v = graph.viewport();
    canvas.clip(0, graphTop, board::width, graphHeight);
    if (request.kind == dentaku::graph::AnalysisKind::Tangent &&
        (result.value || result.verticalTangent) && !result.points.empty()) {
        const auto &point = result.points[0];
        double y1 = result.verticalTangent ? v.ymin : point.y + *result.value * (v.xmin - point.x);
        double y2 = result.verticalTangent ? v.ymax : point.y + *result.value * (v.xmax - point.x);
        auto line =
            dentaku::graph::clipWorldSegment(v, result.verticalTangent ? point.x : v.xmin, y1,
                                             result.verticalTangent ? point.x : v.xmax, y2);
        if (line)
            canvas.drawLine(int(std::lround(line->x1)), graphTop + int(std::lround(line->y1)),
                            int(std::lround(line->x2)), graphTop + int(std::lround(line->y2)),
                            shell.colors().text);
    }
    if ((request.kind == dentaku::graph::AnalysisKind::Integral ||
         request.kind == dentaku::graph::AnalysisKind::Area) &&
        request.first < graph.size()) {
        const double a = std::min(request.lower, request.upper),
                     b = std::max(request.lower, request.upper);
        for (int pixel = 0; pixel < board::width; pixel += 4) {
            double x = v.worldX(pixel);
            if (x < a || x > b)
                continue;
            auto y1 = graph.program(request.first).first.evaluate(x);
            auto y2 =
                request.kind == dentaku::graph::AnalysisKind::Area && request.second < graph.size()
                    ? graph.program(request.second).first.evaluate(x)
                    : std::optional<double>(0);
            if (!y1 || !y2)
                continue;
            auto line = dentaku::graph::clipWorldSegment(v, x, *y1, x, *y2);
            if (line)
                canvas.drawLine(pixel, graphTop + int(std::lround(line->y1)), pixel,
                                graphTop + int(std::lround(line->y2)), 0x6b6d);
        }
    }
    for (const auto &point : result.points) {
        double px = v.pixelX(point.x), py = v.pixelY(point.y);
        if (std::isfinite(px) && std::isfinite(py) && px >= 0 && px < board::width && py >= 0 &&
            py < graphHeight)
            canvas.fillCircle(int(std::lround(px)), graphTop + int(std::lround(py)), 3,
                              shell.colors().warning);
    }
    canvas.resetClip();
}
void renderGraph() {
    activityClock(true);
    graphMhz = getCpuFrequencyMhz();
    if (paintShutdownConfirmation())
        return;
    ensureGraphBackground();
    if (shell.graphSurface && surfaceGraph) {
        renderSurfaceGraph();
        return;
    }
    graphRedrawPending = false;
    hidePendingDisplay();
    editorScene.invalidate();
    if (!displayReady)
        return;
    const uint32_t started = micros();
    const auto &frame = graph.render();
    const uint32_t sampled = micros();
    canvas.fillScreen(background);
    const auto colors = shell.colors();
    dentaku::ui::paintGraph(canvas, frame, graphTop, background, colors.panel, colors.muted,
                            colors.accent, colors.warning, colors.muted);
    canvas.clip(0, graphTop, board::width, graphHeight);
    for (std::size_t i = 0; i < selectedGraphRegions.regions.size(); ++i) {
        for (const auto &strip : selectedGraphRegions.regions[i].strips) {
            for (int px = 0; px < board::width; px += 3) {
                double x = graph.viewport().worldX(px);
                if (x < strip.left || x > strip.right)
                    continue;
                auto lo = graph.program(strip.lowerCurve).first.evaluate(x),
                     hi = graph.program(strip.upperCurve).first.evaluate(x);
                if (!lo || !hi)
                    continue;
                auto line = dentaku::graph::clipWorldSegment(graph.viewport(), x, *lo, x, *hi);
                if (line)
                    canvas.drawLine(px, graphTop + int(std::lround(line->y1)), px,
                                    graphTop + int(std::lround(line->y2)),
                                    i % 2 ? colors.warning : colors.accent);
            }
        }
    }
    canvas.resetClip();
    if (!shell.graphAreaMode)
        paintGraphOverlay();
    header("GRAPH: RAD | F(x): edit  OPT: analysis");
    footer();
    std::memcpy(graphBackground, canvas.pixels(), board::width * board::height * 2);
    oldTraceX = -1;
    canvas.flush(lcd);
    renderTrace();
    if (performanceLogs)
        console.printf("GRAPH sample_us=%u draw_lcd_us=%u passes=%u\n", unsigned(sampled - started),
                       unsigned(micros() - sampled), unsigned(graph.samplePasses()));
}
void renderGraphTools() {
    if (paintShutdownConfirmation())
        return;
    if (!displayReady)
        return;
    hidePendingDisplay();
    editorScene.invalidate();
    graphTools.paint(canvas, shell, graph.programs());
    header("");
    footer();
    canvas.flush(lcd);
}
void openGraphTools() {
    if (advancedActive) {
        selectGraphDimension(shell.graphSurface);
        if (graphCompilePending || graphEditing)
            return;
    }
    if (shell.graphSurface && surfaceGraph) {
        surfaceTrace = surfaceGraph->pick(traceCurve, board::width / 2, graphHeight / 2);
        renderSurfaceGraph();
        return;
    }
    graphEditing = false;
    graphRedrawPending = false;
    graphMode = true;
    shell.navigate(dentaku::ui::Screen::Graph);
    auto point = traceParameter && traceCurve < graph.size()
                     ? graph.program(traceCurve).point(*traceParameter, graph.viewport())
                     : graph.trace(traceCurve, tracePixel);
    graphTools.begin(graph, traceCurve, point ? point->parameter : 0);
    status = "A/B choose curves; bounds and at are editable";
    renderGraphTools();
}
void startGraphAnalysis() {
    if (graphTools.busy)
        return;
    auto job = std::make_unique<GraphAnalysisJob>();
    job->request = graphTools.request();
    job->programs = graph.programs();
    job->view = graph.viewport();
    job->generation = graphGeneration;
    auto *pointer = job.get();
    if (!submitWorkerJob(graphRequests, pointer))
        throw std::runtime_error("Graph worker unavailable");
    job.release();
    graphTools.busy = true;
    status = "Analyzing... navigation available";
    renderGraphTools();
}
void receiveGraphAnalysis() {
    GraphAnalysisJob *pointer = nullptr;
    if (!graphResults || xQueueReceive(graphResults, &pointer, 0) != pdTRUE)
        return;
    std::unique_ptr<GraphAnalysisJob> job(pointer);
    graphTools.busy = false;
    if (job->generation != graphGeneration)
        return;
    if (job->regionPick) {
        if (shell.graphAreaMode && !shell.graphSurface) {
            graphAreaMessage.clear();
            if (!job->region)
                graphAreaMessage = "No bounded region / limit reached";
            else if (selectedGraphRegions.toggle(std::move(*job->region)) ==
                     dentaku::ui::GraphRegionSelection::Result::Full)
                graphAreaMessage = "Select up to 8 regions";
            console.printf("GRAPH_REGION count=%u area=%.12g us=%u\n",
                           unsigned(selectedGraphRegions.regions.size()),
                           selectedGraphRegions.total(), unsigned(job->elapsed));
            if (graphMode && !graphEditing && !graphTools.open &&
                shell.screen == dentaku::ui::Screen::Graph)
                renderGraph();
        }
        return;
    }
    graphTools.first = job->request.first;
    graphTools.second = job->request.second;
    graphTools.finish(job->request.kind, std::move(job->output));
    graphOverlay = job->request;
    if (graphTools.open && shell.screen == dentaku::ui::Screen::Graph)
        status =
            graphTools.result.ok ? "Analysis ready; BACK shows graph" : graphTools.result.message;
    console.printf("GRAPH_ANALYSIS kind=%u ok=%u us=%u evaluations=%u message=%s\n",
                   unsigned(job->request.kind), graphTools.result.ok, unsigned(job->elapsed),
                   unsigned(graphTools.result.evaluations), graphTools.result.message.c_str());
    if (graphTools.result.value)
        console.printf("GRAPH_VALUE %.12g ERROR %.3g\n", *graphTools.result.value,
                       graphTools.result.error);
    console.printf("GRAPH_POINTS count=%u\n", unsigned(graphTools.result.points.size()));
    for (std::size_t i = 0; i < std::min<std::size_t>(8, graphTools.result.points.size()); ++i) {
        const auto &point = graphTools.result.points[i];
        console.printf("GRAPH_POINT x=%.12g y=%.12g\n", point.x, point.y);
    }
    console.printf("GRAPH_TABLE rows=%u curves=%u preview_rows=8\n",
                   unsigned(graphTools.result.table.size()), unsigned(graph.size()));
    for (std::size_t i = 0; i < std::min<std::size_t>(8, graphTools.result.table.size()); ++i) {
        const auto &row = graphTools.result.table[i];
        console.printf("TABLE u=%.10g", row.parameter);
        for (const auto &point : row.points) {
            if (point)
                console.printf(" (%.10g,%.10g)", point->x, point->y);
            else
                console.print(" undef");
        }
        console.println();
    }
    if (shell.screen == dentaku::ui::Screen::Graph && !graphEditing && !calibrating &&
        !calibrationTesting) {
        if (graphTools.open)
            renderGraphTools();
        else if (graphMode)
            renderGraph();
    }
}
void handleGraphToolAction(dentaku::ui::GraphToolAction action) {
    if (action == dentaku::ui::GraphToolAction::Run)
        startGraphAnalysis();
    else if (action == dentaku::ui::GraphToolAction::Close ||
             action == dentaku::ui::GraphToolAction::Trace) {
        if (action == dentaku::ui::GraphToolAction::Trace) {
            if (graphTools.first >= graph.size())
                throw std::runtime_error("Select a plotted curve");
            double at = dentaku::ui::graphConstant(graphTools.fields[2]);
            const auto &p = graph.program(graphTools.first);
            if (p.mode != dentaku::graph::CurveMode::Cartesian && (at < p.lower || at > p.upper))
                throw std::runtime_error("Trace parameter outside the curve range");
            traceCurve = graphTools.first;
            traceParameter = at;
            if (p.mode == dentaku::graph::CurveMode::Cartesian ||
                p.mode == dentaku::graph::CurveMode::Sequence) {
                if (at < graph.viewport().xmin || at > graph.viewport().xmax)
                    graph.pan(at - (graph.viewport().xmin + graph.viewport().xmax) / 2, 0);
                tracePixel = int(std::lround(graph.viewport().pixelX(at)));
            } else
                tracePixel =
                    int(std::lround((at - p.lower) / (p.upper - p.lower) * (board::width - 1)));
        }
        graphTools.open = false;
        renderGraph();
    } else if (action == dentaku::ui::GraphToolAction::Changed)
        renderGraphTools();
}
void redraw() {
    if (animationUse != AnimationUse::None) {
        if (batterySafety.dialog() == dentaku::battery::BatterySafety::Dialog::None &&
            !lowBattery.warningActive() && !lowBattery.chargeOnly() && !shutdownConfirmation.active)
            return;
        if (animationDecoding) {
            animationAbortRequested = true;
            return;
        }
        stopScreenAnimation(false);
    }
    if (paintShutdownConfirmation())
        return;
    if (advancedActive && workspaceView.variables) {
        hidePendingDisplay();
        editorScene.invalidate();
        workspaceView.paint(canvas, shell, workspace);
        canvas.flush(lcd);
        return;
    }
    if (calibrationTesting) {
        calibrationTestScreen();
        return;
    }
    updateTheme();
    if (shell.status != status)
        shell.statusError = false;
    shell.status = status;
    shell.sdReady = cardReady;
    if (shell.screen == dentaku::ui::Screen::Licenses) {
        hidePendingDisplay();
        editorScene.invalidate();
        licenseViewer.paint(canvas, shell);
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::DeviceInfo) {
        hidePendingDisplay();
        editorScene.invalidate();
        deviceInfoView.paint(canvas, shell);
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::Debug) {
        hidePendingDisplay();
        editorScene.invalidate();
        refreshBatteryDebugView();
        canvas.fillScreen(background);
        shell.chrome(canvas, false);
        batteryDebugView.page(canvas, shell.geometry, shell.colors());
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::Clock) {
        hidePendingDisplay();
        editorScene.invalidate();
        canvas.fillScreen(background);
        shell.chrome(canvas, false);
        clockView.page(canvas, shell.geometry, shell.colors());
        if (status == "RTC date and time saved")
            canvas.label(12, shell.geometry.top + 22, "SAVED", shell.colors().positive);
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::Storage) {
        hidePendingDisplay();
        editorScene.invalidate();
        storageView.paint(
            canvas, shell, cardReady, usbStorage.session.active, flashStorage.needsInitialization(),
            internalStorageSelected ? (usbStorage.ready() ? flashStorage.capacityBytes()
                                                          : flashStorage.localCapacityBytes())
            : cardReady             ? SD_MMC.cardSize()
                                    : 0,
            status);
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::Keymap) {
        hidePendingDisplay();
        editorScene.invalidate();
        keymapViewer.paint(canvas, shell, keyModes);
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::Units) {
        hidePendingDisplay();
        editorScene.invalidate();
        unitsApp.paint(canvas, shell, renderer, resultRenderer,
                       !shell.cursorBlink || cursorVisible);
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::SdApps) {
        hidePendingDisplay();
        editorScene.invalidate();
        sdApps.paint(canvas, shell, renderer, resultRenderer, !shell.cursorBlink || cursorVisible);
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::Memory) {
        hidePendingDisplay();
        editorScene.invalidate();
        namedMemoryView.paint(canvas, shell);
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::Science) {
        hidePendingDisplay();
        editorScene.invalidate();
        scienceLibrary.paint(canvas, shell);
        canvas.flush(lcd);
    } else if (shell.screen == dentaku::ui::Screen::Home ||
               shell.screen == dentaku::ui::Screen::History ||
               shell.screen == dentaku::ui::Screen::Settings) {
        hidePendingDisplay();
        editorScene.invalidate();
        shell.page(canvas);
        canvas.flush(lcd);
    } else if (graphTools.open)
        renderGraphTools();
    else if (graphEditing)
        renderGraphEditor();
    else if (graphMode)
        renderGraph();
    else
        renderEditor();
}
void showScreen(dentaku::ui::Screen next, std::size_t initialSelection) {
    if (next == dentaku::ui::Screen::Memory && shell.screen != next) {
        namedMemoryView.open(namedMemory);
        namedMemoryView.error = namedMemoryLoadError;
    }
    if (next == dentaku::ui::Screen::Storage && shell.screen != next) {
        storageReturnScreen = shell.screen == dentaku::ui::Screen::Settings
                                  ? shell.screen
                                  : dentaku::ui::Screen::Home;
        storageView.resetFocus();
    }
    editorDrag.end();
    resultDrag.end();
    unitsApp.cancelTouch();
    sdApps.cancelTouch();
    graphTools.open = false;
    graphEditing = false;
    if (next != dentaku::ui::Screen::SdApps && sdAppMemory && !shell.busy)
        sdAppMemoryMode(false);
    if (next != dentaku::ui::Screen::SdApps)
        std::string().swap(sdAppUpload);
    switchWorkspace(next);
    if (next == dentaku::ui::Screen::SdApps)
        sdAppMemoryMode(true);
    shell.navigate(next);
    shell.selection = initialSelection;
    if (next == dentaku::ui::Screen::Science)
        scienceLibrary.index(readScienceFile);
    if (next == dentaku::ui::Screen::SdApps && !sdApps.opened)
        reloadSdApps();
    graphMode = next == dentaku::ui::Screen::Graph;
    status = next == dentaku::ui::Screen::Advanced && !workspaceStorageError.empty()
                 ? workspaceStorageError
             : next == dentaku::ui::Screen::History  ? "UP/DOWN select  EXE recall"
             : next == dentaku::ui::Screen::Settings ? "UP/DOWN select  EXE change"
             : next == dentaku::ui::Screen::Memory && !namedMemoryLoadError.empty()
                 ? namedMemoryLoadError
                 : "Ready";
    const bool graphMemoryDirty =
        shell.graphSurface ? namedMemorySurfaceDirty : namedMemoryPlanarDirty;
    const bool graphPiDirty =
        (shell.graphSurface ? surfacePiNumeric : graphPiNumeric) != shell.piNumeric;
    if (next == dentaku::ui::Screen::Graph && (graphMemoryDirty || graphPiDirty) &&
        !graphCompilePending) {
        const auto &definitions = shell.graphSurface ? surfaceDefinitions : planarDefinitions;
        setGraphDefinitions(definitions, false, graphMemoryDirty);
        return;
    }
    redraw();
}
void openClockSettings() {
    keyModes.reset();
    shell.keyMode = 0; // Calendar fields use the numeric legends.
    shell.alphaModifiers = 0;
    std::int64_t utc = 0;
    bool valid = readRtcTime(utc);
    BoardRtc::DateTime local{};
    valid = valid && BoardRtc::fromEpoch(utc + std::int64_t(rtcOffsetMinutes) * 60, local);
    clockView.open({local.year, local.month, local.day, local.hour, local.minute, local.second},
                   rtcOffsetMinutes, valid, rtcPresent);
    showScreen(dentaku::ui::Screen::Clock);
}
void handleClockAction(dentaku::ui::ClockView::Action action) {
    if (action == dentaku::ui::ClockView::Action::Back) {
        showScreen(dentaku::ui::Screen::Settings,
                   dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Clock));
        return;
    }
    if (action == dentaku::ui::ClockView::Action::Save) {
        std::int64_t utc = 0;
        int offset = 0;
        std::string error;
        if (!clockView.prepareSave(utc, offset, error))
            throw std::runtime_error(error);
        if (millis() < 3000)
            throw std::runtime_error("RTC oscillator starting; try again shortly");
        if (!rtcBusStarted || (!rtcPresent && !(rtcPresent = rtc.begin())))
            throw std::runtime_error("RTC unavailable; check connection");
        if (!rtc.setUtc(utc)) {
            rtcTimeValid = false;
            throw std::runtime_error("RTC write/readback failed; time not confirmed");
        }
        rtcOffsetMinutes = offset;
        rtcTimeValid = true;
        if (settings.putShort("rtcOffset", std::int16_t(offset)) != sizeof(std::int16_t))
            throw std::runtime_error("RTC updated; timezone preference save failed");
        openClockSettings();
        status = "RTC date and time saved";
        redraw();
        console.printf("RTC_SAVED epoch=%lld offset_min=%d\n", static_cast<long long>(utc), offset);
        return;
    }
    redraw();
}
dentaku::battery::debug::Sample batteryDebugSample(bool readHardware) {
    dentaku::battery::debug::Sample s;
    s.uptimeMs = millis();
    s.sampleAgeMs = batteryHasSample ? s.uptimeMs - lastBatterySuccess : UINT32_MAX;
    s.gaugeValid = batteryHasSample && batteryAvailable;
    s.chargerValid = chargerStatusValid;
    s.voltageMv = batterySample.voltageMillivolts;
    s.currentMa = batterySample.averageCurrentMilliamps;
    s.powerMw = batterySample.averagePowerMilliwatts;
    s.temperatureDeciKelvin = batterySample.temperatureDeciKelvin;
    s.soc = batterySample.stateOfChargePercent;
    s.remainingMah = batterySample.remainingCapacityMah;
    s.fullMah = batterySample.fullChargeCapacityMah;
    s.gaugeFlags = batterySample.flags;
    s.present = batterySample.present;
    s.socReady = batterySample.socReady;
    s.stat0 = chargerStatus.charger;
    s.stat1 = chargerStatus.button;
    s.faults = chargerStatus.faults;
    s.profileVerified = batteryProfileVerified;
    s.flowVerified = batteryFlowConfirmed;
    s.chargingEnabled = charger.chargingEnabled();
    s.chargeRequested = batteryRestoreChargingAllowed;
    s.fullHold = chargeCompletion.held();
    s.inputLimitMa = charger.inputLimitMa();
    s.chargeSetpointMa = charger.chargeSetpointMa();
    s.safetyReasons = batterySafety.reasons();
    s.busyReads = batteryBusyReads;
    s.failedReads = batteryFailedReads;
    s.offsetMinutes = rtcOffsetMinutes;
    if (readHardware) {
        std::int64_t utc = 0;
        if (readRtcTime(utc))
            s.utcSeconds = utc;
        dentaku::power::Configuration actual;
        // Configuration registers are not read-to-clear. Never consume WAKE
        // or fault flags here: the existing power monitor owns those reads.
        if (charger.readConfiguration(actual)) {
            s.configValid = true;
            s.actualCurrentMa = actual.chargeCurrentMa;
            s.actualVoltageMv = actual.chargeVoltageMv;
            s.chargingDisabled = actual.chargingDisabled;
            s.inputLimitMa = actual.inputLimitMa;
        }
    }
    return s;
}
bool batteryChargingApprovalHealthy() {
    auto sample = batteryDebugSample(false);
    // A saved lock needs physical consent; it is not itself a current sensor
    // fault. All raw fault, freshness, voltage and temperature gates still apply.
    sample.safetyReasons = batterySafety.currentReasons();
    return !batterySafetyShutdownWaiting && charger.ready() &&
           dentaku::battery::debug::mayEnableCharging(sample);
}
void refreshBatteryDebugView() {
    const auto s = batteryDebugSample(false);
    auto &lines = batteryDebugView.statusLines;
    lines.clear();
    char text[96];
    const auto add = [&](const char *label, unsigned value) {
        snprintf(text, sizeof(text), "%s: %u", label, value);
        lines.emplace_back(text);
    };
    lines.emplace_back(board::prototype ? "Battery IC unavailable on prototype"
                                        : "BQ27427 + BQ25186");
    snprintf(text, sizeof(text), "Gauge %s / age %lu ms", s.gaugeValid ? "OK" : "N/A",
             static_cast<unsigned long>(s.sampleAgeMs));
    lines.emplace_back(text);
    snprintf(text, sizeof(text), "Cell: %u mV / %d mA", s.voltageMv, int(s.currentMa));
    lines.emplace_back(text);
    snprintf(text, sizeof(text), "Power: %d mW / temp %.1f C", int(s.powerMw),
             double(s.temperatureDeciKelvin) / 10. - 273.15);
    lines.emplace_back(text);
    snprintf(text, sizeof(text), "SOC raw: %u%% / %s", s.soc, s.socReady ? "READY" : "NOT READY");
    lines.emplace_back(text);
    snprintf(text, sizeof(text), "Capacity: %u / %u mAh", s.remainingMah, s.fullMah);
    lines.emplace_back(text);
    snprintf(text, sizeof(text), "Gauge flags: 0x%04X", s.gaugeFlags);
    lines.emplace_back(text);
    snprintf(text, sizeof(text), "BQ STAT: %02X %02X / faults %02X", s.stat0, s.stat1, s.faults);
    lines.emplace_back(text);
    snprintf(text, sizeof(text), "Profile %s / flow %s", s.profileVerified ? "OK" : "N/A",
             s.flowVerified ? "OK" : "N/A");
    lines.emplace_back(text);
    snprintf(text, sizeof(text), "Request %s / charge %s / full %u",
             s.chargeRequested ? "ON" : "OFF", s.chargingEnabled ? "ON" : "OFF",
             unsigned(s.fullHold));
    lines.emplace_back(text);
    snprintf(text, sizeof(text), "Setpoint %u mA / input %u mA", s.chargeSetpointMa,
             s.inputLimitMa);
    lines.emplace_back(text);
    if (batteryDebugHasSample) {
        snprintf(text, sizeof(text), "IC readback: %s %u mA / %u mV",
                 batteryDebugLatest.configValid ? "OK" : "N/A", batteryDebugLatest.actualCurrentMa,
                 batteryDebugLatest.actualVoltageMv);
        lines.emplace_back(text);
        lines.emplace_back(batteryDebugLatest.configValid
                               ? (batteryDebugLatest.chargingDisabled ? "IC charge disabled"
                                                                      : "IC charge permitted")
                               : "IC configuration unavailable");
    }
    add("Safety lock", s.safetyReasons);
    add("Latest observation", batterySafety.currentReasons());
    if (s.safetyReasons)
        lines.emplace_back("Charge locked: physical approval required");
    add("I2C busy", s.busyReads);
    add("I2C failed reads", s.failedReads);
    add("Gauge misses (3 = error)", gaugeHealth.misses());
    auto &logs = batteryDebugView.logLines;
    logs.clear();
    snprintf(text, sizeof(text), "%u samples / overwritten %llu", unsigned(batteryDebugLog.size()),
             static_cast<unsigned long long>(batteryDebugLog.overwritten()));
    logs.emplace_back(text);
    logs.emplace_back("1s / 120 samples / RAM only");
    const auto *latest = batteryDebugLog.newest(0);
    if (latest) {
        snprintf(text, sizeof(text), "Last: %u mV / %d mA", latest->voltageMv,
                 int(latest->currentMa));
        logs.emplace_back(text);
        snprintf(text, sizeof(text), "Readback: %s %u mA %u mV", latest->configValid ? "OK" : "N/A",
                 latest->actualCurrentMa, latest->actualVoltageMv);
        logs.emplace_back(text);
        snprintf(text, sizeof(text), "RTC: %lld / offset %+d",
                 static_cast<long long>(latest->utcSeconds), int(latest->offsetMinutes));
        logs.emplace_back(text);
    }
    batteryDebugView.logging = batteryDebugLog.enabled();
}
void openBatteryDebug() {
    keyModes.reset();
    shell.keyMode = 0;
    shell.alphaModifiers = 0;
    batteryDebugView = {};
    batteryDebugView.currentMa = charger.chargeSetpointMa();
    batteryDebugView.chargingRequested = batteryRestoreChargingAllowed;
    batteryDebugView.message = "Changes need APPLY then EXE";
    showScreen(dentaku::ui::Screen::Debug);
}
void exportBatteryDebugLog() {
    if (!batteryDebugLog.size())
        throw std::runtime_error("No battery log samples");
    if (!cardReady || usbStorage.session.active)
        throw std::runtime_error("Local storage required; eject USB drive");
    if (shell.busy || graphCompilePending || graphTools.busy || sdAppRunning)
        throw std::runtime_error("Finish calculation before export");
    const auto time = captureStorageTime();
    const auto path = dentaku::battery::debug::exportCsv(
        storageFiles(), batteryDebugLog, time, [&](const std::string &name) {
            if (!stampStorageFile(name, time))
                throw std::runtime_error("Battery log timestamp write/readback failed");
        });
    batteryDebugView.message = time.valid() ? "Saved " + time.local : "Saved undated; set Clock";
    console.printf("SAVED path=%s rtc=%u offset_min=%d\n", path.c_str(), unsigned(time.valid()),
                   int(time.offsetMinutes));
}
void applyBatteryDebugSettings() {
    batteryDebugApplyStarted = false;
    if (board::prototype || !charger.ready() || !charger.chargingProfile())
        throw std::runtime_error("Battery controller unavailable");
    if (shell.busy || graphCompilePending || graphTools.busy || sdAppRunning ||
        batteryChargeProbeActive)
        throw std::runtime_error("Finish calculation/probe before APPLY");
    const auto ma = batteryDebugView.currentMa;
    const bool allow = batteryDebugView.chargingRequested;
    if (!dentaku::battery::debug::validChargeCurrent(ma))
        throw std::runtime_error("Current must be 50..300 mA / 50 mA");
    serviceBattery(true);
    if (powerOffRequested || batterySafetyShutdownWaiting)
        throw std::runtime_error("Power shutdown pending");
    if (allow && batterySafety.locked()) {
        batterySafety.requestApproval();
        redraw();
        return; // Existing physical safety approval remains mandatory.
    }
    if (allow && !dentaku::battery::debug::mayEnableCharging(batteryDebugSample(false)))
        throw std::runtime_error("Battery health/profile/flow not verified");
    // Persist the stop BEFORE any change. A failure/reboot must not restore
    // a previous charging request with a partly applied setpoint.
    batteryDebugApplyStarted = true;
    if (settings.putBool("batDbgPend", true) != 1 || !settings.getBool("batDbgPend", false))
        throw std::runtime_error("Charge transaction save failed");
    if (!charger.setChargingAllowed(false))
        throw std::runtime_error("Charge stop failed");
    batteryRestoreChargingAllowed = false;
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    prototypeUsbOnly = true;
#endif
    if (settings.putBool("batChargeOn", false) != 1)
        throw std::runtime_error("Charge stop save failed");
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    if (settings.putBool("devUsbOnly", true) != 1)
        throw std::runtime_error("Charge stop save failed");
#endif
    if (!charger.setChargeCurrent(ma))
        throw std::runtime_error("Current write/readback failed; stopped");
    dentaku::power::Configuration actual;
    if (!charger.readConfiguration(actual) || actual.chargeCurrentMa != ma ||
        actual.chargeVoltageMv != 4190 || !actual.chargingDisabled || actual.inputLimitMa > 500)
        throw std::runtime_error("IC readback mismatch; stopped");
    if (settings.putUShort("batDebugMa", ma) != sizeof(std::uint16_t))
        throw std::runtime_error("Current save failed; stopped");
    if (settings.putBool("batChargeOn", allow) != 1)
        throw std::runtime_error("Charge request save failed; stopped");
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    if (settings.putBool("devUsbOnly", !allow) != 1) {
        settings.putBool("batChargeOn", false);
        throw std::runtime_error("Charge request save failed; stopped");
    }
    prototypeUsbOnly = !allow;
#endif
    if (!charger.setChargingAllowed(allow && !chargeCompletion.held())) {
        settings.putBool("batChargeOn", false);
        throw std::runtime_error("Charge enable failed; stopped");
    }
    batteryRestoreChargingAllowed = allow;
    if (settings.putBool("batDbgPend", false) != 1 || settings.getBool("batDbgPend", true))
        throw std::runtime_error("Charge transaction commit failed");
    batteryDebugApplyStarted = false;
    batteryDebugView.message = "Applied / readback verified";
}
void handleBatteryDebugAction(dentaku::ui::BatteryDebugView::Action action) {
    using A = dentaku::ui::BatteryDebugView::Action;
    try {
        switch (action) {
        case A::Back:
            showScreen(dentaku::ui::Screen::Settings,
                       dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Debug));
            return;
        case A::PreviewIdle:
            if (previewIdleGif())
                return;
            batteryDebugView.message = "Idle GIF unavailable: check battery or busy state";
            break;
        case A::ToggleLogging:
            batteryDebugLog.setEnabled(batteryDebugView.logging);
            batteryDebugView.message = "Logging uses bounded RAM";
            break;
        case A::ExportLog:
            exportBatteryDebugLog();
            break;
        case A::ClearLog:
            batteryDebugLog.clear();
            batteryDebugView.message = "RAM log cleared";
            break;
        case A::CurrentDown:
            batteryDebugView.currentMa = std::max(50u, batteryDebugView.currentMa - 50u);
            batteryDebugView.message = "Pending: APPLY then EXE";
            break;
        case A::CurrentUp:
            batteryDebugView.currentMa = std::min(300u, batteryDebugView.currentMa + 50u);
            batteryDebugView.message = "Pending: APPLY then EXE";
            break;
        case A::ToggleCharging:
            batteryDebugView.message = "Pending: APPLY then EXE";
            break;
        case A::ConfirmApply:
            applyBatteryDebugSettings();
            break;
        default:
            break;
        }
    } catch (const std::exception &e) {
        if (action == A::ConfirmApply && batteryDebugApplyStarted) {
            // Keep a separate consent lock as well as the transaction marker;
            // a failed rollback must never revive a stale saved ON request.
            batterySafety.observe(dentaku::battery::ConfigurationIncomplete);
            persistBatterySafetyLock();
            if (batterySafety.shutdownPending())
                enterBatterySafetyShutdown();
            batteryDebugApplyStarted = false;
        }
        batteryDebugView.message = e.what();
    }
    redraw();
}
void serviceBatteryDebug() {
    const auto now = millis();
    const bool refresh = shell.screen == dentaku::ui::Screen::Debug && displayReady &&
                         !powerSuspended &&
                         (!batteryDebugRefreshStarted || now - lastBatteryDebugRefresh >= 1000u);
    if (batteryDebugLog.due(now) || refresh) {
        batteryDebugLatest = batteryDebugSample(!batterySafetyShutdownWaiting);
        batteryDebugHasSample = true;
        batteryDebugLog.capture(batteryDebugLatest);
    }
    if (refresh) {
        batteryDebugRefreshStarted = true;
        lastBatteryDebugRefresh = now;
        redraw();
    }
}

void selectGraphDimension(bool surface) {
    if (advancedActive)
        showScreen(dentaku::ui::Screen::Home);
    ++graphCompileGeneration;
    shell.graphSurface = surface;
    if ((surface && !surfaceGraph &&
         std::any_of(surfaceDefinitions.begin(), surfaceDefinitions.end(),
                     [](const auto &d) { return !d.first.empty(); })) ||
        (!surface && !graph.size() &&
         std::any_of(planarDefinitions.begin(), planarDefinitions.end(),
                     [](const auto &d) { return !d.first.empty(); }))) {
        showScreen(dentaku::ui::Screen::Graph);
        setGraphDefinitions(surface ? surfaceDefinitions : planarDefinitions);
        return;
    }
    if (surface && !surfaceGraph) {
        shell.navigate(dentaku::ui::Screen::Graph);
        surfaceDefinitions.assign(dentaku::config::graphFunctions, {});
        for (auto &definition : surfaceDefinitions)
            definition.mode = dentaku::graph::CurveMode::Surface;
        openGraphEditor();
    } else if (!surface && !graph.size()) {
        shell.navigate(dentaku::ui::Screen::Graph);
        openGraphEditor();
    } else if ((surface ? surfaceDegrees : graphDegrees) != shell.degrees) {
        showScreen(dentaku::ui::Screen::Graph);
        setGraphDefinitions(surface ? surfaceDefinitions : planarDefinitions);
    } else
        showScreen(dentaku::ui::Screen::Graph);
}
void activateSelection() {
    if (shell.busy && (shell.screen == dentaku::ui::Screen::History ||
                       shell.screen == dentaku::ui::Screen::Settings))
        return;
    if (shell.screen == dentaku::ui::Screen::Home) {
        const auto choice = shell.selection;
        if (choice == 4 || choice == 5)
            selectGraphDimension(choice == 5);
        else
            showScreen(dentaku::ui::CalculatorShell::homeScreens[std::min(
                choice, dentaku::ui::CalculatorShell::homeScreens.size() - 1)]);
    } else if (shell.screen == dentaku::ui::Screen::Science) {
        if (scienceLibrary.document)
            scienceLibrary.back();
        else
            openScience();
        redraw();
    } else if (shell.screen == dentaku::ui::Screen::SdApps) {
        if (!sdApps.opened)
            sdApps.open(readSdAppFile);
        redraw();
    } else if (shell.screen == dentaku::ui::Screen::Storage) {
        handleStorageAction(storageView.activate(shell, usbStorage.session.active,
                                                 flashStorage.needsInitialization()));
    } else if (shell.screen == dentaku::ui::Screen::Settings) {
        if (shell.statusError) {
            shell.statusError = false;
            status = "Ready";
        }
        // Do not take a mounted filesystem away from the PC. The user may
        // eject its drive first, or unplug USB before choosing charger mode.
        if (shell.selection ==
                dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::UsbPower) &&
            !shell.usbAdapterPower && usbStorage.session.active) {
            status = "Eject USB drive before charger mode";
            shell.statusError = true;
            redraw();
            return;
        }
        const unsigned previousIdleSeconds = shell.idleGifSeconds;
        const bool previousDecimal = shell.decimalResults;
        const bool previousAdapter = shell.usbAdapterPower;
        const bool previousPiNumeric = shell.piNumeric;
        const auto action = shell.activateSetting();
        if (action == dentaku::ui::SettingAction::DeviceInfo) {
            showScreen(dentaku::ui::Screen::DeviceInfo);
            return;
        }
        if (action == dentaku::ui::SettingAction::Memory) {
            showScreen(dentaku::ui::Screen::Memory);
            return;
        }
        if (action == dentaku::ui::SettingAction::Clock) {
            openClockSettings();
            return;
        }
        if (action == dentaku::ui::SettingAction::Debug) {
            openBatteryDebug();
            return;
        }
        if (action == dentaku::ui::SettingAction::Licenses) {
            licenseViewer.page = 0;
            showScreen(dentaku::ui::Screen::Licenses);
            return;
        }
        if (action == dentaku::ui::SettingAction::Keymap) {
            keymapViewer = {};
            showScreen(dentaku::ui::Screen::Keymap);
            return;
        }
        if (action == dentaku::ui::SettingAction::Storage) {
            showScreen(dentaku::ui::Screen::Storage);
            return;
        }
        if (action == dentaku::ui::SettingAction::CalibrationTest) {
            calibrationTesting = true;
            touchDiagnostics = true;
            touchWasDown = true; // Require release of the menu tap before test actions.
            calibrationTestScreen();
            return;
        }
        if (previousAdapter != shell.usbAdapterPower) {
            if (settings.putBool("usbAdapter", shell.usbAdapterPower) != 1) {
                shell.usbAdapterPower = previousAdapter;
                throw std::runtime_error("USB power setting save failed");
            }
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
            knownUsbAdapter = shell.usbAdapterPower;
#endif
            status = shell.usbAdapterPower ? "5V charger: SD stays local; PC for USB drive"
                                           : "PC: charge after USB configuration";
        }
        if (previousPiNumeric != shell.piNumeric) {
            if (settings.putBool("piNumeric", shell.piNumeric) != 1 ||
                settings.getBool("piNumeric", !shell.piNumeric) != shell.piNumeric) {
                shell.piNumeric = previousPiNumeric;
                throw std::runtime_error("Pi handling setting save/readback failed");
            }
        }
        settings.putBool("light", shell.light);
        settings.putBool("large", shell.largeMath);
        settings.putBool("blink", shell.cursorBlink);
        if (previousIdleSeconds != shell.idleGifSeconds &&
            (settings.putUInt("idleGifSecs", shell.idleGifSeconds) != sizeof(std::uint32_t) ||
             settings.getUInt("idleGifSecs", UINT32_MAX) != shell.idleGifSeconds)) {
            shell.idleGifSeconds = previousIdleSeconds;
            throw std::runtime_error("Idle GIF timeout save/readback failed");
        }
        settings.putUChar("derivative", shell.derivativeNotation);
        settings.putBool("engineering", shell.engineeringImaginary);
        settings.putBool("certified", shell.certifiedNumbers);
        settings.putUChar("digits", shell.certifiedDigits);
        settings.putBool("degrees", shell.degrees);
        settings.putBool("decimal", shell.decimalResults);
        if (shell.backlightAvailable && !backlight.setLevel(shell.brightness)) {
            shell.backlightAvailable = false;
            status = "Backlight PWM unavailable";
        }
        settings.putUChar("brightness", shell.brightness);
        if (previousDecimal != shell.decimalResults)
            refreshResultView();
        renderer.setEngineeringImaginary(shell.engineeringImaginary);
        resultRenderer.setEngineeringImaginary(shell.engineeringImaginary);
        renderer.setDerivativeNotation(
            static_cast<dentaku::ui::DerivativeNotation>(shell.derivativeNotation));
        resultRenderer.setDerivativeNotation(
            static_cast<dentaku::ui::DerivativeNotation>(shell.derivativeNotation));
        editorScene.invalidate();
        redraw();
    } else if (advancedActive && workspaceView.variables) {
        if (!workspace.parameters().empty()) {
            workspaceView.begin(workspace.parameters().at(workspaceView.selection));
            redraw();
        }
    } else if (shell.screen == dentaku::ui::Screen::History && shell.historySize() != 0) {
        const auto entry = shell.historyEntry(shell.selection, true);
        if (entry.input.rfind("sdapp ", 0) == 0) {
            showScreen(dentaku::ui::Screen::SdApps);
            reloadSdApps();
            const auto id = entry.input.substr(6);
            const auto it = std::find_if(sdApps.entries.begin(), sdApps.entries.end(),
                                         [&](const auto &item) { return item.id == id; });
            if (it == sdApps.entries.end())
                throw std::runtime_error("SD app for history is unavailable");
            sdApps.selection = std::size_t(it - sdApps.entries.begin());
            sdApps.open(readSdAppFile);
            sdApps.restore(entry.parameters);
            redraw();
            return;
        }
        if (entry.input.rfind("units: ", 0) == 0) {
            showScreen(dentaku::ui::Screen::Units);
            unitsApp.restore(entry.input.substr(7), entry.result);
            redraw();
            return;
        }
        showScreen(entry.parameters.empty() ? dentaku::ui::Screen::Calculate
                                            : dentaku::ui::Screen::Advanced);
        if (!entry.parameters.empty())
            workspace.restore(entry.parameters);
        editor.key(Key::Clear);
        editor.insert(entry.input);
        auto recalled = editor.expression();
        editor.load(*recalled);
        editorViewport = {};
        resultViewport = {};
        resultBox.reset();
        redraw();
    }
}
void setResult(const AstNode &ast) {
    if (shell.busy)
        throw std::runtime_error("Calculation already running");
    auto job = std::make_unique<CalculationJob>();
    job->submittedAt = micros();
    if (advancedActive) {
        if (astToString(ast).size() > workspaceBudget.limits.maxInputLength)
            throw std::length_error("Workspace input length limit exceeded");
        workspace.discover(ast);
    }
    job->input = cloneAst(ast);
    job->advanced = advancedActive;
    job->recordHistory = !setupDemonstration;
    if (advancedActive)
        job->parameters = std::make_unique<dentaku::workspace::CalculationWorkspace>(workspace);
    auto references = dentaku::ui::resolveHistoryReferences(ast, shell);
    job->resolvedInput = std::move(references.expression);
    dentaku::ui::canonicalizeImaginary(*job->resolvedInput, shell.engineeringImaginary);
    job->certified = shell.certifiedNumbers;
    job->measureMemory = performanceLogs;
    job->certifiedDigits = shell.certifiedDigits;
    job->angleMode = shell.degrees ? AngleMode::Degrees : AngleMode::Radians;
    job->piMode = shell.piNumeric ? PiMode::Numeric : PiMode::Symbolic;
    job->referenceConditions = std::move(references.conditions);
    auto *request = job.get();
    if (!submitWorkerJob(calculationRequests, request))
        throw std::runtime_error("Calculation worker unavailable");
    job.release();
    shell.busy = true;
    workspaceDirty = false;
    workspaceView.editing = false;
    status = "Calculating...  navigation available";
    footer();
    canvas.flush(lcd, 0, board::height - 22, board::width, 22);
}
void startSdApp(std::string code) {
    if (shell.busy || graphCompilePending || graphTools.busy)
        throw std::runtime_error("Calculation already running");
    if (shell.certifiedNumbers)
        throw std::runtime_error("SD apps use double; select NORMAL numeric mode");
    auto job = std::make_unique<CalculationJob>();
    sdApps.saveInput();
    job->sdProgram = std::move(code);
    job->sdProgramId = sdApps.id;
    job->sdInputSnapshot = sdApps.snapshot();
    job->sdInputs = sdApps.values;
    if (!namedMemory.entries().empty())
        for (auto &input : job->sdInputs) {
            if (input.empty())
                continue;
            dentaku::ui::MathEditor value;
            value.configure(2048, true);
            value.setNamedMemoryNames(namedMemoryNames);
            value.insert(input);
            auto parsed = value.expression();
            auto expanded = namedMemory.resolve(*parsed);
            input = astToString(*expanded);
        }
    job->sdGeneration = sdApps.generation;
    std::size_t inputBytes = 0;
    for (const auto &input : job->sdInputs)
        inputBytes += input.size();
    if (inputBytes > 8192)
        throw std::length_error("SD app inputs exceed 8 KiB");
    for (const auto &input : sdApps.inputs)
        job->sdInputNames.push_back(input.name);
    job->submittedAt = micros();
    sdAppCancelled.store(false, std::memory_order_relaxed);
    auto *pointer = job.get();
    if (!submitWorkerJob(calculationRequests, pointer))
        throw std::runtime_error("SD app worker unavailable");
    job.release();
    shell.busy = true;
    sdAppRunning = true;
    sdApps.answer.reset();
    sdApps.error.clear();
    sdApps.resultPage = true;
    status = "Running SD app; STOP to cancel";
    redraw();
}
void runSdApp() {
    startSdApp(sdApps.program(readSdAppFile));
}
void receiveCalculation() {
    CalculationJob *pointer = nullptr;
    if (!calculationResults || xQueueReceive(calculationResults, &pointer, 0) != pdTRUE)
        return;
    std::unique_ptr<CalculationJob> job(pointer);
    shell.busy = false;
    if (!job->sdProgramId.empty()) {
        sdAppRunning = false;
        if (job->sdError.empty() && job->sdResult) {
            const auto &result = job->sdResultText;
            storeHistory({"sdapp " + job->sdProgramId, result,
                          "Approximate double; radians; not CERT32/48", job->sdInputSnapshot});
            if (sdApps.opened && sdApps.generation == job->sdGeneration)
                sdApps.showResult(*job->sdResult);
            console.printf("SDAPP_RESULT %s\n%s\nSDAPP_TIME_US %lu\n", job->sdProgramId.c_str(),
                           result.c_str(), static_cast<unsigned long>(job->elapsed));
            status = "SD app complete";
        } else {
            sdApps.error = job->sdError.empty() ? "SD app returned no value" : job->sdError;
            status = sdApps.error;
            console.printf("SDAPP_ERROR %s\n", sdApps.error.c_str());
        }
        if (shell.screen != dentaku::ui::Screen::SdApps && sdAppMemory)
            sdAppMemoryMode(false);
        redraw();
        return;
    }
    auto &value = *job->output;
    if (job->batteryEndurance) {
        if (batteryCacheRestorePending) {
            engine.configureResultCache(casCacheEnabled ? dentaku::config::casCacheEntries : 0,
                                        casCacheEnabled ? dentaku::config::casCacheBytes : 0);
            batteryCacheRestorePending = false;
        }
        if (!batteryEndurance.active())
            return;
        if (!value || value.value().resultExpression != job->expectedResult) {
            stopBatteryEndurance("calculation mismatch", true);
            return;
        }
        ++batteryEndurance.calculations;
        return;
    }
    if (!value)
        throw std::runtime_error(value.message());
    lastInput = astToString(*job->input);
    resultViewport.x = 0;
    resultViewport.y = 0;
    const bool hasConstant = job->input->type == NodeType::FunctionCall &&
                             job->input->text == "integrate" && job->input->arguments.size() == 2;
    const bool approximate = dentaku::ui::hasApproximateLiteral(*value.value().resultAst);
    if (!resultBox || lastResult != value.value().resultExpression ||
        lastResultHasConstant != hasConstant || lastResultApproximate != approximate) {
        buildResultView(*value.value().resultAst, hasConstant, approximate);
    }
    lastResult = value.value().resultExpression;
    lastResultHasConstant = hasConstant;
    lastResultApproximate = approximate;
    char text[64];
    snprintf(text, sizeof(text), "CAS %lu us", static_cast<unsigned long>(job->elapsed));
    status = job->certified ? std::to_string(job->certifiedDigits) + " significant digits certified"
                            : text;
    lastConditions.clear();
    for (const auto &condition : job->referenceConditions)
        if (std::find(value.value().conditions.begin(), value.value().conditions.end(),
                      condition) == value.value().conditions.end())
            value.value().conditions.push_back(condition);
    for (const auto &condition : value.value().conditions) {
        if (!lastConditions.empty())
            lastConditions += "; ";
        lastConditions += condition;
    }
    if (job->recordHistory)
        storeHistory({lastInput, lastResult, lastConditions,
                      job->parameters ? job->parameters->snapshot() : ""});
    awaitingDisplay = performanceLogs && !calibrating && !calibrationTesting &&
                      dentaku::ui::WorkspaceView::calculationScreen(shell.screen);
    pendingDisplayStart = job->submittedAt;
    console.printf("RESULT %s\n%s\nBACKEND %s\nCACHE %s\n", lastResult.c_str(), text,
                   value.value().backend.c_str(), value.value().cacheHit ? "hit" : "miss");
    if (job->memoryValid)
        console.printf(
            "MEMORY internal_before=%u internal_after=%u internal_peak=%u psram_before=%u psram_after=%u psram_peak=%u\n",
            unsigned(job->internalBefore), unsigned(job->internalAfter),
            unsigned(job->internalPeak), unsigned(job->psramBefore), unsigned(job->psramAfter),
            unsigned(job->psramPeak));
    if (!lastConditions.empty()) {
        status = "Conditional result: see serial";
        console.println(lastConditions.c_str());
    }
    if (!calibrating && !calibrationTesting)
        redraw();
    if (performanceLogs && !awaitingDisplay)
        console.printf("DISPLAY shown=0 ready_us=%u frame_us=0 lcd_us=0 pixels=0\n",
                       unsigned(micros() - job->submittedAt));
}
void plotGraphEditor();
void executeEditor() {
    if (advancedActive && workspaceView.editing) {
        workspaceView.accept(workspace);
        workspaceDirty = true;
        redraw();
        return;
    }
    if (advancedActive && workspaceView.variables) {
        activateSelection();
        return;
    }
    if (graphTools.open) {
        handleGraphToolAction(graphTools.activate());
        return;
    }
    if (graphEditing) {
        plotGraphEditor();
        return;
    }
    auto ast = editor.expression();
    // Convert complete raw command input only on EXE; preserve structured partial notation.
    bool plain =
        std::all_of(editor.root().children.begin(), editor.root().children.end(),
                    [](const auto &box) { return box->kind == dentaku::ui::BoxKind::Text; });
    if (plain)
        editor.load(*ast);
    setResult(*ast);
    graphMode = false;
    shell.navigate(advancedActive ? dentaku::ui::Screen::Advanced : dentaku::ui::Screen::Calculate);
    renderEditor();
}
void editKey(Key key) {
    // AC clears a calculator input, never a hidden editor behind a menu.
    // Dedicated field editors have already consumed their own clear command.
    if (key == Key::Clear && !dentaku::ui::WorkspaceView::calculationScreen(shell.screen))
        return;
    if (shell.busy)
        throw std::runtime_error("Calculation running; editing locked");
    editor.key(key);
    graphMode = false;
    shell.navigate(advancedActive ? dentaku::ui::Screen::Advanced : dentaku::ui::Screen::Calculate);
    resultBox.reset();
    status = "Editing";
    renderEditor();
}
void setDemo() {
    graphTools.open = false;
    graphEditing = false;
    editor.key(Key::Clear);
    editorViewport.x = 0;
    editorViewport.y = 0;
    switch (demoIndex++ % 3) {
    case 0:
        editor.key(Key::Fraction);
        editor.insert("1");
        editor.key(Key::Down);
        editor.key(Key::Root);
        editor.insert("2");
        break;
    case 1:
        editor.key(Key::Power);
        editor.insert("x+1");
        editor.key(Key::Up);
        editor.insert("3");
        break;
    default:
        editor.insert("diff(x^3,x)");
        break;
    }
    auto ast = editor.expression();
    editor.load(*ast);
    executeEditor();
}
std::unique_ptr<AstNode> parseExpression(const std::string &text) {
    if (advancedActive)
        return dentaku::workspace::CalculationWorkspace::parse(text, workspaceBudget.limits);
    if (text.empty() || text.size() > demoLimits().maxInputLength)
        throw std::runtime_error("Expression length limit");
    dentaku::ui::MathEditor temporary;
    temporary.setNamedMemoryNames(namedMemoryNames);
    temporary.insert(text);
    return temporary.expression();
}
void setGraphDefinitions(const std::vector<dentaku::graph::CurveDefinition> &definitions, bool save,
                         bool refreshNamedMemory) {
    if (advancedActive)
        showScreen(dentaku::ui::Screen::Home);
    if (graphCompilePending)
        throw std::runtime_error("Graph preparation is running; wait for GRAPH_READY");
    if (definitions.size() > dentaku::config::graphFunctions)
        throw std::length_error("Too many graph functions");
    auto view = graph.viewport();
    view.width = board::width;
    view.height = graphHeight;
    auto job = std::make_unique<GraphCompileJob>();
    job->definitions = definitions;
    job->view = view;
    job->save = save;
    job->refreshNamedMemory = refreshNamedMemory;
    job->refreshNamedMemorySurface = refreshNamedMemory && shell.graphSurface;
    job->angleMode = shell.degrees ? AngleMode::Degrees : AngleMode::Radians;
    job->piMode = shell.piNumeric ? PiMode::Numeric : PiMode::Symbolic;
    for (auto &definition : job->definitions)
        for (auto *text :
             {&definition.first, &definition.second, &definition.lower, &definition.upper}) {
            bool hasHistoryReference = false;
            for (std::size_t i = 0; i + 1 < text->size(); ++i)
                if ((*text)[i] == 'A' && (*text)[i + 1] >= '0' && (*text)[i + 1] <= '9') {
                    hasHistoryReference = true;
                    break;
                }
            if (!hasHistoryReference)
                continue;
            dentaku::ui::MathEditor temporary;
            temporary.setNamedMemoryNames(namedMemoryNames);
            temporary.insert(*text);
            auto ast = temporary.expression();
            auto references = dentaku::ui::resolveHistoryReferences(*ast, shell);
            if (!references.conditions.empty())
                throw std::runtime_error(
                    "Conditional history answer: enter its original expression for graphing");
            *text = astToString(*references.expression);
        }
    job->generation = ++graphCompileGeneration;
    auto *pointer = job.get();
    if (!submitWorkerJob(graphCompileRequests, pointer))
        throw std::runtime_error("Graph worker unavailable");
    job.release();
    graphCompilePending = true;
    status = "Preparing graph...";
    if (!graphEditing) {
        graphTools.open = false;
        graphMode = true;
        shell.navigate(dentaku::ui::Screen::Graph);
        header("");
        footer();
        canvas.flush(lcd);
    } else
        renderGraphEditor();
}
void setGraph(const std::vector<std::string> &expressions) {
    std::vector<dentaku::graph::CurveDefinition> definitions;
    for (const auto &expression : expressions)
        definitions.push_back({dentaku::graph::CurveMode::Cartesian, expression, ""});
    setGraphDefinitions(definitions);
}
void setGraph(const std::string &expressions) {
    std::vector<std::string> functions;
    std::size_t begin = 0;
    do {
        const auto end = expressions.find(';', begin);
        functions.push_back(
            expressions.substr(begin, end == std::string::npos ? end : end - begin));
        if (end == std::string::npos)
            break;
        begin = end + 1;
    } while (true);
    setGraph(functions);
}
void plotGraphEditor() {
    setGraphDefinitions(graphEditor.definitions(), true);
}
void receiveGraphCompilation() {
    GraphCompileJob *pointer = nullptr;
    if (!graphCompileResults || xQueueReceive(graphCompileResults, &pointer, 0) != pdTRUE)
        return;
    std::unique_ptr<GraphCompileJob> job(pointer);
    graphCompilePending = false;
    if (job->generation != graphCompileGeneration)
        return;
    console.printf("GRAPH_READY ok=%u prepare_us=%u message=%s\n",
                   unsigned(job->output.has_value() || job->surface.has_value()),
                   unsigned(job->elapsed), job->error.c_str());
    if (!job->output && !job->surface)
        throw std::runtime_error(job->error);
    if (job->refreshNamedMemory) {
        if (job->refreshNamedMemorySurface)
            namedMemorySurfaceDirty = false;
        else
            namedMemoryPlanarDirty = false;
        namedMemoryGraphDirty = namedMemoryPlanarDirty || namedMemorySurfaceDirty;
    }
    if (job->save && !graphEditing)
        return; // BACK cancels an uncommitted plot.
    // Honor HOME/pan/zoom used while the worker was preparing the new curves.
    auto currentView = graph.viewport();
    currentView.width = board::width;
    currentView.height = graphHeight;
    if (job->surface) {
        if (shell.graphSurface && surfaceGraph) {
            const auto v = surfaceGraph->view();
            job->surface->domain(v.xmin, v.xmax, v.ymin, v.ymax);
            job->surface->rotate(v.yaw - .65, v.pitch - .55);
            job->surface->zoom(1 / v.zoom);
            job->surface->shift(v.shiftX, v.shiftY);
        }
        surfaceDegrees = job->angleMode == AngleMode::Degrees;
        surfacePiNumeric = job->piMode == PiMode::Numeric;
        surfaceGraph = std::move(job->surface);
        if (suspendedSurfaceView) {
            const auto v = *suspendedSurfaceView;
            surfaceGraph->domain(v.xmin, v.xmax, v.ymin, v.ymax);
            surfaceGraph->rotate(v.yaw - surfaceGraph->view().yaw,
                                 v.pitch - surfaceGraph->view().pitch);
            surfaceGraph->zoom(1 / v.zoom);
            surfaceGraph->shift(v.shiftX, v.shiftY);
            suspendedSurfaceView.reset();
        }
        surfaceTrace.reset();
        shell.graphSurface = true;
    } else {
        shell.graphSurface = false;
        surfaceTrace.reset();
        job->output->setViewport(currentView);
        graphDegrees = job->angleMode == AngleMode::Degrees;
        graphPiNumeric = job->piMode == PiMode::Numeric;
        graph = std::move(*job->output);
    }
    graphDefinitions.assign(dentaku::config::graphFunctions, {});
    std::copy(job->definitions.begin(), job->definitions.end(), graphDefinitions.begin());
    if (shell.graphSurface)
        surfaceDefinitions = graphDefinitions;
    else
        planarDefinitions = graphDefinitions;
    ++graphGeneration;
    selectedGraphRegions.clear();
    graphAreaMessage.clear();
    graphOverlay.reset();
    graphTools.open = false;
    graphEditing = false;
    traceCurve = 0;
    traceParameter.reset();
    tracePixel = board::width / 2;
    status = "Arrows pan; HOME resets; OPT analysis";
    if (shell.screen == dentaku::ui::Screen::Graph && !calibrating && !calibrationTesting) {
        graphMode = true;
        renderGraph();
    }
    if (!job->save)
        return;
    for (std::size_t i = 0; i < graphDefinitions.size(); ++i) {
        const auto key = "graph" + std::to_string(i);
        const auto &d = graphDefinitions[i];
        settings.putString(key.c_str(), d.first.c_str());
        settings.putUChar((key + "m").c_str(), unsigned(d.mode));
        settings.putString((key + "y").c_str(), d.second.c_str());
        settings.putString((key + "a").c_str(), d.lower.c_str());
        settings.putString((key + "b").c_str(), d.upper.c_str());
    }
    settings.putBool("graphSaved", true);
}
bool mountCard() {
    if (usbStorage.session.active) {
        console.println("SD is owned by USB; eject drive first");
        return false;
    }
    historyArchive.reset();
    workspaceArchive.reset();
    shell.detachHistoryArchive();
    endStorage();
    cardReady = false;
    if (internalStorageSelected) {
        cardReady = flashStorage.mountLocal();
        console.println(cardReady ? "INTERNAL_FAT ready"
                        : flashStorage.needsInitialization()
                            ? "INTERNAL_FAT blank; initialize from USB drive settings"
                            : "INTERNAL_FAT unavailable; existing data preserved");
        reloadKeymap();
        reloadUnits();
        return cardReady;
    }
    mountedSdProfile = {};
    if (board::sdDetect >= 0 && digitalRead(board::sdDetect) == HIGH) {
        console.println("SD absent (optional)");
        reloadKeymap();
        reloadUnits();
        return false;
    }
    // Dedicated CLK/CMD/D0..D3; the card never shares LCD/touch SPI.
    // External 3.3V supply in the schematic: do not select a P4 internal LDO channel.
    if (!SD_MMC.setPins(board::sdClock, board::sdCommand, board::sdD0, board::sdD1, board::sdD2,
                        board::sdD3)) {
        sdPresence.mountFinished(millis(), false);
        console.println("SDMMC GPIO setup failed");
        reloadKeymap();
        reloadUnits();
        return false;
    }
    // Never auto-format a card containing history or scientific reference data.
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    // Route the SDK's mount diagnostics to the prototype's actual USB console.
    // Restore the previous logger immediately; do not change production logs.
    struct RestoreSdLogger {
        vprintf_like_t previous;
        ~RestoreSdLogger() {
            esp_log_set_vprintf(previous);
        }
    };
    const RestoreSdLogger logger{
        esp_log_set_vprintf([](const char *format, va_list arguments) -> int {
            char buffer[256];
            const int count = vsnprintf(buffer, sizeof(buffer), format, arguments);
            if (count > 0)
                console.write(reinterpret_cast<const uint8_t *>(buffer),
                              std::min(std::size_t(count), sizeof(buffer) - 1));
            return count;
        })};
    console.printf("SD_MOUNT begin detect_gpio=%d detect_level=%d clock_khz=%u\n", board::sdDetect,
                   board::sdDetect >= 0 ? digitalRead(board::sdDetect) : -1,
                   unsigned(board::sdClockKHz));
#endif
    const auto mounted = dentaku::storage::mountSdWithFallback(
        unsigned(board::sdClockKHz),
        [] { return board::sdDetect < 0 || digitalRead(board::sdDetect) == LOW; },
        [](dentaku::storage::SdMountProfile profile) {
            console.printf("SD_MOUNT attempt width=%u clock_khz=%u format=0\n", profile.width,
                           profile.clockKHz);
            const bool opened =
                SD_MMC.begin("/sdcard", profile.width == 1, false, int(profile.clockKHz), 8);
            // Arduino's ESP_ERR_INVALID_STATE branch can report success with
            // a null card. Never publish that as a usable filesystem.
            const bool valid = opened && SD_MMC.cardSize() > 0 && SD_MMC.sectorSize() == 512;
            console.printf("SD_MOUNT result width=%u mounted=%u card_bytes=%llu\n", profile.width,
                           unsigned(valid),
                           static_cast<unsigned long long>(valid ? SD_MMC.cardSize() : 0));
            return valid;
        },
        [] { SD_MMC.end(); });
    cardReady = mounted.mounted;
    if (cardReady) {
        mountedSdProfile = mounted.profile;
        if (!usbStorage.setSdProfile(mounted.profile)) {
            SD_MMC.end();
            cardReady = false;
            mountedSdProfile = {};
            console.println("SD_MOUNT USB profile ownership conflict");
        }
    }
    sdPresence.mountFinished(millis(), cardReady);
    if (cardReady)
        console.printf("SDMMC %u-bit ready clock_khz=%u\n", mountedSdProfile.width,
                       mountedSdProfile.clockKHz);
    else
        console.println("SD absent or mount failed (optional)");
    reloadKeymap();
    reloadUnits();
    return cardReady;
}

void handleStorageAction(dentaku::ui::StorageAction action) {
    if (action == dentaku::ui::StorageAction::None)
        return;
    if (action == dentaku::ui::StorageAction::Back) {
        showScreen(storageReturnScreen,
                   storageReturnScreen == dentaku::ui::Screen::Settings
                       ? dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Storage)
                       : dentaku::ui::CalculatorShell::homeIndex(dentaku::ui::Screen::Storage));
        return;
    }
    if (shell.busy || graphCompilePending || graphTools.busy || sdAppRunning)
        throw std::runtime_error("Wait for calculation before changing storage");
    if (usbStorage.session.active)
        throw std::runtime_error("Eject the USB drive before changing storage");
    if (action == dentaku::ui::StorageAction::Initialize) {
        if (!internalStorageSelected || !flashStorage.needsInitialization())
            throw std::runtime_error("Only a blank internal drive can be initialized");
        if (!flashStorage.initializeBlank())
            throw std::runtime_error("Initialization refused; existing data preserved");
        if (settings.putBool("internalReady", true) != 1)
            throw std::runtime_error("Drive initialized; settings save failed");
        cardReady = true;
        archiveRamHistory();
        reloadKeymap();
        reloadUnits();
        status = "Internal drive initialized";
        console.println("INTERNAL_FAT initialized blank storage partition");
        redraw();
        return;
    }
    const bool next = action == dentaku::ui::StorageAction::SelectInternal;
    if (next == internalStorageSelected) {
        redraw();
        return;
    }
    if (cardReady && !archiveRamHistory())
        throw std::runtime_error("Cannot save history; storage unchanged");
    if (workspaceOnSD) {
        restoreWorkspace();
        if (workspaceOnSD)
            throw std::runtime_error("Cannot restore workspace; storage unchanged");
    }
    historyArchive.reset();
    workspaceArchive.reset();
    shell.detachHistoryArchive();
    endStorage();
    cardReady = false;
    if (!usbStorage.setSource(next))
        throw std::runtime_error("USB storage is still active");
    internalStorageSelected = next;
    shell.internalStorage = next;
    settings.putBool("internalDrive", next);
    scienceLibrary = {};
    sdApps = {};
    mountCard();
    if (cardReady)
        archiveRamHistory();
    status = cardReady                                    ? "Storage ready"
             : next && flashStorage.needsInitialization() ? "Initialize the blank internal drive"
                                                          : "Storage unavailable";
    console.printf("STORAGE_SOURCE internal=%u mounted=%u blank=%u\n", unsigned(next),
                   unsigned(cardReady), unsigned(flashStorage.needsInitialization()));
    redraw();
}

void serviceSdPresence() {
    if (internalStorageSelected || board::sdDetect < 0)
        return;
    const bool idle = !shell.busy && !graphCompilePending && !graphTools.busy && !sdAppRunning &&
                      !shutdownGifPending && !batteryEndurance.active() &&
                      !usbStorage.session.active && !shutdownConfirmation.active &&
                      !powerOffRequested;
    const auto action = sdPresence.poll(millis(), digitalRead(board::sdDetect) == LOW, idle);
    if (action == dentaku::platform::SdPresence::Action::CardRemoved) {
        // Drop readers before a completed calculation can attempt a save.
        cardReady = false;
        historyArchive.reset();
        workspaceArchive.reset();
        shell.detachHistoryArchive();
        if (workspaceOnSD)
            workspaceStorageError = "Reinsert SD to restore workspace";
        sdAppCancelled.store(true, std::memory_order_relaxed);
        scienceLibrary.error = "SD removed; cached page only";
        if (usbStorage.session.active) {
            usbStorage.session.failed = true;
            usbStorage.stopCard();
            shell.usbStorage = false;
        } else {
            // IDF unmount only unregisters FAT/driver; it does not sync/write
            // removed media. All app File handles are scoped and already closed.
            SD_MMC.end();
        }
        status = "SD removed; new history stays in RAM";
        editorScene.invalidate();
        console.println("SD_REMOVED RAM retained; card writes disabled");
        redraw();
    } else if (action == dentaku::platform::SdPresence::Action::MountRequested) {
        if (mountCard()) {
            archiveRamHistory();
            status = "SD ready; RAM history saved";
            if (!shell.history().empty())
                status = "SD ready; some history remains in RAM";
            console.println("SD_INSERTED mounted; catalogs reloaded");
            redraw();
        } else
            console.printf("SD_RETRY attempt=%u/%u; RAM retained\n", sdPresence.attempts(),
                           sdPresence.maxMountAttempts);
    }
}

void serviceUsbStorage() {
    if (batteryEndurance.active() || shutdownGifPending)
        return;
    if (!displayReady || powerSuspended)
        return;
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
    usbStorage.observe(usbLink.present());
#else
    usbStorage.observe();
#endif
    auto &session = usbStorage.session;
    if (session.needsRelease()) {
        if (!usbStorage.stopCard())
            return;
        session.released();
        shell.usbStorage = false;
        mountCard();
        if (cardReady)
            archiveRamHistory();
        status = session.failed ? "USB SD error; reconnect USB" : "SD returned to calculator";
        console.println(cardReady ? "USB_SD LOCAL; FAT remounted and key JSON reloaded"
                                  : "USB_SD LOCAL; storage unavailable; RAM retained");
        redraw();
        return;
    }
    const bool idle = !shell.busy && !graphCompilePending && !graphTools.busy &&
                      !shutdownConfirmation.active && !powerOffRequested;
    const bool exportEnabled = !shell.usbAdapterPower;
    // Flush local-only state before enter() marks the filesystem host-owned.
    if (!session.wantsHost() || session.active || !idle || !cardReady || !exportEnabled)
        return;
#if CONFIG_IDF_TARGET_ESP32P4
    activityClock(true);
#endif
    try {
        if (workspaceOnSD && !advancedActive) {
            restoreWorkspace();
            if (workspaceOnSD)
                throw std::runtime_error("Cannot restore workspace before USB SD handoff");
        }
        if (!archiveRamHistory() || !shell.history().empty())
            throw std::runtime_error("USB SD handoff stopped: history save failed");
        if (!session.enter(idle, cardReady, exportEnabled))
            return;
        workspaceOnSD = false;
        historyArchive.reset();
        workspaceArchive.reset();
        shell.detachHistoryArchive();
        endStorage();
        cardReady = false;
        if (!usbStorage.startCard())
            throw std::runtime_error("USB SD block device failed");
        shell.usbStorage = true;
        status = "USB SD: calculator uses RAM";
        console.println("USB_SD HOST; FAT unmounted; calculator uses RAM");
        redraw();
    } catch (const std::exception &e) {
        session.failed = true;
        console.printf("USB_SD_ERROR %s\n", e.what());
    }
}
void saveCalculation() {
    if (lastResult.empty())
        throw std::runtime_error("No result to save");
    if (usbStorage.session.active)
        throw std::runtime_error("Local storage required; eject USB drive");
    if (!cardReady && !mountCard())
        throw std::runtime_error("SD unavailable");
    const auto time = captureStorageTime();
    std::string record = "Saved: " + (time.valid() ? time.local : std::string("not set"));
    if (time.valid())
        record += " (UTC offset minutes " + std::to_string(time.offsetMinutes) + ")";
    const auto historyTime =
        dentaku::ui::historyTimestamp(lastHistoryTimestampUtc, lastHistoryOffsetMinutes);
    record += "\nTime: " + (historyTime.empty() ? std::string("not set") : historyTime) + "\n";
    record += lastInput + "\n= " + lastResult + "\n";
    if (!lastConditions.empty())
        record += "Conditions: " + lastConditions + "\n";
    record += "\n";
    const auto path = dentaku::storage::exportCalculation(
        storageFiles(), record, time, [&](const std::string &name) {
            if (!stampStorageFile(name, time))
                throw std::runtime_error("Calculation timestamp write/readback failed");
        });
    status = time.valid() ? "Saved " + time.local : "Saved undated; set Clock";
    console.printf("SAVED path=%s rtc=%u offset_min=%d\n", path.c_str(), unsigned(time.valid()),
                   int(time.offsetMinutes));
    redraw();
}

uint16_t touchRead(uint8_t commandByte) {
    spi.transfer(commandByte);
    uint16_t high = spi.transfer(0), low = spi.transfer(0);
    return ((high << 8) | low) >> 3;
}
bool rawTouch(TouchPoint &point) {
    // Poll pressure even if T_IRQ is disconnected/high. IRQ is diagnostic only.
    // ADC conversions change PENIRQ. Do not turn their edges into a new
    // touch burst; a real held contact is sampled/re-latched on completion.
    portENTER_CRITICAL(&touchIrqMux);
    touchAdcActive = true;
    portEXIT_CRITICAL(&touchIrqMux);
    digitalWrite(board::lcdCs, HIGH);
    spi.beginTransaction(SPISettings(board::touchClockHz, MSBFIRST, SPI_MODE0));
    digitalWrite(board::touchCs, LOW);
    touchRead(0xb1);
    touchReading.z1 = touchRead(0xb1);
    touchRead(0xc1);
    touchReading.z2 = touchRead(0xc1);
    touchReading.x = 0;
    touchReading.y = 0;
    // Idle health probes need only pressure. Read full coordinates for contact/diagnostics.
    if (touchReading.hasPressure() || touchDiagnostics) {
        uint16_t x[5], y[5];
        for (int i = 0; i < 5; ++i) {
            touchRead(0xd1);
            x[i] = touchRead(0xd1);
            touchRead(0x91);
            y[i] = touchRead(0x91);
        }
        std::sort(x, x + 5);
        std::sort(y, y + 5);
        touchReading.x = x[2];
        touchReading.y = y[2];
    }
    // Power down ADC only after the batch, restoring PENIRQ detection.
    touchRead(0xd0);
    digitalWrite(board::touchCs, HIGH);
    spi.endTransaction();
    portENTER_CRITICAL(&touchIrqMux);
    touchAdcActive = false;
    if (digitalRead(board::touchIrq) == LOW)
        touchIrqPending = true;
    portEXIT_CRITICAL(&touchIrqMux);
    point = {float(touchReading.x), float(touchReading.y)};
    if (touchDiagnostics && millis() - lastTouchReport >= 250) {
        lastTouchReport = millis();
        console.printf("TOUCH irq=%d x=%d y=%d z1=%d z2=%d pressure=%d down=%d cal=%d\n",
                       digitalRead(board::touchIrq), touchReading.x, touchReading.y,
                       touchReading.z1, touchReading.z2, touchReading.pressure(),
                       touchReading.pressed(), calibration.valid());
    }
    return touchReading.pressed();
}
void calibrationTestScreen() {
    hidePendingDisplay();
    editorScene.invalidate();
    if (!displayReady)
        return;
    canvas.fillScreen(background);
    canvas.fillRect(0, 0, board::width, 24, shell.colors().panel);
    canvas.fillRect(0, 23, board::width, 1, shell.colors().border);
    canvas.label(8, 8, "Calibration", foreground);
    canvas.label(16, 32, "Touch to check cross position", foreground);
    char text[96];
    snprintf(text, sizeof(text), "RAW x=%d y=%d pressure=%d", touchReading.x, touchReading.y,
             touchReading.pressure());
    canvas.label(16, 52, text, foreground);
    if (calibration.valid()) {
        auto point =
            calibration.mapDisplay({float(touchReading.x), float(touchReading.y)}, board::width,
                                   board::height, dentaku::config::touchRotate180);
        snprintf(text, sizeof(text), "LCD x=%.0f y=%.0f", point.x, point.y);
        canvas.label(16, 68, text, foreground);
        if (std::isfinite(point.x) && std::isfinite(point.y) && point.x >= 0 &&
            point.x < board::width && point.y >= 84 &&
            point.y < dentaku::ui::actionBarTop(shell.geometry) - 10) {
            canvas.drawCircle(point.x, point.y, 7, accent);
            canvas.drawLine(point.x - 10, point.y, point.x + 10, point.y, accent);
            canvas.drawLine(point.x, point.y - 10, point.x, point.y + 10, accent);
        }
    } else
        canvas.label(16, 68, "Calibration required", foreground);
    const auto colors = shell.colors();
    dentaku::ui::paintBackControl(canvas, shell.geometry, colors);
    dentaku::ui::paintButton(
        canvas, {board::width - 132, dentaku::ui::actionBarTop(shell.geometry), 126, 22},
        "RECALIBRATE", colors, true, true);
    canvas.flush(lcd);
}
void calibrationScreen();
void startCalibration() {
    if (shell.busy)
        throw std::runtime_error("Wait for CAS before calibrating");
    calibrationTesting = false;
    touchDiagnostics = false;
    calibrating = true;
    calibrationIndex = 0;
    touchArmed = false; // The finger selecting RECALIBRATE is not the first calibration sample.
    calibrationScreen();
}
void calibrationScreen() {
    hidePendingDisplay();
    editorScene.invalidate();
    canvas.fillScreen(background);
    canvas.label(60, 90, "Tap cross, then release", foreground);
    canvas.label(60, 105, "MODE: cancel  Console: cancel", foreground);
    const auto &point = screenCalibration[calibrationIndex];
    canvas.drawCircle(point.x, point.y, 7, accent);
    canvas.drawLine(point.x - 10, point.y, point.x + 10, point.y, accent);
    canvas.drawLine(point.x, point.y - 10, point.x, point.y + 10, accent);
    canvas.flush(lcd);
}
void touchEvent() {
    if (!displayReady)
        return;
    const bool interrupt = takeTouchInterrupt();
    if (!touchSchedule.ready(millis(), interrupt, touchPollMode || touchDiagnostics || calibrating))
        return;
    ++touchReadCount;
    TouchPoint raw;
    bool sampled = rawTouch(raw);
    bool down = touchDebounce.update(sampled);
    touchSchedule.sampled(sampled, down);
    if (down) {
        lastUserActivity = millis();
        activityClock(false, true);
        if (batteryEndurance.active())
            stopBatteryEndurance("user touch", false);
    }
    if (wakeTouchHeld) {
        if (!down)
            wakeTouchHeld = false;
        touchWasDown = down;
        touchArmed = !down;
        return;
    }
    if (down && animationUse == AnimationUse::Idle) {
        wakeTouchHeld = true;
        wakeIdleAnimation();
        touchWasDown = down;
        touchArmed = false;
        return;
    }
    if (lowBattery.chargeOnly() || lowBattery.warningActive()) {
        if (lowBattery.warningActive() && down && !touchWasDown && sampled && calibration.valid()) {
            const auto point = calibration.mapDisplay(raw, board::width, board::height,
                                                      dentaku::config::touchRotate180);
            if (std::isfinite(point.x) && std::isfinite(point.y) &&
                lowBattery.warningConfirmHit(int(point.x), int(point.y), shell)) {
                lowBattery.acknowledgeWarning();
                editorScene.invalidate();
                redraw();
            }
        }
        touchWasDown = down;
        touchArmed = !down;
        graphInputDrag.end();
        editorDrag.end();
        resultDrag.end();
        return;
    }
    if (batterySafety.dialog() != dentaku::battery::BatterySafety::Dialog::None) {
        if (down && !touchWasDown && sampled && calibration.valid()) {
            const auto point = calibration.mapDisplay(raw, board::width, board::height,
                                                      dentaku::config::touchRotate180);
            if (std::isfinite(point.x) && std::isfinite(point.y)) {
                const auto action =
                    dentaku::ui::batterySafetyTouchAction(int(point.x), int(point.y), shell);
                if (action)
                    handleBatterySafetyKey(action == 1 ? 57 : 5);
            }
        }
        touchWasDown = down;
        touchArmed = !down;
        graphInputDrag.end();
        editorDrag.end();
        resultDrag.end();
        return;
    }
    if (shutdownConfirmation.active || powerOffRequested || shutdownGifPending) {
        touchWasDown = down;
        touchArmed = !down;
        graphInputDrag.end();
        editorDrag.end();
        resultDrag.end();
        return;
    }
    if (!down) {
        if (shell.screen == dentaku::ui::Screen::Units &&
            unitsApp.release(renderer, shell.geometry))
            redraw();
        if (shell.screen == dentaku::ui::Screen::SdApps && sdApps.release(renderer, shell.geometry))
            redraw();
        if (graphInputDrag.active && !graphInputDrag.moved && graphEditing &&
            graphEditor.selectAt(graphInputDrag.startX, graphInputDrag.startY, graphInputLayout,
                                 shell.geometry))
            renderGraphEditor();
        graphInputDrag.end();
        if (editorDrag.active && !editorDrag.moved &&
            dentaku::ui::WorkspaceView::calculationScreen(shell.screen) && !graphEditing &&
            !workspaceView.variables) {
            auto stop =
                renderer.hitTest(editorDrag.startX - 16 + editorViewport.x,
                                 editorDrag.startY - (shell.geometry.top + 26) + editorViewport.y);
            if (stop && editor.select(stop->row, stop->offset))
                renderEditor();
        }
        editorDrag.end();
        resultDrag.end();
        touchWasDown = false;
        touchArmed = true;
        return;
    }
    if (!sampled)
        return; // Keep release hysteresis without consuming an invalid coordinate.
    if (calibrating) {
        if (!touchArmed)
            return;
        touchArmed = false;
        console.printf("CAL point=%u raw_x=%.0f raw_y=%.0f\n", calibrationIndex + 1, raw.x, raw.y);
        rawCalibration[calibrationIndex++] = raw;
        if (calibrationIndex < 3)
            calibrationScreen();
        else {
            calibrating = false;
            auto candidate = calibration;
            if (candidate.fitDisplay(rawCalibration, screenCalibration, board::width, board::height,
                                     dentaku::config::touchRotate180)) {
                calibration = candidate;
                size_t written = settings.putBytes("touch", &calibration, sizeof(calibration));
                status = written == sizeof(calibration) ? "Touch calibration saved"
                                                        : "Touch calibrated; NVS save failed";
            } else
                status = "Calibration failed; retry cal";
            redraw();
        }
        return;
    }
    if (calibrationTesting) {
        auto point = calibration.mapDisplay(raw, board::width, board::height,
                                            dentaku::config::touchRotate180);
        if (calibration.valid() && !touchWasDown && std::isfinite(point.x) &&
            std::isfinite(point.y)) {
            if (dentaku::ui::backControl(shell.geometry).contains(int(point.x), int(point.y))) {
                calibrationTesting = touchDiagnostics = false;
                showScreen(
                    dentaku::ui::Screen::Settings,
                    dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Calibration));
            } else if (dentaku::ui::ControlRect{board::width - 132,
                                                dentaku::ui::actionBarTop(shell.geometry), 126, 22}
                           .contains(int(point.x), int(point.y)))
                startCalibration();
        }
        if (calibrationTesting)
            calibrationTestScreen();
        touchWasDown = true;
        return;
    }
    if (!calibration.valid())
        return;
    auto point =
        calibration.mapDisplay(raw, board::width, board::height, dentaku::config::touchRotate180);
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || point.x < 0 ||
        point.x >= board::width || point.y < 0 || point.y >= board::height)
        return;
    if (shell.screen == dentaku::ui::Screen::DeviceInfo) {
        if (!touchWasDown) {
            if (point.y < 24 && point.x >= board::width - 36)
                showScreen(dentaku::ui::Screen::Home);
            else if (dentaku::ui::backControl(shell.geometry)
                         .contains(int(point.x), int(point.y))) {
                showScreen(
                    dentaku::ui::Screen::Settings,
                    dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::DeviceInfo));
            }
        }
        touchWasDown = true;
        return;
    }
    // Capture a drag started in the input even if it crosses another panel.
    if (shell.screen == dentaku::ui::Screen::Debug) {
        if (!touchWasDown) {
            if (point.y < 24 && point.x >= board::width - 36 && !batteryDebugView.confirming)
                showScreen(dentaku::ui::Screen::Home);
            else
                handleBatteryDebugAction(
                    batteryDebugView.touch(int(point.x), int(point.y), shell.geometry));
            if (animationUse == AnimationUse::Idle)
                wakeTouchHeld = true; // Require release before accepting a wake tap.
        }
        touchWasDown = true;
        return;
    }
    if (shell.screen == dentaku::ui::Screen::Clock) {
        if (!touchWasDown) {
            if (point.y < 24 && point.x >= board::width - 36)
                showScreen(dentaku::ui::Screen::Home);
            else if (dentaku::ui::ControlRect{board::width - 64,
                                              dentaku::ui::actionBarTop(shell.geometry), 58, 22}
                         .contains(int(point.x), int(point.y)))
                handleClockAction(dentaku::ui::ClockView::Action::Save);
            else
                handleClockAction(clockView.touch(int(point.x), int(point.y), shell.geometry));
        }
        touchWasDown = true;
        return;
    }
    if (shell.screen == dentaku::ui::Screen::Memory) {
        if (!touchWasDown && point.y < 24 && point.x >= board::width - 36)
            showScreen(dentaku::ui::Screen::Home);
        else if (!touchWasDown)
            handleNamedMemoryAction(
                namedMemoryView.touch(int(point.x), int(point.y), shell.geometry));
        touchWasDown = true;
        return;
    }
    if (shell.screen == dentaku::ui::Screen::Units) {
        if (!touchWasDown && point.y < 24 && point.x >= board::width - 36)
            showScreen(dentaku::ui::Screen::Home);
        else if (!touchWasDown && !unitsApp.browsing &&
                 dentaku::ui::backControl(shell.geometry).contains(int(point.x), int(point.y)))
            showScreen(dentaku::ui::Screen::Home);
        else if (unitsApp.touch(int(point.x), int(point.y), touchWasDown, shell.geometry))
            redraw();
        touchWasDown = true;
        return;
    }
    if (shell.screen == dentaku::ui::Screen::SdApps) {
        if (!touchWasDown && point.y < 24 && point.x >= board::width - 36)
            showScreen(dentaku::ui::Screen::Home);
        else {
            const auto action =
                sdApps.touch(int(point.x), int(point.y), touchWasDown, shell.geometry, shell.busy);
            if (action == dentaku::ui::SdApps::Action::Back) {
                showScreen(dentaku::ui::Screen::Home);
            } else if (action == dentaku::ui::SdApps::Action::Open) {
                sdApps.open(readSdAppFile);
                redraw();
            } else if (action == dentaku::ui::SdApps::Action::Reload) {
                reloadSdApps();
                redraw();
            } else if (action == dentaku::ui::SdApps::Action::Run)
                runSdApp();
            else if (action == dentaku::ui::SdApps::Action::Stop) {
                sdAppCancelled.store(true, std::memory_order_relaxed);
                status = "Stopping SD app...";
                redraw();
            } else if (action == dentaku::ui::SdApps::Action::Changed)
                redraw();
        }
        touchWasDown = true;
        return;
    }
    if (touchWasDown && resultDrag.active && resultBox &&
        dentaku::ui::WorkspaceView::calculationScreen(shell.screen) && !graphEditing &&
        !workspaceView.variables) {
        int dx = 0, dy = 0;
        if (resultDrag.move(int(point.x), int(point.y), dx, dy)) {
            const auto &layout = resultRenderer.measureResult(
                *resultBox, resultRenderer.viewportFontSize(*resultBox, shell.largeMath ? 20 : 16,
                                                            shell.geometry.resultMathHeight()));
            resultViewport.pan(dx, dy, layout.width, layout.height, board::width - 32,
                               shell.geometry.resultMathHeight());
            renderEditor(false);
        }
        touchWasDown = true;
        return;
    }
    if (touchWasDown && editorDrag.active &&
        dentaku::ui::WorkspaceView::calculationScreen(shell.screen) && !graphEditing &&
        !workspaceView.variables) {
        int dx = 0, dy = 0;
        if (editorDrag.move(int(point.x), int(point.y), dx, dy)) {
            const int size = renderer.viewportFontSize(editor.root(), shell.largeMath ? 20 : 16,
                                                       shell.geometry.editorMathHeight());
            const auto &layout = renderer.measureResult(editor.root(), size);
            editorViewport.pan(dx, dy, layout.width + 2, layout.height, board::width - 32,
                               shell.geometry.editorMathHeight());
            renderEditor(false);
        }
        return;
    }
    if (!touchWasDown && point.y < 24 && point.x >= board::width - 36) {
        showScreen(dentaku::ui::Screen::Home);
    } else if (advancedActive && !touchWasDown &&
               point.y >= dentaku::ui::ShellGeometry::contentTop) {
        if (shell.busy) {
            touchWasDown = true;
            return;
        }
        // Consume this press even if validation throws, so a held OK key
        // does not repeatedly submit the same invalid draft.
        touchWasDown = true;
        const int x = int(point.x), y = int(point.y), top = dentaku::ui::ShellGeometry::contentTop;
        if (workspaceView.editing) {
            if (y < top + 22)
                workspaceView.chooseField(unsigned(x * 4 / board::width),
                                          workspace.parameters().at(workspaceView.selection));
            else if (dentaku::ui::backControl(shell.geometry).contains(x, y))
                workspaceView.editing = false;
            else if (dentaku::ui::previousControl(shell.geometry).contains(x, y)) {
                if (workspaceView.field > 0)
                    workspaceView.chooseField(workspaceView.field - 1,
                                              workspace.parameters().at(workspaceView.selection));
            } else if (dentaku::ui::nextControl(shell.geometry).contains(x, y)) {
                if (workspaceView.field < 3)
                    workspaceView.chooseField(workspaceView.field + 1,
                                              workspace.parameters().at(workspaceView.selection));
            } else
                for (unsigned key = 0; key < 20; ++key)
                    if (key != 16 && dentaku::ui::WorkspaceView::inputKeyRect(key, shell.geometry)
                                         .contains(x, y)) {
                        workspaceView.input(key, workspace);
                        if (key == 19)
                            workspaceDirty = true;
                        break;
                    }
            redraw();
        } else if (y < top + 24) {
            workspaceView.variables = x >= 110;
            if (workspaceView.variables)
                discoverWorkspaceVariables();
            editorScene.invalidate();
            redraw();
        } else if (workspaceView.variables) {
            if (y >= shell.geometry.historyNavigationTop() &&
                y < board::height - shell.geometry.footer) {
                if (dentaku::ui::backControl(shell.geometry).contains(x, y))
                    workspaceView.variables = false;
                else if (dentaku::ui::previousControl(shell.geometry).contains(x, y)) {
                    if (workspaceView.selection / std::size_t(workspaceView.rows(shell.geometry)) >
                        0)
                        workspaceView.move(-workspaceView.rows(shell.geometry),
                                           workspace.parameters().size());
                } else if (dentaku::ui::nextControl(shell.geometry).contains(x, y)) {
                    if ((workspaceView.selection / std::size_t(workspaceView.rows(shell.geometry)) +
                         1) *
                            workspaceView.rows(shell.geometry) <
                        workspace.parameters().size())
                        workspaceView.move(workspaceView.rows(shell.geometry),
                                           workspace.parameters().size());
                } else if (dentaku::ui::ControlRect{132, dentaku::ui::actionBarTop(shell.geometry),
                                                    50, 22}
                               .contains(x, y))
                    activateSelection();
            } else if (y < shell.geometry.historyNavigationTop()) {
                auto first = workspaceView.selection /
                             std::size_t(workspaceView.rows(shell.geometry)) *
                             workspaceView.rows(shell.geometry);
                auto index = first + std::size_t((y - top - 26) / 38);
                if (y >= top + 26 && index < workspace.parameters().size()) {
                    workspaceView.selection = index;
                    if (x >= board::width - 62) {
                        workspace.adjust(index, x < board::width - 32 ? -1 : 1);
                        workspaceView.error.clear();
                        workspaceDirty = true;
                    } else
                        workspaceView.begin(workspace.parameters()[index]);
                }
            }
            redraw();
        } else if (y >= shell.geometry.top + 24 && y < shell.geometry.resultTop() - 3)
            editorDrag.begin(x, y);
        else if (resultBox && y >= shell.geometry.resultTop() + 22 &&
                 y < board::height - shell.geometry.footer) {
            resultDrag.begin(x, y);
        }
    } else if (!touchWasDown && shell.screen == dentaku::ui::Screen::Storage) {
        if (dentaku::ui::backControl(shell.geometry).contains(int(point.x), int(point.y))) {
            showScreen(
                storageReturnScreen,
                storageReturnScreen == dentaku::ui::Screen::Settings
                    ? dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Storage)
                    : dentaku::ui::CalculatorShell::homeIndex(dentaku::ui::Screen::Storage));
        } else
            handleStorageAction(storageView.touch(shell, int(point.x), int(point.y),
                                                  usbStorage.session.active,
                                                  flashStorage.needsInitialization()));
    } else if (!touchWasDown && shell.screen == dentaku::ui::Screen::Keymap) {
        if (keymapViewer.touch(point.x, point.y, shell.geometry, keyModes)) {
            shell.navigate(dentaku::ui::Screen::Settings);
            shell.selection =
                dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Keymap);
        }
        redraw();
    } else if (!touchWasDown && shell.screen == dentaku::ui::Screen::Licenses) {
        const auto action = licenseViewer.touch(int(point.x), int(point.y), shell.geometry);
        if (action == dentaku::ui::LicenseViewer::Action::Back) {
            shell.navigate(dentaku::ui::Screen::Settings);
            shell.selection = dentaku::ui::CalculatorShell::settingCount - 1;
        }
        if (action != dentaku::ui::LicenseViewer::Action::None)
            redraw();
    } else if (!touchWasDown && shell.screen == dentaku::ui::Screen::Science) {
        const bool wasDocument = scienceLibrary.document;
        const int x = int(point.x), y = int(point.y);
        if (!wasDocument && dentaku::ui::backControl(shell.geometry).contains(x, y))
            showScreen(dentaku::ui::Screen::Home);
        else if (!wasDocument &&
                 dentaku::ui::ControlRect{132, dentaku::ui::actionBarTop(shell.geometry), 50, 22}
                     .contains(x, y))
            reloadScience();
        else if (scienceLibrary.touch(x, y, shell.geometry) && !wasDocument &&
                 y < dentaku::ui::actionBarTop(shell.geometry))
            openScience();
        redraw();
    } else if (!touchWasDown && (shell.screen == dentaku::ui::Screen::Home ||
                                 shell.screen == dentaku::ui::Screen::History ||
                                 shell.screen == dentaku::ui::Screen::Settings)) {
        auto oldScreen = shell.screen;
        auto oldSelection = shell.selection;
        if (shell.touchNavigation(point.x, point.y)) {
            graphTools.open = false;
            graphEditing = false;
            graphMode = shell.screen == dentaku::ui::Screen::Graph;
            if (oldScreen == dentaku::ui::Screen::Home &&
                shell.selectedHomeTileTouch(int(point.x), int(point.y)))
                activateSelection();
            else if (shell.selectedListItemTouch(int(point.x), int(point.y)) &&
                     oldScreen == shell.screen && oldSelection == shell.selection)
                activateSelection();
            else
                redraw();
        }
    } else if (!touchWasDown && shell.screen == dentaku::ui::Screen::Graph && point.y < 24 &&
               point.x >= board::width - 202 && point.x < board::width - 146)
        selectGraphDimension(point.x >= board::width - 174);
    else if (!touchWasDown && shell.screen == dentaku::ui::Screen::Graph && point.y < 24 &&
             point.x >= 64 && point.x < 108) {
        if (shell.graphSurface) {
            shell.surfaceGesture = (shell.surfaceGesture + 1) % 3;
            surfaceTrace.reset();
        } else {
            shell.graphAreaMode = !shell.graphAreaMode;
            graphAreaMessage.clear();
        }
        redraw();
    } else if (graphTools.open) {
        if (!touchWasDown)
            handleGraphToolAction(
                graphTools.touch(int(point.x), int(point.y), shell.geometry, graph.size()));
    } else if (graphEditing) {
        const auto bounds = dentaku::ui::GraphFunctionEditor::previewBounds(shell.geometry);
        if (touchWasDown && graphInputDrag.active) {
            int dx = 0, dy = 0;
            if (graphInputDrag.move(int(point.x), int(point.y), dx, dy)) {
                graphEditor.panPreview(dx, dy);
                renderGraphEditor();
            }
        }
        if (!touchWasDown) {
            if (bounds.contains(int(point.x), int(point.y)))
                graphInputDrag.begin(int(point.x), int(point.y));
            const auto action = graphEditor.touch(int(point.x), int(point.y), shell.geometry);
            if (action == dentaku::ui::GraphEditAction::Plot)
                plotGraphEditor();
            else if (action == dentaku::ui::GraphEditAction::Cancel)
                showScreen(dentaku::ui::Screen::Graph);
            else if (action == dentaku::ui::GraphEditAction::Changed) {
                if (graphCompilePending)
                    ++graphCompileGeneration;
                renderGraphEditor();
            }
        }
    } else if (!touchWasDown &&
               shell.graphAction(point.x, point.y) != dentaku::ui::GraphAction::None) {
        auto action = shell.graphAction(point.x, point.y);
        if (action == dentaku::ui::GraphAction::EditFunctions)
            openGraphEditor();
        else if (action == dentaku::ui::GraphAction::Tools)
            openGraphTools();
        else {
            if (action == dentaku::ui::GraphAction::AutoScale) {
                if (shell.graphSurface && surfaceGraph) {
                    surfaceGraph->autoscale();
                    surfaceTrace.reset();
                } else
                    graph.autoscale();
            } else if (action == dentaku::ui::GraphAction::ResetView) {
                if (shell.graphSurface && surfaceGraph) {
                    surfaceGraph->resetView();
                    surfaceTrace.reset();
                } else
                    graph.resetView();
                traceParameter.reset();
                tracePixel = board::width / 2;
                graphOverlay.reset();
            } else if (action == dentaku::ui::GraphAction::PanLeft)
                panGraph(-1, 0);
            else if (action == dentaku::ui::GraphAction::PanRight)
                panGraph(1, 0);
            else if (action == dentaku::ui::GraphAction::PanUp)
                panGraph(0, 1);
            else if (action == dentaku::ui::GraphAction::PanDown)
                panGraph(0, -1);
            else {
                if (shell.graphSurface && surfaceGraph) {
                    surfaceGraph->zoom(action == dentaku::ui::GraphAction::ZoomIn ? 0.5 : 2.0);
                    surfaceTrace.reset();
                } else
                    graph.zoom(action == dentaku::ui::GraphAction::ZoomIn ? 0.5 : 2.0);
            }
            renderGraph();
        }
    } else if (graphMode && point.y >= graphTop && point.y < graphTop + graphHeight) {
        if (shell.graphSurface && surfaceGraph) {
            static int previousY = -1;
            const int y = int(point.y) - graphTop;
            if (!touchWasDown || int(point.x) != tracePixel || y != previousY) {
                const int x = int(point.x);
                if (shell.surfaceGesture == 0)
                    surfaceTrace = surfaceGraph->pick(traceCurve, x, y);
                else if (touchWasDown) {
                    surfaceTrace.reset();
                    if (shell.surfaceGesture == 1)
                        surfaceGraph->rotate((x - tracePixel) * .012, (y - previousY) * .012);
                    else
                        surfaceGraph->shift(double(x - tracePixel) / board::width,
                                            double(y - previousY) / graphHeight);
                }
                tracePixel = x;
                previousY = y;
                renderSurfaceGraph();
            }
            touchWasDown = true;
            return;
        }
        if (shell.graphAreaMode) {
            if (!touchWasDown) {
                const auto &v = graph.viewport();
                double x = v.worldX(point.x);
                double y = v.ymax - (point.y - graphTop) * (v.ymax - v.ymin) / (v.height - 1);
                if (graphTools.busy) {
                    touchWasDown = true;
                    return;
                }
                graphAreaMessage.clear();
                if (!selectedGraphRegions.removeAt(graph, x, y)) {
                    auto job = std::make_unique<GraphAnalysisJob>();
                    job->regionPick = true;
                    job->tapX = x;
                    job->tapY = y;
                    job->programs = graph.programs();
                    job->view = v;
                    job->generation = graphGeneration;
                    auto *pointer = job.get();
                    if (submitWorkerJob(graphRequests, pointer)) {
                        job.release();
                        graphTools.busy = true;
                        graphAreaMessage = "Finding area...";
                    } else
                        graphAreaMessage = "Graph worker unavailable";
                }
                renderGraph();
            }
            touchWasDown = true;
            return;
        }
        int next = std::lround(point.x);
        if (next != tracePixel) {
            traceParameter.reset();
            tracePixel = std::min((board::width - 1), next);
            renderTrace();
        }
    } else if (dentaku::ui::WorkspaceView::calculationScreen(shell.screen) && resultBox &&
               point.y >= shell.geometry.resultTop() + 22 &&
               point.y < board::height - shell.geometry.footer) {
        if (!touchWasDown)
            resultDrag.begin(int(point.x), int(point.y));
    } else if (dentaku::ui::WorkspaceView::calculationScreen(shell.screen) && !touchWasDown &&
               point.y >= shell.geometry.top + 24 && point.y < shell.geometry.resultTop() - 3) {
        editorDrag.begin(int(point.x), int(point.y));
    }
    touchWasDown = true;
}
enum class InputKind { Command, Mode, Action, Overflow };
struct InputEvent {
    InputKind kind = InputKind::Command;
    char text[512] = {};
};
QueueHandle_t inputEvents = nullptr, inputKeyEvents = nullptr;
struct PrototypeButton {
    int pin;
    bool sample = false, stable = false;
    uint32_t changed = 0;
    bool pressed(uint32_t now) {
        if (pin < 0)
            return false;
        const bool next = digitalRead(pin) == LOW;
        if (next != sample) {
            sample = next;
            changed = now;
        }
        if (sample != stable && now - changed >= 30) {
            stable = sample;
            return stable;
        }
        return false;
    }
};
void inputWorker(void *) {
    InputEvent event;
    dentaku::usb::LineReader line(event.text, sizeof(event.text));
    bool pending = false;
    std::uint8_t pendingKey = 0;
    bool hasPendingKey = false;
    uint32_t lastKeyPoll = 0, lastKeyRetry = millis();
    std::array<PrototypeButton, 2> buttons{{{board::modeButton}, {board::actionButton}}};
    std::array<bool, 2> buttonPending{};
    dentaku::keypad::PressedKeys heldKeys;
    bool interruptPending = true;
    for (;;) {
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
        line.session(usbInputEpoch.load(std::memory_order_acquire));
#endif
        // Backpressure serial input without suspending physical-key sampling.
        if (pending && xQueueSend(inputEvents, &event, 0) == pdTRUE)
            pending = false;
        // Bound each burst so a serial flood cannot monopolize a core.
        for (unsigned bytes = 0; !pending && bytes < 128 && console.available(); ++bytes) {
            char c = console.read();
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
            const auto result = line.push(c, usbInputEpoch.load(std::memory_order_acquire));
#else
            const auto result = line.push(c, 0);
#endif
            if (result != dentaku::usb::LineResult::None) {
                event.kind = result == dentaku::usb::LineResult::Overflow ? InputKind::Overflow
                                                                          : InputKind::Command;
                pending = xQueueSend(inputEvents, &event, 0) != pdTRUE;
            }
        }
        // Preserve FIFO order, including repeated presses of the same digit.
        if (hasPendingKey && xQueueSend(inputKeyEvents, &pendingKey, 0) == pdTRUE)
            hasPendingKey = false;
        const uint32_t now = millis();
        if (board::prototype) {
            for (std::size_t i = 0; i < buttons.size(); ++i) {
                buttonPending[i] |= buttons[i].pressed(now);
                // Dedicated prototype buttons are not matrix KEY1/KEY2.
                const std::uint8_t key = std::uint8_t(254 + i);
                if (buttonPending[i] && !hasPendingKey &&
                    xQueueSend(inputKeyEvents, &key, 0) == pdTRUE)
                    buttonPending[i] = false;
            }
        }
        if (!board::prototype && !keypadReady && now - lastKeyRetry >= 1000) {
            lastKeyRetry = now;
            keypadReady = keypad.begin();
            if (keypadReady)
                console.println("TCA8418 recovered");
        }
        const bool keyIrq = board::keypadIrq >= 0 && digitalRead(board::keypadIrq) == LOW;
        if (keypadReady && !hasPendingKey &&
            (interruptPending || keyIrq || now - lastKeyPoll >= board::keypadPollMs)) {
            lastKeyPoll = now;
            // Drain a bounded burst; never let key traffic starve serial input.
            for (unsigned count = 0; count < 16 && !hasPendingKey; ++count) {
                dentaku::keypad::Event key;
                const auto result = keypad.poll(key);
                if (result == dentaku::keypad::ReadResult::Empty)
                    break;
                if (result == dentaku::keypad::ReadResult::IoError) {
                    keypadReady = false;
                    lastKeyRetry = now;
                    console.println("TCA8418 I2C error; retry in 1s");
                    // Zero is reserved for lost input, never a calculator key.
                    pendingKey = 0;
                    heldKeys.reset();
                } else if (result == dentaku::keypad::ReadResult::Overflow) {
                    pendingKey = 0;
                    heldKeys.reset();
                } else if (!key.key)
                    continue;
                else {
                    pendingKey = dentaku::keypad::keyForMatrixEvent(key.key);
                    if (!pendingKey)
                        continue;
                    if (!heldKeys.accept(pendingKey, key.pressed))
                        continue;
                }
                hasPendingKey = xQueueSend(inputKeyEvents, &pendingKey, 0) != pdTRUE;
                if (!keypadReady)
                    break;
            }
        }
        interruptPending =
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(dentaku::config::inputPollMs)
                                         ? pdMS_TO_TICKS(dentaku::config::inputPollMs)
                                         : 1) > 0;
    }
}

void help() {
    console.println("usbstatus: USB connection and charging budget (PCB); prototype uses UART");
    console.println("debug: battery status / bounded RAM log / confirmed charge settings");
    console.println(
        "keymap: view mode assignments | keymap reload: reread SD JSON | keytest 1..57: simulate one physical key press");
    console.println("keymap simulate <JSON>: diagnostic RAM-only keymap; does not write SD");
    console.println("units: electrical quantities app | unit ohm|A|V|W|J|H|F|Hz | eval 12*V/(3*A)");
    console.println(
        "powerstatus | ship: save before BQ25186 ship mode (PCB only; power key also requests it)");
    console.println("perf on | perf off: rendering measurements (off by default)");
    console.println(
        "calc: normal calculation | advanced: formula workspace | vars: parameter list | expression: formula page");
    console.println(
        "var NAME VALUE | unset NAME | dropvar NAME | range NAME MIN|MAX|STEP (use * for no bound)");
    console.println(
        "history | settings | mode | EXE: activate selection; sd: mount and archive RAM history");
    console.println(
        "help | info | demo | mode | text <ASCII/Greek> | clear | left/right/up/down | del");
    console.println("frac | root | power | paren | diff | partial | integral | defintegral | exe");
    console.println("science: SD reference library; reload; up/down; EXE; cancel");
    console.println("apps: SD programs | app ID | arg N expression | run | cancel: stop/back");
    console.println(
        "app upload begin | app upload data <JSON chunk> | app upload run: RAM-only diagnostic, no SD write");
    console.println("brightness 1..10: PWM 10..100 percent (PCB control wire required)");
    console.println(
        "precision normal|32|48; pi symbolic|numeric; angle rad|deg; imaginary i|j; function name [slots]; eval partial(x^2*y,x,2); doubleintegrate(x*y,x,0,1,y,0,1)");
    console.println(
        "resultformat fraction|decimal: result display only; exact history is retained");
    console.println(
        "notation lagrange | leibniz | partial; eval diff(x^3,x) | integrate(x^2,x,0,1)");
    console.println("tools | curve 1 | param cos(t);sin(t);0;2*pi | polar 2*cos(3*theta);0;2*pi");
    console.println("analyze zeros|cross|max|min|tangent|integral|area|table A B a b at step");
    console.println(
        "graph sin(x);1/x;cos(x) | functions | graph edit | plot | + | - | auto | home");
    console.println(
        "graph diff(sin(x),x);integrate(x^2,x,5) (third argument = integration constant)");
    console.println("Wait for GRAPH_READY before the next graph command");
    console.println(
        "seqgraph n^2;0;20 | surface sin(x)*cos(y) | rotate 0.2 0.1 | domain -5 5 -5 5");
    console.println("eval ndiff(sin(x),x,1) | solve([x+y=3,x-y=1],[x,y]) | mean([1,2,3])");
    console.println(
        "eval normalcdf(1.96) | binompdf(10,0.5,3) | seq(n^2,n,0,10) | recseq(2*u,n,u,1,0,8)");
    console.println(
        "GRAPH arrows: pan 15%; trace <pixel> moves trace; pan <dx> <dy> moves viewport");
    console.println(
        "eval [1,2]+[3,4] | [[1,2],[3,4]]*[5,6] | dot([1,2],[3,4]) | transpose([[1,2],[3,4]])");
    console.println("backend auto | backend native | eval giac(integrate(exp(-x^2),x))");
    console.println("cache on | cache off | cache clear: compare cold and repeated CAS timings");
    console.println("touchmode irq | touchmode poll | touchstats");
    console.println("touchtest | touchtest off | lcdspeed 10/20/40 | bench");
    console.println("cal | cancel | sd | save (append plain-text history; no LaTeX)");
}
void dispatch(const std::string &input);
bool showShutdownImage();
void physicalKey(unsigned key) {
    lastUserActivity = millis();
    activityClock(false, true);
    if (batteryEndurance.active())
        stopBatteryEndurance("user key", false);
    if (animationUse == AnimationUse::Idle && wakeIdleAnimation())
        return;
    if (shutdownGifPending)
        return;
    if (key == 5 || key == 10 || key == 41 || key == 42 || key == 57) {
        keyModes.clearPrefixes();
        syncKeyModeState();
    }
    if (batterySafety.dialog() != dentaku::battery::BatterySafety::Dialog::None) {
        handleBatterySafetyKey(key);
        return;
    }
    if (powerOffRequested)
        return;
    if (lowBattery.chargeOnly())
        return;
    if (lowBattery.warningActive()) {
        if (key == 57) {
            lowBattery.acknowledgeWarning();
            editorScene.invalidate();
            redraw();
        }
        return;
    }
    if (shutdownConfirmation.active) {
        if (key == 57)
            dispatch("exe");
        else if (key == 5 || key == 10 || key == 41 || key == 42)
            dispatch("cancel");
        return;
    }
    if (keyModes.toggle(key)) {
        syncKeyModeState();
        redraw();
        console.printf("KEYMODE %s\n", dentaku::keypad::modeNames[shell.keyMode]);
        return;
    }
    if (keyModes.togglePrefix(key)) {
        syncKeyModeState();
        redraw();
        console.printf("ALPHA_INPUT upper_next=%u greek_next=%u\n",
                       unsigned(keyModes.upperPending()), unsigned(keyModes.greekPending()));
        return;
    }
    const bool expressionInput =
        !calibrating && !calibrationTesting && !graphTools.open &&
        (graphEditing ||
         (dentaku::ui::WorkspaceView::calculationScreen(shell.screen) && !workspaceView.variables));
    const auto b = keyModes.takeInput(key, expressionInput);
    syncKeyModeState();
    if (!b.command[0])
        throw std::runtime_error("Key unassigned; check Settings / Key map");
    dispatch(b.command);
}
void dispatch(const std::string &input) {
    const bool developmentResetCommand = input == "dev bootloader"
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
                                         || input == "dev restart"
#endif
        ;
    const bool batteryStatusCommand = input == "info" || input == "battery" ||
                                      input == "powerstatus" || input == "usbstatus" ||
                                      input == "battery test status";
    if (batteryEndurance.active() && !batteryStatusCommand && input != "battery test stop")
        stopBatteryEndurance("user command", false);
    if (!batteryStatusCommand) {
        lastUserActivity = millis();
        activityClock(false, true);
        if (animationUse == AnimationUse::Idle && !developmentResetCommand && wakeIdleAnimation())
            return;
    }
    if (shutdownGifPending && !batteryStatusCommand)
        return;
    if (batterySafety.dialog() != dentaku::battery::BatterySafety::Dialog::None &&
        !batteryStatusCommand && !developmentResetCommand) {
        // Serial EXE must not approve a physical screen's safety prompt.
        return;
    }
    if (lowBattery.chargeOnly() && !batteryStatusCommand && !developmentResetCommand &&
        input != "battery charge on" && input != "battery charge off")
        return;
    if (lowBattery.warningActive() && !batteryStatusCommand) {
        if (input == "exe") {
            lowBattery.acknowledgeWarning();
            editorScene.invalidate();
            redraw();
        }
        return;
    }
    if (powerOffRequested && input != "info" && input != "powerstatus")
        return;
    if (shutdownConfirmation.active) {
        if (input == "exe") {
            if (shutdownConfirmation.confirm()) {
                powerOffRequested = true;
                editorScene.invalidate();
                status = "Power off confirmed; finishing work";
                redraw();
                console.println("POWER_OFF confirmed; waiting for calculations and storage");
            }
            return;
        }
        if (input == "cancel" || input == "clear" || input == "del" || input == "menu" ||
            input == "mode") {
            shutdownConfirmation.cancel();
            editorScene.invalidate();
            status = "Power off cancelled";
            redraw();
            console.println("POWER_OFF cancelled");
            return;
        }
        if (input != "info" && input != "powerstatus" && input.rfind("keytest ", 0) != 0)
            return;
    }
    if (input == "alpha upper" || input == "alpha greek") {
        if (!keyModes.togglePrefix(input == "alpha upper" ? 53 : 54))
            throw std::runtime_error("Enable ALPHA before choosing a letter prefix");
        syncKeyModeState();
        redraw();
        return;
    }
    if (shell.screen == dentaku::ui::Screen::Memory && !batteryStatusCommand &&
        !developmentResetCommand) {
        if (input == "menu" || input == "home") {
            showScreen(dentaku::ui::Screen::Home);
            return;
        }
        if (input == "cancel" || input == "back") {
            handleNamedMemoryAction(namedMemoryView.key("BACK"));
            return;
        }
        if (input == "settings") {
            showScreen(dentaku::ui::Screen::Settings,
                       dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Memory));
            return;
        }
        std::string key;
        if (input.rfind("text ", 0) == 0) {
            namedMemoryView.text(input == "text A1" ? "Ans" : input.substr(5));
            redraw();
            return;
        }
        if (input.rfind("function ", 0) == 0) {
            namedMemoryView.text(input.substr(9) + "(");
            redraw();
            return;
        }
        if (input == "exe")
            key = "EXE";
        else if (input == "clear")
            key = "AC";
        else if (input == "del")
            key = "DEL";
        else if (input == "left")
            key = "LEFT";
        else if (input == "right")
            key = "RIGHT";
        else if (input == "up")
            key = "UP";
        else if (input == "down")
            key = "DOWN";
        else if (input == "square")
            namedMemoryView.text("^2");
        else if (input == "power")
            namedMemoryView.text("^");
        else if (input == "times10")
            namedMemoryView.text("*10^(");
        else if (input == "root")
            namedMemoryView.text("sqrt(");
        else if (input == "frac")
            namedMemoryView.text("/");
        else if (input == "integral")
            namedMemoryView.text("integrate(");
        else if (input == "defintegral")
            namedMemoryView.text("integrate(");
        else if (input == "partial")
            namedMemoryView.text("partial(");
        else if (input == "diff")
            namedMemoryView.text("diff(");
        else if (input == "paren") {
            namedMemoryView.text("()");
            namedMemoryView.key("LEFT");
        }
        if (!key.empty())
            handleNamedMemoryAction(namedMemoryView.key(key));
        else
            redraw(); // Consume every other command; never route it into a calculator editor.
        return;
    }
    if (input == "settings" && batterySafety.locked()) {
        batterySafety.requestApproval();
        redraw();
        return;
    }
    if (input == "clear" && !dentaku::ui::WorkspaceView::calculationScreen(shell.screen) &&
        shell.screen != dentaku::ui::Screen::Clock && shell.screen != dentaku::ui::Screen::Debug &&
        shell.screen != dentaku::ui::Screen::Units && shell.screen != dentaku::ui::Screen::SdApps &&
        !graphEditing && !graphTools.open)
        return;
    if (shell.screen == dentaku::ui::Screen::Settings &&
        (input == "left" || input == "right" || input == "up" || input == "down")) {
        shell.handleSettingsNavigation(input == "left"    ? -1
                                       : input == "right" ? 1
                                                          : 0,
                                       input == "up"     ? -1
                                       : input == "down" ? 1
                                                         : 0);
        redraw();
        return;
    }
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    if (input == "dev power low-load on" || input == "dev power low-load off") {
        if (shell.busy || graphCompilePending || graphTools.busy || sdAppRunning)
            throw std::runtime_error("Finish calculations before changing prototype CPU clock");
        const bool next = input == "dev power low-load on";
        if (!setCpuFrequencyMhz(next ? 180 : 360))
            throw std::runtime_error("Prototype CPU clock unsupported");
        prototypeLowLoad = next;
        if (settings.putBool("devLowLoad", next) != 1)
            throw std::runtime_error("CPU clock applied; setting save failed");
        console.printf("PROTOTYPE_LOW_LOAD=%u CPU_MHZ=%u\n", unsigned(next),
                       unsigned(getCpuFrequencyMhz()));
        return;
    }
    if (input == "dev power usb-only on" || input == "dev power usb-only off") {
        const bool next = input == "dev power usb-only on";
        if (!next && batterySafety.locked()) {
            batterySafety.requestApproval();
            redraw();
            return;
        }
        if (!next && (!batteryProfileVerified || !batteryFlowConfirmed))
            throw std::runtime_error(
                "Verify battery profile and current direction before enabling charging");
        if (!charger.setChargingAllowed(!next))
            throw std::runtime_error("Charging policy update failed");
        prototypeUsbOnly = next;
        if (settings.putBool("devUsbOnly", next) != 1)
            throw std::runtime_error("Charging policy applied; setting save failed");
        if (batteryProfileEnabled && settings.putBool("batChargeOn", !next) != 1) {
            charger.setChargingAllowed(false);
            throw std::runtime_error("Charging policy save failed; charging disabled");
        }
        console.printf("PROTOTYPE_USB_ONLY=%u; configured USB limit remains 500mA\n",
                       unsigned(next));
        return;
    }
    if (input == "dev storage trace") {
        console.printf("MSC_FALLBACK_EVENTS %u\n", unsigned(dentaku_usb_msc_scsi_event_count()));
        for (unsigned age = 0; age < 16; ++age) {
            std::uint32_t sequence = 0;
            std::uint8_t lun = 0, opcode = 0;
            std::int8_t result = 0;
            if (dentaku_usb_msc_scsi_get_event(age, &sequence, &lun, &opcode, &result))
                console.printf("MSC_FALLBACK seq=%u lun=%u opcode=0x%02x result=%d\n",
                               unsigned(sequence), unsigned(lun), unsigned(opcode), int(result));
        }
        return;
    }
    if (input.rfind("dev storage read ", 0) == 0) {
        unsigned long byteOffset = 0;
        unsigned count = 0;
        char extra = 0;
        if (sscanf(input.c_str() + 17, "%lu %u %c", &byteOffset, &count, &extra) != 2 || !count ||
            count > 512 || !internalStorageSelected || !usbStorage.ready())
            throw std::runtime_error(
                "Read-only probe needs internal USB drive; offset and 1..512 bytes");
        const auto blockSize = flashStorage.blockSizeBytes();
        const auto capacity = flashStorage.capacityBytes();
        if (byteOffset > capacity || count > capacity - byteOffset)
            throw std::runtime_error("Read-only block probe outside drive");
        std::array<std::uint8_t, 512> data{};
        if (!blockSize || !usbStorage.diagnosticRead(byteOffset / blockSize, byteOffset % blockSize,
                                                     data.data(), count))
            throw std::runtime_error("Read-only block probe failed");
        console.printf("STORAGE_BYTES %lu %u ", byteOffset, count);
        for (unsigned i = 0; i < count; ++i)
            console.printf("%02x", unsigned(data[i]));
        console.println();
        return;
    }
    if (input == "sd gpio probe" || input == "sd native sweep" || input == "sd native drive" ||
        input == "sd line probe" || input == "sd spi echo" || input == "sd spi gpio init" ||
        input == "sd voltage probe" || input == "sd spi probe" || input == "sd spi trace" ||
        input == "sd probe" || input == "sd trace") {
        if (shell.busy || graphCompilePending || graphTools.busy || sdAppRunning ||
            shutdownConfirmation.active || powerOffRequested || usbStorage.session.active ||
            (!internalStorageSelected && cardReady))
            throw std::runtime_error("Finish work and unmount SD before read-only SD probe");
        if (!internalStorageSelected)
            throw std::runtime_error(
                "Select internal storage before SD probe to prevent automatic SD remount");
        if (board::sdDetect < 0 || digitalRead(board::sdDetect) != LOW)
            throw std::runtime_error("Insert SD before SD probe");
        SD_MMC.end();
        if (input == "sd voltage probe") {
            try {
                dentaku::sd_diagnostics::probeSdSignalVoltage(
                    console, [&](const char *role, int gpio, unsigned socketPin, bool high,
                                 unsigned remaining) {
                        canvas.resetClip();
                        canvas.fillScreen(background);
                        canvas.text(16, 20, "SD SIGNAL VOLTAGE", accent, 20);
                        canvas.text(16, 62,
                                    std::string(role) + " / SOCKET PIN " +
                                        std::to_string(socketPin),
                                    foreground, 20);
                        canvas.text(16, 100, high ? "HIGH  expected ~3.3 V" : "LOW   expected ~0 V",
                                    foreground, 18);
                        canvas.text(16, 142,
                                    "GPIO" + std::to_string(gpio) + "  " +
                                        std::to_string(remaining) + " s",
                                    accent, 20);
                        canvas.text(16, 190, "Black probe: GND pin 6", foreground, 14);
                        canvas.text(16, 216, "Returns to calculator after test", foreground, 12);
                        canvas.flush(lcd);
                    });
            } catch (...) {
                editorScene.invalidate();
                redraw();
                throw;
            }
            editorScene.invalidate();
            redraw();
        } else if (input == "sd native sweep")
            dentaku::sd_diagnostics::probeSdNativeSweep(console);
        else if (input == "sd native drive")
            dentaku::sd_diagnostics::probeSdNativeDrive(console);
        else if (input == "sd line probe")
            dentaku::sd_diagnostics::probeSdLines(console);
        else if (input == "sd gpio probe")
            dentaku::sd_diagnostics::probeSdNativeGpio(console);
        else if (input == "sd spi echo")
            dentaku::sd_diagnostics::probeSdSpiGpioEcho(console);
        else if (input == "sd spi gpio init")
            dentaku::sd_diagnostics::probeSdSpiGpioInit(console);
        else if (input == "sd spi probe" || input == "sd spi trace") {
            console.println(
                "SD_SPI_PROBE note=card_may_enter_spi; power_cycle_card_before_native_retry");
            dentaku::sd_diagnostics::probeSdSpiReadOnly(console, input == "sd spi trace");
        } else {
            dentaku::sd_diagnostics::probeSdReadOnly(console, false, input == "sd trace");
            dentaku::sd_diagnostics::probeSdReadOnly(console, true, input == "sd trace");
        }
        return;
    }
    if (input == "powerkey suspendtest") {
        powerSuspendDiagnostics = true;
        console.println("POWER_SUSPEND_TEST USB diagnostics retained after Ship request");
        return;
    }
    if (input == "powerkey chargeprobe") {
        if (!usbChargingAllowed(false) || !charger.setUsbBudget(true))
            throw std::runtime_error("Configured USB required for charge probe");
        console.println(
            "POWER_CHARGE_PROBE USB 500mA budget restored; battery charging profile unchanged");
        return;
    }
    if (input == "powerkey test") {
        std::uint8_t control = 0;
        if (!charger.ready() || !chargerBus.read(0x09, control))
            throw std::runtime_error("Power controller unavailable");
        powerKeyTestUntil = millis() + 90000u;
        console.printf(
            "POWER_KEY_TEST active_ms=90000 ship_rst=0x%02x; physical POWER events only, no automatic power off\n",
            unsigned(control));
        return;
    }
    if (input == "powerkey stop") {
        powerKeyTestUntil = 0;
        console.println("POWER_KEY_TEST stopped");
        return;
    }
    if (input == "sdcheck" || input == "storage check") {
        if (shell.busy || graphCompilePending || graphTools.busy || usbStorage.session.active ||
            !cardReady)
            throw std::runtime_error(
                "Mount selected storage locally and finish calculations before storage check");
        // A new, uniquely named probe only: never truncate an existing file.
        const auto path = std::string("/dentaku-probe-") + std::to_string(millis()) + ".tmp";
        const auto probe = dentaku::storage::runWriteProbe(storageFiles(), path.c_str());
        FATFS *fs = nullptr;
        DWORD freeClusters = 0;
        const auto result = f_getfree("0:", &freeClusters, &fs);
        console.printf(
            "SD_CHECK source=%s ok=%u verified=%u removed=%u bytes=%u expected_crc=%08lx actual_crc=%08lx stage=%u fs_type=%u exfat=%u card_bytes=%llu path=%s\n",
            internalStorageSelected ? "internal" : "sd", unsigned(probe.verified && probe.removed),
            unsigned(probe.verified), unsigned(probe.removed), unsigned(probe.bytes),
            static_cast<unsigned long>(probe.expectedCrc),
            static_cast<unsigned long>(probe.actualCrc), unsigned(probe.stage),
            result == FR_OK ? unsigned(fs->fs_type) : 0u,
            unsigned(result == FR_OK && fs->fs_type == FS_EXFAT),
            static_cast<unsigned long long>(
                internalStorageSelected ? flashStorage.localCapacityBytes() : SD_MMC.cardSize()),
            path.c_str());
        if (!probe.verified || !probe.removed)
            throw std::runtime_error("Storage probe failed; probe file retained if created");
        return;
    }
    if (input == "mathcheck") {
        console.printf("MATH_CHECK ok=%u long_double_digits=%u\n",
                       unsigned(dentaku::platform::longDoubleLogSelfTest()),
                       unsigned(LDBL_MANT_DIG));
        return;
    }
    if (developmentResetCommand) {
        if (shell.busy || graphCompilePending || graphTools.busy || usbStorage.session.active)
            throw std::runtime_error("Finish calculation/eject USB SD before development reset");
        console.println(input == "dev bootloader" ? "DEV_BOOTLOADER entering P4 ROM"
                                                  : "DEV_RESTART restarting application");
        delay(50);
        // Arduino 3.3.12 usb_persist_restart is a no-op on P4. Match the
        // P4 ROM force-download register documented by IDF/esptool instead.
        if (input == "dev bootloader")
            REG_SET_BIT(LP_SYSTEM_REG_SYS_CTRL_REG, LP_SYSTEM_REG_FORCE_DOWNLOAD_BOOT);
        esp_restart();
        return;
    }
#endif
    if (input.rfind("keytest ", 0) == 0) {
        unsigned key = 0;
        char extra;
        if (sscanf(input.c_str() + 8, "%u %c", &key, &extra) != 1 || key < 1 || key > 57)
            throw std::runtime_error("keytest 1..57");
        console.printf("SIMULATED_KEY %u\n", key);
        physicalKey(key);
        return;
    }
    if (input.rfind("keymap simulate ", 0) == 0) {
        keyModes.load(input.substr(16));
        keyModes.loadStatus = "SIMULATED JSON (RAM only)";
        console.printf("SIMULATED_KEYMAP key3=%u key4=%u ram_estimate=%u\n",
                       unsigned(keyModes.count(0)), unsigned(keyModes.count(1)),
                       unsigned(keyModes.allocatedBytes()));
        redraw();
        return;
    }
    if (input == "keymap reload") {
        reloadKeymap();
        redraw();
        return;
    }
    if (input == "keymap") {
        keymapViewer = {};
        showScreen(dentaku::ui::Screen::Keymap);
        return;
    }
    if (input == "unitinfo") {
        showScreen(dentaku::ui::Screen::DeviceInfo);
        return;
    }
    if (shell.screen == dentaku::ui::Screen::DeviceInfo && !batteryStatusCommand &&
        !developmentResetCommand) {
        if (input == "cancel" || input == "mode") {
            showScreen(dentaku::ui::Screen::Settings, dentaku::ui::CalculatorShell::settingIndex(
                                                          dentaku::ui::Setting::DeviceInfo));
        } else if (input == "menu")
            showScreen(dentaku::ui::Screen::Home);
        return;
    }
    if (input == "clock") {
        openClockSettings();
        return;
    }
    if (input == "debug") {
        openBatteryDebug();
        return;
    }
    if (shell.screen == dentaku::ui::Screen::Debug) {
        if (input == "info" || input == "battery" || input == "powerstatus" ||
            input == "usbstatus" || input == "dev bootloader") {
        } else if (!batteryDebugView.confirming &&
                   (input == "settings" || input == "menu" || input == "ship")) {
        } else {
            std::string key = input;
            if (input.rfind("text ", 0) == 0)
                key = input.substr(5);
            if (input == "left")
                key = "LEFT";
            else if (input == "right")
                key = "RIGHT";
            else if (input == "up")
                key = "UP";
            else if (input == "down")
                key = "DOWN";
            else if (input == "exe")
                key = "EXE";
            else if (input == "cancel" || input == "menu")
                key = "BACK";
            else if (input == "clear")
                key = "AC";
            handleBatteryDebugAction(batteryDebugView.key(key));
            return;
        }
    }
    if (shell.screen == dentaku::ui::Screen::Clock) {
        if (input == "info" || input == "powerstatus" || input == "settings" || input == "menu" ||
            input == "ship") {
        } else if (input == "cancel") {
            handleClockAction(dentaku::ui::ClockView::Action::Back);
            return;
        } else if (input == "exe") {
            handleClockAction(dentaku::ui::ClockView::Action::Save);
            return;
        } else {
            std::string key = input;
            if (input.rfind("text ", 0) == 0)
                key = input.substr(5);
            if (key == "left")
                key = "LEFT";
            else if (key == "right")
                key = "RIGHT";
            else if (key == "up")
                key = "UP";
            else if (key == "down")
                key = "DOWN";
            else if (key == "clear")
                key = "AC";
            else if (key == "del")
                key = "DEL";
            shell.statusError = false;
            status = "Set RTC date/time";
            handleClockAction(clockView.key(key));
            return;
        }
    }
    if (input == "storage") {
        showScreen(dentaku::ui::Screen::Storage);
        return;
    }
    if (input == "storage internal" || input == "storage sd") {
        handleStorageAction(input == "storage internal" ? dentaku::ui::StorageAction::SelectInternal
                                                        : dentaku::ui::StorageAction::SelectSd);
        return;
    }
    if (input == "storage initialize") {
        handleStorageAction(dentaku::ui::StorageAction::Initialize);
        return;
    }
    if (input == "cancel" && sdAppRunning) {
        sdAppCancelled.store(true, std::memory_order_relaxed);
        status = "Stopping SD app...";
        redraw();
        return;
    }
    if (graphCompilePending && (input.rfind("backend ", 0) == 0 || input.rfind("cache ", 0) == 0 ||
                                input.rfind("angle ", 0) == 0 || input.rfind("pi ", 0) == 0))
        throw std::runtime_error("Graph preparation is running; wait before changing CAS settings");
    if (advancedActive && (input == "pi symbolic" || input == "pi numeric"))
        throw std::runtime_error("Pi mode can only be changed from the normal calculator");
    if (shell.busy && input != "ship" && input != "mode" && input != "calc" && input != "history" &&
        input != "settings" && input != "menu" && input != "info" && input != "help" &&
        !(input == "apps" && sdAppRunning) &&
        !(shell.screen == dentaku::ui::Screen::Settings &&
          (input == "up" || input == "down" || input == "exe")))
        throw std::runtime_error("Calculation running; navigation remains available");
    if (advancedActive && workspaceView.editorCommand(input)) {
        redraw();
        return;
    }
    if (input == "graph") {
        selectGraphDimension(shell.graphSurface);
        return;
    }
    if (input == "resultformat toggle") {
        shell.decimalResults = !shell.decimalResults;
        settings.putBool("decimal", shell.decimalResults);
        refreshResultView();
        redraw();
        console.printf("RESULT_FORMAT=%s\n", shell.decimalResults ? "DECIMAL" : "FRACTION");
        return;
    }
    if (input == "vars" && !advancedActive) {
        showScreen(dentaku::ui::Screen::Advanced);
        discoverWorkspaceVariables();
        workspaceView.variables = true;
        workspaceView.editing = false;
        redraw();
        return;
    }
    if (input == "times10" || input == "square") {
        if (advancedActive && workspaceView.editing) {
            if (input == "square")
                throw std::runtime_error("Use a numeric value in parameter fields");
            dispatch("text e");
            return;
        }
        const auto key = input == "times10" ? Key::ScientificNotation : Key::Square;
        if (graphEditing) {
            graphEditor.structuredKey(key);
            if (graphCompilePending)
                ++graphCompileGeneration;
            renderGraphEditor();
        } else if (shell.screen == dentaku::ui::Screen::Units) {
            unitsApp.key(key);
            redraw();
        } else if (shell.screen == dentaku::ui::Screen::SdApps) {
            sdApps.key(key);
            redraw();
        } else
            editKey(key);
        return;
    }
    if (shell.screen == dentaku::ui::Screen::Keymap) {
        if (input == "left" || input == "right" || input == "up" || input == "down") {
            keymapViewer.move(input == "left" || input == "up" ? -1 : 1, shell.geometry, keyModes);
            redraw();
            return;
        }
        if (input == "exe" || input == "cancel") {
            if (keymapViewer.detailKey)
                keymapViewer.detailKey = keymapViewer.detailPage = 0;
            else {
                shell.navigate(dentaku::ui::Screen::Settings);
                shell.selection =
                    dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Keymap);
            }
            redraw();
            return;
        }
    }
    if (shell.screen == dentaku::ui::Screen::Licenses) {
        if (input == "up" || input == "down" || input == "left" || input == "right") {
            licenseViewer.move(input == "up" || input == "left" ? -1 : 1, shell.geometry);
            redraw();
            return;
        }
        if (input == "exe" || input == "cancel") {
            shell.navigate(dentaku::ui::Screen::Settings);
            shell.selection = dentaku::ui::CalculatorShell::settingCount - 1;
            redraw();
            return;
        }
    }
    if (shell.screen == dentaku::ui::Screen::Storage) {
        if (input == "up" || input == "down" || input == "left" || input == "right") {
            storageView.move(input == "up" || input == "left" ? -1 : 1);
            redraw();
            return;
        }
        if (input == "exe") {
            handleStorageAction(storageView.activate(shell, usbStorage.session.active,
                                                     flashStorage.needsInitialization()));
            return;
        }
        if (input == "cancel") {
            showScreen(
                storageReturnScreen,
                storageReturnScreen == dentaku::ui::Screen::Settings
                    ? dentaku::ui::CalculatorShell::settingIndex(dentaku::ui::Setting::Storage)
                    : dentaku::ui::CalculatorShell::homeIndex(dentaku::ui::Screen::Storage));
            return;
        }
    }
    if (input == "licenses") {
        licenseViewer.page = 0;
        showScreen(dentaku::ui::Screen::Licenses);
        return;
    }
    if (input == "apps") {
        showScreen(dentaku::ui::Screen::SdApps);
        return;
    }
    if (input == "app upload begin") {
        showScreen(dentaku::ui::Screen::SdApps);
        std::string().swap(sdAppUpload);
        console.println("SDAPP_UPLOAD begin RAM-only");
        return;
    }
    if (input.rfind("app upload data ", 0) == 0) {
        if (shell.screen != dentaku::ui::Screen::SdApps)
            throw std::runtime_error("Use app upload begin first");
        if (input.size() - 16 > sdApps.limits.maxProgramBytes - sdAppUpload.size())
            throw std::length_error("SD app upload exceeds 32 KiB");
        sdAppUpload.append(input, 16, std::string::npos);
        console.printf("SDAPP_UPLOAD bytes=%u\n", unsigned(sdAppUpload.size()));
        return;
    }
    if (input == "app upload run") {
        if (shell.screen != dentaku::ui::Screen::SdApps)
            throw std::runtime_error("Use app upload begin first");
        auto program = dentaku::extensions::parseProgram(sdAppUpload, sdApps.limits);
        auto code = std::move(sdAppUpload);
        sdAppUpload.clear();
        sdApps.entries = {{program.id, program.title, "memory.json"}};
        sdApps.selection = 0;
        sdApps.open([&](const std::string &, std::size_t) { return code; });
        console.println("SDAPP_SOURCE RAM diagnostic; physical SD not tested");
        startSdApp(std::move(code));
        return;
    }
    if (input.rfind("app ", 0) == 0) {
        showScreen(dentaku::ui::Screen::SdApps);
        reloadSdApps();
        const auto id = input.substr(4);
        const auto item = std::find_if(sdApps.entries.begin(), sdApps.entries.end(),
                                       [&](const auto &entry) { return entry.id == id; });
        if (item == sdApps.entries.end())
            throw std::runtime_error("Unknown SD app id");
        sdApps.selection = std::size_t(item - sdApps.entries.begin());
        sdApps.open(readSdAppFile);
        redraw();
        return;
    }
    if (input.rfind("brightness ", 0) == 0) {
        unsigned level = 0;
        char extra;
        if (sscanf(input.c_str() + 11, "%u %c", &level, &extra) != 1 || level < 1 || level > 10)
            throw std::runtime_error("brightness 1..10");
        if (!shell.backlightAvailable)
            throw std::runtime_error("Backlight PWM unavailable on this wiring");
        if (!backlight.setLevel(level)) {
            shell.backlightAvailable = false;
            redraw();
            throw std::runtime_error("Backlight PWM update failed");
        }
        shell.brightness = level;
        settings.putUChar("brightness", level);
        redraw();
        console.printf("BRIGHTNESS=%u\n", level);
        return;
    }
    if (shell.screen == dentaku::ui::Screen::SdApps) {
        if (input == "reload" || input == "apps reload") {
            reloadSdApps();
            redraw();
            return;
        }
        if (input == "cancel") {
            if (sdApps.opened) {
                sdApps.close();
                redraw();
            } else
                showScreen(dentaku::ui::Screen::Home);
            return;
        }
        if (input == "run" || input == "exe") {
            if (sdApps.opened)
                runSdApp();
            else {
                sdApps.open(readSdAppFile);
                redraw();
            }
            return;
        }
        if (input == "up" || input == "down") {
            sdApps.move(input == "up" ? -1 : 1, shell.geometry);
            redraw();
            return;
        }
        if (input == "left" || input == "right") {
            if (sdApps.opened)
                sdApps.key(input == "left" ? Key::Left : Key::Right);
            else
                sdApps.move((input == "left" ? -1 : 1) * sdApps.rows(shell.geometry),
                            shell.geometry);
            redraw();
            return;
        }
        if (input.rfind("arg ", 0) == 0) {
            const auto end = input.find(' ', 4);
            if (end == std::string::npos)
                throw std::runtime_error("arg N expression");
            unsigned n = 0;
            char extra;
            if (sscanf(input.substr(4, end - 4).c_str(), "%u%c", &n, &extra) != 1 || !n ||
                n > sdApps.inputs.size())
                throw std::runtime_error("SD app argument number out of range");
            sdApps.choose(int(n - 1));
            sdApps.key(Key::Clear);
            sdApps.append(input.substr(end + 1));
            redraw();
            return;
        }
        if (input.rfind("text ", 0) == 0) {
            sdApps.append(input.substr(5));
            redraw();
            return;
        }
        if (input == "clear" || input == "del") {
            sdApps.key(input == "clear" ? Key::Clear : Key::Backspace);
            redraw();
            return;
        }
        if (input.rfind("function ", 0) == 0) {
            std::istringstream command(input.substr(9));
            std::string name, extra;
            std::size_t slots = 0;
            command >> name;
            if (command >> slots) {
                if (command >> extra)
                    throw std::runtime_error("function name [slots]");
            }
            sdApps.function(name, slots);
            redraw();
            return;
        }
        const std::pair<const char *, Key> structured[] = {{"frac", Key::Fraction},
                                                           {"power", Key::Power},
                                                           {"root", Key::Root},
                                                           {"paren", Key::Parentheses}};
        for (const auto &entry : structured)
            if (input == entry.first) {
                sdApps.key(entry.second);
                redraw();
                return;
            }
    }
    if (input == "science") {
        showScreen(dentaku::ui::Screen::Science);
        return;
    }
    if (shell.screen == dentaku::ui::Screen::Science) {
        if (input == "up" || input == "down" || input == "left" || input == "right") {
            scienceLibrary.move(input == "up" || input == "left" ? -1 : 1, shell.geometry);
            redraw();
            return;
        }
        if (input == "exe") {
            activateSelection();
            return;
        }
        if (input == "cancel") {
            scienceLibrary.back();
            redraw();
            return;
        }
        if (input == "sd" || input == "reload") {
            reloadScience();
            redraw();
            return;
        }
    }
    if (input == "graph2d" || input == "graph3d") {
        selectGraphDimension(input == "graph3d");
        return;
    }
    if (input.rfind("gesture ", 0) == 0) {
        const auto mode = input.substr(8);
        if (mode != "trace" && mode != "rotate" && mode != "move")
            throw std::runtime_error("gesture trace|rotate|move");
        shell.surfaceGesture = mode == "trace" ? 0 : mode == "rotate" ? 1 : 2;
        surfaceTrace.reset();
        redraw();
        return;
    }
    if (input.rfind("move3d ", 0) == 0) {
        if (!shell.graphSurface || !surfaceGraph)
            throw std::runtime_error("Select 3D first");
        double x, y;
        char extra;
        if (sscanf(input.c_str() + 7, "%lf %lf %c", &x, &y, &extra) != 2)
            throw std::runtime_error("move3d dx dy (pixels)");
        surfaceGraph->shift(x / board::width, y / graphHeight);
        surfaceTrace.reset();
        graphRedrawPending = true;
        return;
    }
    if (input == "help") {
        help();
        return;
    }
    if (shell.screen == dentaku::ui::Screen::Home &&
        (input == "up" || input == "down" || input == "left" || input == "right" ||
         input == "exe")) {
        if (input == "exe")
            activateSelection();
        else {
            shell.moveHome(input == "left"    ? -1
                           : input == "right" ? 1
                                              : 0,
                           input == "up"     ? -1
                           : input == "down" ? 1
                                             : 0);
            redraw();
        }
        return;
    }
    if (input == "info") {
        info();
        return;
    }
    if (input == "battery test status") {
        printBatteryEndurance();
        return;
    }
    if (input == "battery test stop") {
        stopBatteryEndurance("user cancelled", false);
        return;
    }
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    if (input == "battery clock test") {
        if (!backlight.enabled() || batteryChargeProbeActive || !chargerStatus.adapterPresent())
            throw std::runtime_error("Clock test needs PWM, USB and no charge probe");
        armBatteryEndurance(6);
        return;
    }
#endif
    if (input.rfind("battery test start ", 0) == 0) {
        const auto text = input.substr(19);
        if (text != "30" && text != "60" && text != "120")
            throw std::runtime_error("battery test start 30|60|120");
        armBatteryEndurance(unsigned(std::stoul(text)));
        return;
    }
    if (input == "idle preview") {
        if (!previewIdleGif())
            console.println("ANIMATION idle preview unavailable");
        return;
    }
    if (input == "powerstatus") {
        console.printf("POWER ready=%u vin=%u faults=%u pending=%u\n", charger.ready(),
                       chargerStatus.adapterPresent(), unsigned(chargerStatus.faults),
                       powerOffRequested);
        dentaku::power::Configuration actual;
        if (charger.readConfiguration(actual))
            console.printf(
                "POWER_CONFIG input_limit_ma=%u charge_current_ma=%u charge_voltage_mv=%u charge_disabled=%u\n",
                actual.inputLimitMa, actual.chargeCurrentMa, actual.chargeVoltageMv,
                unsigned(actual.chargingDisabled));
        else
            console.println("POWER_CONFIG read_failed");
        std::uint8_t chargeControl = 0, icControl = 0;
        const bool guards = charger.ready() && chargerBus.read(0x05, chargeControl) &&
                            chargerBus.read(0x07, icControl);
        console.printf("POWER_GUARDS read=%u charge_control=0x%02x ic_control=0x%02x\n",
                       unsigned(guards), unsigned(chargeControl), unsigned(icControl));
        return;
    }
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    if (input == "battery busycheck") {
        if (!batteryChargeProbeActive || powerOffRequested)
            throw std::runtime_error("Start the bounded battery probe first");
        serviceBattery(true);
        if (!batteryChargeProbeActive || powerOffRequested)
            return;
        if (!batteryAvailable || !batteryHasSample || millis() - lastBatterySuccess >= 1000u)
            throw std::runtime_error("Busy check requires a recent valid battery sample");
        while (millis() - lastBatteryPoll < dentaku::battery::gaugeRetryMs) {
            serviceUsbLink();
            delay(1);
        }
        const auto before = batteryBusyReads;
        {
            // Deliberately contend for the real mutex; do not fabricate sensor
            // data or send an I2C transaction while it is unavailable.
            BoardI2cGuard held(100);
            if (!held)
                throw std::runtime_error("Busy check could not acquire the shared bus");
            serviceBattery(true);
        }
        console.printf("BATTERY_BUSY_CHECK before=%u after=%u available=%u active=%u pending=%u\n",
                       unsigned(before), unsigned(batteryBusyReads), unsigned(batteryAvailable),
                       unsigned(batteryChargeProbeActive), unsigned(powerOffRequested));
        return;
    }
#endif
    if (input == "battery") {
        serviceBattery(true);
        printBatteryStatus();
        return;
    }
    if (input == "battery inspect" || input == "battery configure" ||
        input == "battery chemistry") {
        if (batteryChargeProbeActive)
            throw std::runtime_error("Stop the charge probe before battery setup");
        if (board::prototype || !rtcBusStarted || !charger.ready())
            throw std::runtime_error("Battery controller unavailable");
        if (shell.busy || graphCompilePending || graphTools.busy || sdAppRunning ||
            usbStorage.session.active || calibrating || calibrationTesting)
            throw std::runtime_error(
                "Finish calculations and eject USB storage before battery setup");
        const bool ok = input == "battery configure"   ? configureBatteryProfile(true)
                        : input == "battery chemistry" ? inspectBatteryChemistry()
                                                       : inspectBatteryProfile();
        serviceBattery(true);
        printBatteryStatus();
        console.printf("BATTERY_PROFILE_DONE ok=%u\n", unsigned(ok));
        return;
    }
    if (input == "battery confirm flow") {
        if (!batteryProfileVerified || batteryChargePositiveSamples < 3 ||
            batteryDischargeNegativeSamples < 3)
            throw std::runtime_error(
                "Need verified profile and three fresh charge/discharge samples");
        if (settings.putBool("batFlowOk", true) != 1)
            throw std::runtime_error("Battery flow setting save failed");
        batteryFlowConfirmed = true;
        serviceBattery(true);
        printBatteryStatus();
        console.println("BATTERY_FLOW confirmed");
        return;
    }
    if (input == "battery charge probe") {
        if (batterySafety.locked()) {
            batterySafety.requestApproval();
            redraw();
            return;
        }
        if (!batteryProfileVerified || batteryChargeProbeActive || !chargerStatusValid ||
            !chargerStatus.adapterPresent() || charger.inputLimitMa() != 500 || shell.busy ||
            graphCompilePending || graphTools.busy || sdAppRunning)
            throw std::runtime_error(
                "Charge probe requires verified profile and configured idle USB");
        serviceBattery(true);
        if (!batteryAvailable || !batterySample.present || batterySample.voltageMillivolts < 3000 ||
            batterySample.voltageMillivolts > 4200 || batterySample.temperatureDeciKelvin < 2731 ||
            batterySample.temperatureDeciKelvin > 3131 || (chargerStatus.faults & 0x8fu) ||
            (chargerStatus.button & 0xdcu))
            throw std::runtime_error("Charge probe battery/power preconditions failed");
        if (!charger.setChargingAllowed(false) || settings.putBool("batChargeOn", false) != 1)
            throw std::runtime_error("Charge probe preparation failed; charging disabled");
        batteryRestoreChargingAllowed = false;
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
        prototypeUsbOnly = true;
        if (settings.putBool("devUsbOnly", true) != 1)
            throw std::runtime_error("Charge probe save failed");
#endif
        if (!charger.setDiagnosticChargeCurrent(50))
            throw std::runtime_error("Charge probe current setup failed");
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
        batteryChargeProbeCpuMhz = getCpuFrequencyMhz();
        if (!setCpuFrequencyMhz(180)) {
            charger.setChargeCurrent(charger.chargeSetpointMa());
            throw std::runtime_error("Charge probe CPU setup failed");
        }
#endif
        if (shell.backlightAvailable)
            backlight.setLevel(1);
        batteryChargePositiveSamples = 0;
        batteryChargeProbeNegativeSamples = 0;
        batteryChargeProbeStarted = millis();
        batteryChargeProbeActive = true;
        if (!charger.setChargingAllowed(true)) {
            stopBatteryChargeProbe("start_failed");
            throw std::runtime_error("Charge probe start failed");
        }
        console.println("BATTERY_CHARGE_PROBE started current_ma=50 max_ms=60000");
        return;
    }
    if (input == "battery charge on" || input == "battery charge off") {
        const bool allow = input == "battery charge on";
        if (allow && batterySafety.locked()) {
            batterySafety.requestApproval();
            redraw();
            return;
        }
        if (allow && (!batteryProfileVerified || !batteryFlowConfirmed))
            throw std::runtime_error("Verified battery profile and current direction required");
        if (batteryChargeProbeActive && !stopBatteryChargeProbe("manual_stop"))
            throw std::runtime_error("Charge probe stop failed");
        if (shell.busy || graphCompilePending || graphTools.busy || sdAppRunning)
            throw std::runtime_error("Finish calculations before changing charging");
        if (!charger.setChargingAllowed(allow && !chargeCompletion.held()))
            throw std::runtime_error("Battery charging policy failed");
        batteryRestoreChargingAllowed = allow;
        if (settings.putBool("batChargeOn", allow) != 1) {
            charger.setChargingAllowed(false);
            throw std::runtime_error("Charging policy save failed; charging disabled");
        }
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
        prototypeUsbOnly = !allow;
        if (settings.putBool("devUsbOnly", !allow) != 1) {
            charger.setChargingAllowed(false);
            throw std::runtime_error("Charging policy save failed; charging disabled");
        }
#endif
        console.printf("BATTERY_CHARGE allowed=%u input_limit_ma=%u active=%u full_hold=%u\n",
                       unsigned(allow), charger.inputLimitMa(), unsigned(charger.chargingEnabled()),
                       unsigned(chargeCompletion.held()));
        return;
    }
    if (input == "usbstatus") {
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
        bool configured, suspended;
        portENTER_CRITICAL(&usbStateMux);
        configured = usbConfigured;
        suspended = usbSuspended;
        portEXIT_CRITICAL(&usbStateMux);
        console.printf(
            "USB ready=%u vbus=%u configured=%u suspended=%u input_limit_ma=%u charge_enabled=%u adapter_selected=%u\n",
            usbReady, usbLink.present(), configured, suspended, charger.inputLimitMa(),
            charger.chargingEnabled(), knownUsbAdapter);
#else
        console.println("USB console disabled: prototype UART wiring");
#endif
        return;
    }
    if (input == "ship") {
        if (board::prototype || !charger.ready())
            throw std::runtime_error("BQ25186 power control unavailable");
        if (powerOffRequested)
            return;
        editorDrag.end();
        resultDrag.end();
        graphInputDrag.end();
        unitsApp.cancelTouch();
        sdApps.cancelTouch();
        shutdownConfirmation.request();
        status = "EXE confirms power off; BACK cancels";
        redraw();
        console.println("POWER_OFF confirmation required; EXE confirms, BACK/AC cancels");
        return;
    }
    if (input == "shutdown gif preview" && board::prototype) {
        if (shell.busy || animationUse != AnimationUse::None || powerOffRequested ||
            shutdownGifPending || !beginScreenAnimation(AnimationUse::Shutdown))
            throw std::runtime_error("Shutdown GIF preview unavailable");
        return;
    }
    if (input == "shutdown preview") {
        if (shell.busy)
            throw std::runtime_error("Wait for calculation before shutdown preview");
        showShutdownImage();
        return;
    }
    if (input == "perf on" || input == "perf off") {
        performanceLogs = input == "perf on";
        console.println(performanceLogs ? "Performance logs enabled" : "Performance logs disabled");
        return;
    }
    if (input == "calc" || input == "advanced" || input == "history" || input == "settings" ||
        input == "menu" || input == "units") {
        showScreen(input == "calc"       ? dentaku::ui::Screen::Calculate
                   : input == "advanced" ? dentaku::ui::Screen::Advanced
                   : input == "history"  ? dentaku::ui::Screen::History
                   : input == "units"    ? dentaku::ui::Screen::Units
                   : input == "menu"     ? dentaku::ui::Screen::Home
                                         : dentaku::ui::Screen::Settings);
        return;
    }
    if (shell.screen == dentaku::ui::Screen::Units) {
        bool handled = true, calculate = false;
        if (input == "units reload") {
            reloadUnits();
            redraw();
            return;
        }
        if (input.rfind("units simulate ", 0) == 0) {
            unitsApp.loadCatalog(input.substr(15));
            unitsApp.catalogStatus = "Simulated units (RAM only)";
            console.printf("SIMULATED_UNITS catalog=%u\n", unsigned(unitsApp.catalog.size()));
            redraw();
            return;
        }
        if (input == "units catalog") {
            unitsApp.browsing = true;
            redraw();
            return;
        }
        if (input == "units expression") {
            unitsApp.browsing = false;
            redraw();
            return;
        }
        if (input == "cancel") {
            if (unitsApp.browsing) {
                unitsApp.browsing = false;
                redraw();
            } else
                showScreen(dentaku::ui::Screen::Home);
            return;
        }
        if (input == "exe")
            calculate = true;
        else if (input.rfind("eval ", 0) == 0) {
            unitsApp.load(input.substr(5));
            calculate = true;
        } else if (input.rfind("text ", 0) == 0)
            unitsApp.append(input.substr(5));
        else if (input.rfind("unit ", 0) == 0)
            unitsApp.append(input.substr(5));
        else if (input == "clear")
            unitsApp.key(Key::Clear);
        else if (input == "del")
            unitsApp.key(Key::Backspace);
        else if (input == "left" || input == "right" || input == "up" || input == "down")
            unitsApp.key(input == "left"    ? Key::Left
                         : input == "right" ? Key::Right
                         : input == "up"    ? Key::Up
                                            : Key::Down);
        else if (input == "frac")
            unitsApp.key(Key::Fraction);
        else if (input == "root")
            unitsApp.key(Key::Root);
        else if (input == "power")
            unitsApp.key(Key::Power);
        else if (input == "paren")
            unitsApp.key(Key::Parentheses);
        else if (input.rfind("function ", 0) == 0) {
            auto name = input.substr(9);
            std::size_t slots = 0;
            auto space = name.find(' ');
            if (space != std::string::npos) {
                slots = std::stoul(name.substr(space + 1));
                name.resize(space);
            }
            unitsApp.function(name, slots);
        } else
            handled = false;
        if (handled) {
            const auto started = micros();
            if (calculate) {
                unitsApp.calculate(&shell, &namedMemory);
                const auto answer = unitsApp.result(shell.engineeringImaginary);
                storeHistory({"units: " + unitsApp.source(), unitsApp.historyResult(),
                              "Units: double precision / radians", ""});
                console.printf("RESULT %s\nBACKEND units\nCACHE disabled\n", answer.c_str());
            }
            status = "Units: double / radians";
            cursorVisible = true;
            lastCursorBlink = millis();
            redraw();
            if (calculate && performanceLogs)
                console.printf("DISPLAY shown=1 ready_us=%u frame_us=0 lcd_us=0 pixels=0\n",
                               unsigned(micros() - started));
            return;
        }
        if (input == "diff" || input == "partial" || input == "integral" ||
            input == "defintegral" || input == "demo" || input == "save")
            throw std::runtime_error(
                "Units supports quantities; use Calc/Advanced for this operation");
    }
    if (advancedActive) {
        if (input == "vars" || input == "expression") {
            if (input == "vars")
                discoverWorkspaceVariables();
            workspaceView.variables = input == "vars";
            workspaceView.editing = false;
            workspaceView.error.clear();
            editorScene.invalidate();
            redraw();
            return;
        }
        if (input.rfind("var ", 0) == 0) {
            auto body = input.substr(4);
            auto space = body.find(' ');
            if (space == std::string::npos)
                workspace.add(body);
            else
                workspace.set(body.substr(0, space), body.substr(space + 1));
            workspaceView.error.clear();
            workspaceDirty = true;
            redraw();
            return;
        }
        if (input.rfind("unset ", 0) == 0) {
            workspace.set(input.substr(6), "");
            workspaceView.error.clear();
            workspaceDirty = true;
            redraw();
            return;
        }
        if (input.rfind("dropvar ", 0) == 0) {
            workspace.remove(input.substr(8));
            workspaceView.move(0, workspace.parameters().size());
            redraw();
            return;
        }
        if (input.rfind("range ", 0) == 0) {
            auto body = input.substr(6);
            auto space = body.find(' ');
            if (space == std::string::npos)
                throw std::invalid_argument("range NAME MIN|MAX|STEP");
            auto values = body.substr(space + 1);
            auto a = values.find('|'), b = values.find('|', a == std::string::npos ? 0 : a + 1);
            if (a == std::string::npos || b == std::string::npos ||
                values.find('|', b + 1) != std::string::npos)
                throw std::invalid_argument("range NAME MIN|MAX|STEP");
            auto lo = values.substr(0, a), hi = values.substr(a + 1, b - a - 1);
            workspace.range(body.substr(0, space), lo == "*" ? "" : lo, hi == "*" ? "" : hi,
                            values.substr(b + 1));
            workspaceView.error.clear();
            redraw();
            return;
        }
        if (workspaceView.variables) {
            if (input == "cancel") {
                workspaceView.editing = false;
                workspaceView.variables = false;
                redraw();
                return;
            }
            if (workspaceView.editing) {
                if (input == "left" || input == "right") {
                    const auto next = (workspaceView.field + (input == "right" ? 1 : 3)) % 4;
                    workspaceView.chooseField(next,
                                              workspace.parameters().at(workspaceView.selection));
                    redraw();
                    return;
                }
                if (input.rfind("text ", 0) == 0) {
                    if (workspaceView.draft.size() + input.size() - 5 > 128)
                        throw std::length_error("Parameter value length limit");
                    workspaceView.draft += input.substr(5);
                    workspaceView.error.clear();
                    redraw();
                    return;
                }
                if (input == "del") {
                    if (!workspaceView.draft.empty())
                        workspaceView.draft.pop_back();
                    workspaceView.error.clear();
                    redraw();
                    return;
                }
                if (input == "clear") {
                    workspaceView.draft.clear();
                    workspaceView.error.clear();
                    redraw();
                    return;
                }
                if (input == "exe") {
                    workspaceView.accept(workspace);
                    workspaceDirty = true;
                    redraw();
                    return;
                }
            } else {
                if (input == "up" || input == "down") {
                    workspaceView.move(input == "up" ? -1 : 1, workspace.parameters().size());
                    redraw();
                    return;
                }
                if (input == "left" || input == "right") {
                    if (!workspace.parameters().empty())
                        workspace.adjust(workspaceView.selection, input == "left" ? -1 : 1);
                    workspaceView.error.clear();
                    workspaceDirty = true;
                    redraw();
                    return;
                }
                if (input == "exe") {
                    activateSelection();
                    return;
                }
            }
        }
    }
    if ((input == "up" || input == "down" || input == "exe") &&
        (shell.screen == dentaku::ui::Screen::Home ||
         shell.screen == dentaku::ui::Screen::History ||
         shell.screen == dentaku::ui::Screen::Settings)) {
        if (input == "exe")
            activateSelection();
        else {
            shell.move(input == "up" ? -1 : 1);
            redraw();
        }
        return;
    }
    if (input == "cache clear" || input == "cache on" || input == "cache off") {
        if (input == "cache clear")
            engine.clearResultCache();
        else {
            casCacheEnabled = input == "cache on";
            engine.configureResultCache(
                casCacheEnabled && !advancedActive ? dentaku::config::casCacheEntries : 0,
                casCacheEnabled && !advancedActive ? dentaku::config::casCacheBytes : 0);
        }
        console.println(advancedActive           ? "Workspace cache remains OFF"
                        : input == "cache clear" ? "CAS cache cleared"
                        : input == "cache on"    ? "CAS cache ON"
                                                 : "CAS cache OFF");
        return;
    }
    if (input == "backend auto" || input == "backend native") {
        giacEnabled = input == "backend auto";
#if DENTAKU_WITH_GIAC
        engine.setBackend(giacEnabled ? &giacBackend : nullptr);
#else
        giacEnabled = false;
        if (input == "backend auto")
            throw std::runtime_error("Giac disabled in build");
#endif
        console.println(giacEnabled ? "CAS backend: auto" : "CAS backend: native");
        return;
    }
    if (input == "touchmode irq" || input == "touchmode poll") {
        touchPollMode = input == "touchmode poll";
        touchStats();
        return;
    }
    if (input == "touchstats") {
        touchStats();
        return;
    }
    if (input == "touchtest" || input == "touchtest off") {
        calibrationTesting = touchDiagnostics = input == "touchtest";
        if (calibrationTesting)
            calibrationTestScreen();
        else
            redraw();
        console.println(touchDiagnostics
                            ? "Touch diagnostics ON: press/release; touchtest off to stop"
                            : "Touch diagnostics OFF");
        return;
    }
    if (input.rfind("lcdspeed ", 0) == 0) {
        int mhz;
        char extra;
        if (sscanf(input.c_str() + 9, "%d %c", &mhz, &extra) != 1 ||
            (mhz != 10 && mhz != 20 && mhz != 40))
            throw std::runtime_error("lcdspeed: 10, 20 or 40 MHz");
        lcdFrequency = mhz * 1000000U;
        lcd.setSPISpeed(lcdFrequency);
        canvas.invalidate();
        if (displayReady) {
            if (shell.screen == dentaku::ui::Screen::Units && !unitsApp.browsing && !calibrating &&
                !calibrationTesting && shell.cursorBlink &&
                millis() - lastCursorBlink >= dentaku::config::cursorPeriodMs) {
                lastCursorBlink = millis();
                cursorVisible = !cursorVisible;
                redraw();
            }
            if (calibrating)
                calibrationScreen();
            else
                redraw();
        }
        return;
    }
    if (input == "bench" && displayReady) {
        editorScene.invalidate();
        for (uint16_t color :
             {uint16_t(ILI9341_RED), uint16_t(ILI9341_GREEN), uint16_t(ILI9341_BLUE)}) {
            const uint32_t start = micros();
            canvas.fillScreen(color);
            const uint32_t filled = micros();
            canvas.flush(lcd);
            const uint32_t finished = micros();
            const auto count = canvas.lastPixels();
            canvas.flush(lcd);
            console.printf(
                "BENCH fill_us=%u lcd_us=%u pixels=%u unchanged_us=%u unchanged_pixels=%u\n",
                unsigned(filled - start), unsigned(finished - filled), unsigned(count),
                unsigned(micros() - finished), unsigned(canvas.lastPixels()));
        }
        if (calibrating)
            calibrationScreen();
        else
            redraw();
        return;
    }
    if (!displayReady)
        throw std::runtime_error("Display memory unavailable; check OPI PSRAM setting");
    if (input == "tools" || input == "graph tools") {
        openGraphTools();
        return;
    }
    if (graphTools.open) {
        bool handled = true;
        if (input == "exe")
            handleGraphToolAction(graphTools.activate());
        else if (input == "cancel" || input == "mode")
            handleGraphToolAction(dentaku::ui::GraphToolAction::Close);
        else if (input == "up" || input == "left")
            graphTools.move(-1);
        else if (input == "down" || input == "right")
            graphTools.move(1);
        else if (input == "del")
            graphTools.erase();
        else if (input == "clear")
            graphTools.clear();
        else if (input.rfind("text ", 0) == 0)
            graphTools.numberText(input.substr(5));
        else
            handled = false;
        if (handled) {
            if (graphTools.open)
                renderGraphTools();
            return;
        }
    }
    if (advancedActive &&
        (input == "+" || input == "-" || input == "auto" || input.rfind("pan ", 0) == 0 ||
         input.rfind("trace ", 0) == 0 || input.rfind("rotate ", 0) == 0 ||
         input.rfind("domain ", 0) == 0 || input.rfind("curve ", 0) == 0)) {
        selectGraphDimension(shell.graphSurface);
        if (graphCompilePending)
            throw std::runtime_error("Wait for GRAPH_READY, then repeat the graph control");
    }
    if (input == "functions" || input == "graph edit") {
        openGraphEditor();
        return;
    }
    if (graphEditing) {
        bool handled = true;
        if (input == "exe" || input == "plot")
            plotGraphEditor();
        else if (input == "cancel" || input == "mode")
            showScreen(dentaku::ui::Screen::Graph);
        else if (input == "type")
            graphEditor.cycleMode();
        else if (input == "field")
            graphEditor.nextField();
        else if (input == "clear")
            graphEditor.clear();
        else if (input == "del")
            graphEditor.erase();
        else if (input == "left")
            graphEditor.moveCursor(-1);
        else if (input == "right")
            graphEditor.moveCursor(1);
        else if (input == "up")
            graphEditor.move(-1);
        else if (input == "down")
            graphEditor.move(1);
        else if (input.rfind("text ", 0) == 0)
            graphEditor.append(input.substr(5));
        else if (input.rfind("function ", 0) == 0) {
            auto name = input.substr(9);
            std::size_t slots = 0;
            const auto space = name.find(' ');
            if (space != std::string::npos) {
                slots = std::stoul(name.substr(space + 1));
                name.resize(space);
            }
            graphEditor.function(name, slots);
        } else if (input == "frac")
            graphEditor.structuredKey(Key::Fraction);
        else if (input == "root")
            graphEditor.structuredKey(Key::Root);
        else if (input == "power")
            graphEditor.structuredKey(Key::Power);
        else if (input == "paren")
            graphEditor.structuredKey(Key::Parentheses);
        else if (input == "diff")
            graphEditor.structuredKey(Key::Derivative);
        else if (input == "partial")
            graphEditor.structuredKey(Key::PartialDerivative);
        else if (input == "integral")
            graphEditor.structuredKey(Key::Integral);
        else if (input == "defintegral")
            graphEditor.structuredKey(Key::DefiniteIntegral);
        else
            handled = false;
        if (handled) {
            if (graphCompilePending && input != "plot" && input != "exe")
                ++graphCompileGeneration;
            if (graphEditing)
                renderGraphEditor();
            return;
        }
    }
    if (input == "cancel") {
        const bool calibrationActive = calibrating || calibrationTesting;
        calibrating = calibrationTesting = touchDiagnostics = false;
        if (calibrationActive)
            redraw();
        else
            showScreen(dentaku::ui::Screen::Home);
        return;
    }
    if (calibrating)
        throw std::runtime_error("Finish calibration or type cancel");
    if (input == "demo")
        setDemo();
    else if (input == "mode") {
        showScreen(dentaku::ui::Screen::Home);
    } else if (input == "exe")
        executeEditor();
    else if (input == "clear")
        editKey(Key::Clear);
    else if (input == "left" || input == "right" || input == "up" || input == "down") {
        if (graphMode) {
            panGraph(input == "left"    ? -1
                     : input == "right" ? 1
                                        : 0,
                     input == "up"     ? 1
                     : input == "down" ? -1
                                       : 0);
        } else if ((shell.screen == dentaku::ui::Screen::Home ||
                    shell.screen == dentaku::ui::Screen::History ||
                    shell.screen == dentaku::ui::Screen::Settings) &&
                   (input == "up" || input == "down")) {
            shell.move(input == "up" ? -1 : 1);
            redraw();
        } else
            editKey(input == "left"    ? Key::Left
                    : input == "right" ? Key::Right
                    : input == "up"    ? Key::Up
                                       : Key::Down);
    } else if (input == "del")
        editKey(Key::Backspace);
    else if (input == "frac")
        editKey(Key::Fraction);
    else if (input == "root")
        editKey(Key::Root);
    else if (input == "power")
        editKey(Key::Power);
    else if (input == "diff")
        editKey(Key::Derivative);
    else if (input == "partial")
        editKey(Key::PartialDerivative);
    else if (input == "integral")
        editKey(Key::Integral);
    else if (input == "defintegral")
        editKey(Key::DefiniteIntegral);
    else if (input == "resultformat fraction" || input == "resultformat decimal") {
        shell.decimalResults = input == "resultformat decimal";
        settings.putBool("decimal", shell.decimalResults);
        refreshResultView();
        redraw();
        console.printf("RESULT_FORMAT=%s\n", shell.decimalResults ? "DECIMAL" : "FRACTION");
    } else if (input == "precision normal" || input == "precision certified" ||
               input == "precision 32" || input == "precision 48") {
        shell.certifiedNumbers = input != "precision normal";
        shell.certifiedDigits = input == "precision 48" ? 48 : 32;
        settings.putBool("certified", shell.certifiedNumbers);
        settings.putUChar("digits", shell.certifiedDigits);
        status = shell.certifiedNumbers
                     ? "Certified " + std::to_string(shell.certifiedDigits) + "-digit mode"
                     : "Normal numeric mode";
        redraw();
        console.println(status.c_str());
    } else if (input == "pi symbolic" || input == "pi numeric") {
        const bool previous = shell.piNumeric;
        shell.piNumeric = input == "pi numeric";
        if (settings.putBool("piNumeric", shell.piNumeric) != 1 ||
            settings.getBool("piNumeric", !shell.piNumeric) != shell.piNumeric) {
            shell.piNumeric = previous;
            throw std::runtime_error("Pi handling setting save/readback failed");
        }
        status = shell.piNumeric ? "Pi: NUMERIC (CERT overrides)" : "Pi: SYMBOLIC";
        redraw();
        console.printf("PI_MODE=%s CERT_PRIORITY=%s\n", shell.piNumeric ? "NUMERIC" : "SYMBOLIC",
                       shell.certifiedNumbers ? (shell.certifiedDigits == 48 ? "CERT48" : "CERT32")
                                              : "NONE");
        if (graphMode)
            setGraphDefinitions(shell.graphSurface ? surfaceDefinitions : graphDefinitions);
    } else if (input == "angle rad" || input == "angle deg") {
        shell.degrees = input == "angle deg";
        settings.putBool("degrees", shell.degrees);
        status = shell.degrees ? "Angle: DEG" : "Angle: RAD";
        redraw();
        console.println(status.c_str());
        if (graphMode)
            setGraphDefinitions(shell.graphSurface ? surfaceDefinitions : graphDefinitions);
    } else if (input == "imaginary i" || input == "imaginary j") {
        shell.engineeringImaginary = input == "imaginary j";
        settings.putBool("engineering", shell.engineeringImaginary);
        renderer.setEngineeringImaginary(shell.engineeringImaginary);
        resultRenderer.setEngineeringImaginary(shell.engineeringImaginary);
        editorScene.invalidate();
        redraw();
    } else if (input.rfind("notation ", 0) == 0) {
        auto value = input.substr(9);
        if (value != "lagrange" && value != "leibniz" && value != "partial")
            throw std::runtime_error("notation lagrange | leibniz | partial");
        auto notation = value == "lagrange"  ? dentaku::ui::DerivativeNotation::Lagrange
                        : value == "leibniz" ? dentaku::ui::DerivativeNotation::Leibniz
                                             : dentaku::ui::DerivativeNotation::Partial;
        renderer.setDerivativeNotation(notation);
        resultRenderer.setDerivativeNotation(notation);
        editorScene.invalidate();
        shell.derivativeNotation = static_cast<unsigned>(notation);
        settings.putUChar("derivative", static_cast<unsigned char>(notation));
        renderEditor();
    } else if (input == "paren")
        editKey(Key::Parentheses);
    else if (input.rfind("function ", 0) == 0) {
        auto name = input.substr(9);
        std::size_t slots = 0;
        const auto space = name.find(' ');
        if (space != std::string::npos) {
            slots = std::stoul(name.substr(space + 1));
            name.resize(space);
        }
        if (!editor.insertFunction(name, slots))
            throw std::runtime_error("Unknown function template");
        resultBox.reset();
        showScreen(advancedActive ? dentaku::ui::Screen::Advanced : dentaku::ui::Screen::Calculate);
    } else if (input.rfind("text ", 0) == 0) {
        if (input.size() > 85)
            throw std::runtime_error("At most 80 characters per input event");
        editor.insertLiteral(input.substr(5));
        try {
            auto entered = editor.expression();
            if (entered->type == NodeType::FunctionCall && entered->text == "integrate" &&
                entered->arguments.size() >= 2 && entered->arguments.size() <= 4)
                editor.load(*entered);
        } catch (const std::exception &) {
        } // Incomplete calls stay editable until the closing parenthesis.
        resultBox.reset();
        graphMode = false;
        shell.navigate(advancedActive ? dentaku::ui::Screen::Advanced
                                      : dentaku::ui::Screen::Calculate);
        renderEditor();
    } else if (input.rfind("eval ", 0) == 0) {
        retainedUiStage = 10;
        graphTools.open = false;
        graphEditing = false;
        auto ast = parseExpression(input.substr(5));
        setResult(*ast);
        retainedUiStage = 11;
        editor.key(Key::Clear);
        editor.load(*ast);
        retainedUiStage = 12;
        editorViewport.x = 0;
        editorViewport.y = 0;
        graphMode = false;
        shell.navigate(advancedActive ? dentaku::ui::Screen::Advanced
                                      : dentaku::ui::Screen::Calculate);
        renderEditor();
        retainedUiStage = 0;
    } else if (input.rfind("param ", 0) == 0 || input.rfind("polar ", 0) == 0) {
        const bool param = input.rfind("param ", 0) == 0;
        const auto body = input.substr(param ? 6 : 6);
        std::vector<std::string> parts;
        std::size_t start = 0;
        do {
            auto end = body.find(';', start);
            parts.push_back(body.substr(start, end == std::string::npos ? end : end - start));
            if (end == std::string::npos)
                break;
            start = end + 1;
        } while (true);
        if (parts.size() != (param ? 4u : 3u))
            throw std::runtime_error("param x(t);y(t);a;b | polar r(theta);a;b");
        setGraphDefinitions(
            {{param ? dentaku::graph::CurveMode::Parametric : dentaku::graph::CurveMode::Polar,
              parts[0], param ? parts[1] : "", parts[param ? 2 : 1], parts[param ? 3 : 2]}});
    } else if (input.rfind("analyze ", 0) == 0) {
        if (shell.graphSurface && surfaceGraph)
            throw std::runtime_error("Analysis tools require 2D curves; XYZ traces 3D surfaces");
        char operation[20], extra;
        unsigned a, b;
        double lo, hi, at, step;
        if (sscanf(input.c_str() + 8, "%19s %u %u %lf %lf %lf %lf %c", operation, &a, &b, &lo, &hi,
                   &at, &step, &extra) != 7)
            throw std::runtime_error(
                "analyze zeros|cross|max|min|tangent|integral|area|table A B a b at step");
        const char *names[] = {"zeros",   "cross",    "max",  "min",
                               "tangent", "integral", "area", "table"};
        int kind = -1;
        for (int i = 0; i < 8; ++i)
            if (std::string(operation) == names[i])
                kind = i;
        if (kind < 0 || a == 0 || b == 0)
            throw std::runtime_error("Unknown analysis or invalid curve number");
        openGraphTools();
        graphTools.first = a - 1;
        graphTools.second = b - 1;
        graphTools.kind = static_cast<dentaku::graph::AnalysisKind>(kind);
        graphTools.fields = {
            {dentaku::ui::GraphTools::number(lo, 15), dentaku::ui::GraphTools::number(hi, 15),
             dentaku::ui::GraphTools::number(at, 15), dentaku::ui::GraphTools::number(step, 15)}};
        startGraphAnalysis();
    } else if (input.rfind("curve ", 0) == 0) {
        unsigned index;
        char extra;
        if (sscanf(input.c_str() + 6, "%u %c", &index, &extra) != 1 || index < 1 ||
            index > (shell.graphSurface && surfaceGraph ? surfaceGraph->size() : graph.size()))
            throw std::runtime_error("curve requires a plotted curve number");
        traceCurve = index - 1;
        showScreen(dentaku::ui::Screen::Graph);
    } else if (input.rfind("surface ", 0) == 0) {
        std::vector<dentaku::graph::CurveDefinition> definitions;
        std::size_t begin = 8;
        do {
            const auto end = input.find(';', begin);
            definitions.push_back(
                {dentaku::graph::CurveMode::Surface,
                 input.substr(begin, end == std::string::npos ? end : end - begin), ""});
            if (end == std::string::npos)
                break;
            begin = end + 1;
        } while (true);
        setGraphDefinitions(definitions);
    } else if (input.rfind("seqgraph ", 0) == 0) {
        const auto first = input.find(';', 9),
                   second = first == std::string::npos ? first : input.find(';', first + 1);
        if (first == std::string::npos || second == std::string::npos)
            throw std::invalid_argument("seqgraph expression;lower;upper");
        setGraphDefinitions(
            {{dentaku::graph::CurveMode::Sequence, input.substr(9, first - 9), "",
              input.substr(first + 1, second - first - 1), input.substr(second + 1)}});
    } else if (input.rfind("rotate ", 0) == 0 || input.rfind("domain ", 0) == 0) {
        if (!shell.graphSurface || !surfaceGraph)
            throw std::invalid_argument("Open a 3D surface first");
        double a, b, c, d;
        char extra;
        if (input[0] == 'r') {
            if (sscanf(input.c_str() + 7, "%lf %lf %c", &a, &b, &extra) != 2)
                throw std::invalid_argument("rotate yaw pitch");
            surfaceGraph->rotate(a, b);
        } else {
            if (sscanf(input.c_str() + 7, "%lf %lf %lf %lf %c", &a, &b, &c, &d, &extra) != 4)
                throw std::invalid_argument("domain xmin xmax ymin ymax");
            surfaceGraph->domain(a, b, c, d);
        }
        surfaceTrace.reset();
        graphRedrawPending = true;
    } else if (input.rfind("graph ", 0) == 0)
        setGraph(input.substr(6));
    else if (input == "+" || input == "-") {
        if (shell.graphSurface && surfaceGraph) {
            surfaceGraph->zoom(input == "+" ? 0.5 : 2.0);
            surfaceTrace.reset();
        } else
            graph.zoom(input == "+" ? 0.5 : 2.0);
        graphEditing = false;
        graphMode = true;
        shell.navigate(dentaku::ui::Screen::Graph);
        renderGraph();
    } else if (input == "home" && graphMode) {
        if (shell.graphSurface && surfaceGraph) {
            surfaceGraph->resetView();
            surfaceTrace.reset();
        } else
            graph.resetView();
        traceParameter.reset();
        tracePixel = board::width / 2;
        graphOverlay.reset();
        graphRedrawPending = true;
    } else if (input == "auto") {
        if (shell.graphSurface && surfaceGraph) {
            surfaceGraph->autoscale();
            surfaceTrace.reset();
        } else
            graph.autoscale();
        graphEditing = false;
        graphMode = true;
        shell.navigate(dentaku::ui::Screen::Graph);
        renderGraph();
    } else if (input.rfind("pan ", 0) == 0) {
        double dx, dy;
        char extra;
        if (sscanf(input.c_str() + 4, "%lf %lf %c", &dx, &dy, &extra) != 2)
            throw std::runtime_error("pan requires dx dy");
        if (shell.graphSurface && surfaceGraph)
            throw std::runtime_error("Use rotate yaw pitch for 3D");
        graph.pan(dx, dy);
        graphEditing = false;
        graphMode = true;
        shell.navigate(dentaku::ui::Screen::Graph);
        renderGraph();
    } else if (input.rfind("trace ", 0) == 0) {
        int pixel;
        char extra;
        if (sscanf(input.c_str() + 6, "%d %c", &pixel, &extra) != 1 || pixel < 0 ||
            pixel > (board::width - 1))
            throw std::runtime_error("trace range: 0..(board::width-1)");
        traceParameter.reset();
        tracePixel = pixel;
        if (shell.graphSurface && surfaceGraph)
            surfaceTrace = surfaceGraph->pick(traceCurve, pixel, graphHeight / 2);
        if (!graphMode) {
            graphMode = true;
            shell.navigate(dentaku::ui::Screen::Graph);
            renderGraph();
        } else
            renderTrace();
    } else if (input == "cal") {
        startCalibration();
    } else if (input == "sd") {
        status = mountCard() ? "SD mounted" : "SD mount failed";
        if (cardReady)
            archiveRamHistory();
        redraw();
    } else if (input == "save")
        saveCalculation();
    else
        throw std::runtime_error("Unknown command; type help");
}
void report(const char *error) {
    console.printf("ERROR %s\n", error);
    status = std::string(error).substr(0, 51);
    shell.status = status;
    shell.statusError = true;
    if (displayReady && !calibrating && !calibrationTesting) {
        if (advancedActive && workspaceView.variables) {
            workspaceView.error = error;
            redraw();
            return;
        }
        if (shell.screen == dentaku::ui::Screen::SdApps) {
            sdApps.error = error;
            redraw();
            return;
        }
        footer();
        canvas.flush(lcd, 0, 0, board::width, dentaku::ui::ShellGeometry::headerHeight);
        canvas.flush(lcd, 0, board::height - 22, board::width, 22);
    }
}
bool renderStorageImage(const char *path) {
    bool loaded = false;
    if (cardReady && !usbStorage.session.active) {
        File file = storageFiles().open(path, FILE_READ);
        if (file && !file.isDirectory()) {
            auto read = [&](std::uint64_t offset, void *data, std::size_t size) {
                return offset <= UINT32_MAX && file.seek(std::uint32_t(offset)) &&
                       file.read(static_cast<std::uint8_t *>(data), size) == size;
            };
            auto span = [&](std::uint16_t y, std::uint16_t x, const std::uint16_t *colors,
                            std::uint16_t count) {
                std::memcpy(canvas.pixels() + y * board::width + x, colors,
                            count * sizeof(std::uint16_t));
            };
            loaded =
                shutdown_image::renderBmp(read, file.size(), board::width, board::height, span);
        }
    }
    return loaded;
}
bool showStartupScreen() {
    if (!displayReady)
        return false;
    canvas.resetClip();
    canvas.fillScreen(background);
    if (lowBattery.chargeOnly()) {
        lowBattery.paintChargeOnly(canvas, shell);
        canvas.flush(lcd);
        return false;
    }
    const bool loaded = renderStorageImage("/dentaku/startup.bmp");
    if (!loaded)
        dentaku::ui::paintStartupScreen(canvas, board::width, board::height, shell.light);
    canvas.flush(lcd);
    console.printf("STARTUP_SCREEN at_ms=%u loaded=%u\n", unsigned(millis()), unsigned(loaded));
    return loaded;
}
bool showShutdownImage() {
    if (!displayReady)
        return false;
    canvas.resetClip();
    canvas.fillScreen(background);
    const bool loaded = renderStorageImage("/dentaku/shutdown.bmp");
    if (!loaded) {
        canvas.fillScreen(background);
        canvas.label(24, 70, "Powering off", foreground);
        canvas.label(24, 100, "Disconnect USB if still on", foreground);
    }
    canvas.flush(lcd);
    console.printf("SHUTDOWN_IMAGE loaded=%u\n", unsigned(loaded));
    return loaded;
}
void stopScreenAnimation(bool repaint) {
    if (animationDecoding) {
        animationAbortRequested = true;
        return;
    }
    automaticIdle = false;
    screenAnimation.stop();
    animationUse = AnimationUse::None;
    animationAbortRequested = false;
    editorScene.invalidate();
    if (repaint && displayReady && !powerSuspended)
        redraw();
}
bool wakeIdleAnimation() {
    lastUserActivity = millis();
    if (animationUse != AnimationUse::Idle)
        return false;
    stopScreenAnimation(true);
    console.println("ANIMATION wake; input consumed");
    return true;
}
void animationService(void *) {
    serviceUsbLink();
    serviceBattery(false);
    yield();
}
bool beginScreenAnimation(AnimationUse use) {
    stopScreenAnimation(false);
    std::vector<std::uint8_t> data;
#if defined(DENTAKU_EMBEDDED_GIFS)
    namespace assets = dentaku::embedded;
    if (use == AnimationUse::Shutdown)
        data.assign(assets::shutdown, assets::shutdown + sizeof(assets::shutdown));
    else
        data.assign(assets::idle, assets::idle + sizeof(assets::idle));
    console.printf("GIF_FLASH bytes=%u\n", unsigned(data.size()));
#else
    const char *path =
        use == AnimationUse::Shutdown ? "/dentaku/shutdown.gif" : "/dentaku/idle.gif";
    if (cardReady && !usbStorage.session.active) {
        File file = storageFiles().open(path, FILE_READ);
        if (file && !file.isDirectory() &&
            file.size() <= dentaku::gif::AnimationDecoder::kMaxFileBytes) {
            data.resize(file.size());
            for (std::size_t at = 0; at < data.size();) {
                const auto count = std::min<std::size_t>(8192, data.size() - at);
                if (file.read(data.data() + at, count) != count) {
                    data.clear();
                    break;
                }
                at += count;
                animationService(nullptr);
                if (powerSuspended || batterySafety.locked() || lowBattery.chargeOnly())
                    return false;
            }
        }
    }
#endif
    bool custom = !data.empty();
    if (custom && !screenAnimation.start(std::move(data), board::width, board::height,
                                         use == AnimationUse::Idle, animationService))
        custom = false;
    if (!custom &&
        !screenAnimation.start(dentaku::animation::builtinGif(), board::width, board::height,
                               use == AnimationUse::Idle, animationService))
        return false;
    animationUse = use;
    if (use == AnimationUse::Idle)
        idleTiming = {};
    activityClock(use == AnimationUse::Shutdown);
    canvas.resetClip();
    canvas.fillScreen(background);
    canvas.flush(lcd);
    console.printf("ANIMATION start kind=%s custom=%u\n",
                   use == AnimationUse::Idle ? "idle" : "shutdown", unsigned(custom));
    return true;
}
void paintBatteryEnduranceProgress() {
    if (!batteryEndurance.active() || !displayReady)
        return;
    static const char *phases[]{"idle", "gif", "calc"};
    static const char *clockPhases[]{"360 idle", "360 calc", "180 idle", "180 calc",
                                     "90 idle", "90 calc"};
    const auto now = millis();
    const auto elapsed = batteryEndurance.running ? now - batteryEndurance.startedAt : 0u;
    const auto total = batteryEndurance.phaseDurationMs * batteryEndurance.phases();
    const auto remaining = elapsed < total ? (total - elapsed + 999u) / 1000u : 0u;
    char text[72];
    snprintf(text, sizeof(text), "BAT TEST %s %02u:%02u  %s",
             batteryEndurance.running ? (batteryEndurance.clockTest() ? clockPhases : phases)
                                             [batteryEndurance.phase] : "unplug USB",
             unsigned(remaining / 60), unsigned(remaining % 60), shell.battery.text().c_str());
    canvas.fillRect(0, 0, board::width, 20, background);
    canvas.label(4, 6, text, foreground);
    canvas.flush(lcd, 0, 0, board::width, 20);
}
bool previewIdleGif() {
    if (batterySafety.locked() || batterySafetyShutdownWaiting || batteryEndurance.active() ||
        animationUse != AnimationUse::None)
        return false;
    serviceScreenAnimation(true);
    return animationUse == AnimationUse::Idle;
}
void serviceScreenAnimation(bool preview) {
    if (!displayReady)
        return;
    const bool warning = lowBattery.warningActive() || lowBattery.chargeOnly() ||
                         batterySafety.dialog() != dentaku::battery::BatterySafety::Dialog::None ||
                         powerSuspended;
    if (warning || animationAbortRequested) {
        if (animationUse != AnimationUse::None)
            stopScreenAnimation(!powerSuspended);
        return;
    }
    const auto now = millis();
    if (animationUse == AnimationUse::TvOff) {
        if ((!shutdownGifPending && !board::prototype) || batterySafety.locked() ||
            batterySafetyShutdownWaiting) {
            stopScreenAnimation(false);
            return;
        }
        const std::uint32_t elapsed = now - tvOffStarted;
        const bool black = elapsed >= dentaku::animation::tvOffDurationMs;
        if (!black && now - tvOffLastFrame < 25u)
            return;
        tvOffLastFrame = now;
        dentaku::animation::drawTvOff(canvas.pixels(), board::width, board::height, elapsed);
        canvas.flush(lcd);
        if (black) {
            stopScreenAnimation(board::prototype);
            if (board::prototype)
                console.println("GIF_PREVIEW complete");
        }
        return;
    }
    if (animationUse == AnimationUse::None) {
        const bool testGif = batteryEndurance.running && !batteryEndurance.clockTest() &&
                             batteryEndurance.phase == 1;
        const bool idle = !batteryEndurance.active() && shell.idleGifSeconds &&
                          now - lastUserActivity >= shell.idleGifSeconds * 1000u;
        if ((preview || testGif || idle) && !shell.busy && !graphCompilePending && !graphTools.busy &&
            !sdAppRunning && !calibrating && !calibrationTesting && !shutdownConfirmation.active &&
            !powerOffRequested && !shutdownGifPending) {
            lastUserActivity = now; // Throttle a missing/oversized/OOM asset retry.
            try {
                if (beginScreenAnimation(AnimationUse::Idle)) {
                    automaticIdle = idle && !preview && !testGif && !board::prototype;
                    automaticIdleSince = millis();
                } else if (testGif) {
                    stopBatteryEndurance("GIF unavailable", true);
                }
            } catch (...) {
                if (testGif)
                    stopBatteryEndurance("GIF initialization failed", true);
                throw;
            }
        }
    }
    if (animationUse == AnimationUse::None)
        return;
    animationDecoding = true;
    dentaku::animation::Player::Tick tick;
    try {
#if CONFIG_IDF_TARGET_ESP32P4
        tick = screenAnimation.tick(millis(), animationUse == AnimationUse::Idle &&
                                              !batteryEndurance.active());
#else
        tick = screenAnimation.tick(now);
#endif
    } catch (...) {
        animationDecoding = false;
        stopScreenAnimation(false);
        throw;
    }
    animationDecoding = false;
    if (powerSuspended || animationAbortRequested || batterySafety.locked() ||
        lowBattery.warningActive() || lowBattery.chargeOnly()) {
        stopScreenAnimation(!powerSuspended);
        return;
    }
    if (tick == dentaku::animation::Player::Tick::Frame) {
        const int width = screenAnimation.width(), height = screenAnimation.height();
        const int x = (board::width - width) / 2, y = (board::height - height) / 2;
        for (int row = 0; row < height; ++row)
            std::memcpy(canvas.pixels() + (y + row) * board::width + x,
                        screenAnimation.pixels() + row * width, width * sizeof(std::uint16_t));
        canvas.flush(lcd, x, y, width, height);
        const std::uint32_t presented = millis();
        screenAnimation.presented(presented);
#if CONFIG_IDF_TARGET_ESP32P4
        if (animationUse == AnimationUse::Idle)
            idleTiming.record(presented, screenAnimation.delayMs());
#endif
        if (batteryEndurance.active() && y < 20)
            paintBatteryEnduranceProgress();
    } else if (tick == dentaku::animation::Player::Tick::Finished ||
               tick == dentaku::animation::Player::Tick::Error) {
        const auto previous = animationUse;
        console.printf("ANIMATION end kind=%u ok=%u frames=%u\n", unsigned(previous),
                       unsigned(tick == dentaku::animation::Player::Tick::Finished),
                       unsigned(screenAnimation.frames()));
        stopScreenAnimation(previous == AnimationUse::Idle);
        if (previous == AnimationUse::Shutdown && (shutdownGifPending || board::prototype) &&
            tick == dentaku::animation::Player::Tick::Finished) {
            animationUse = AnimationUse::TvOff;
            tvOffStarted = millis();
            tvOffLastFrame = tvOffStarted - 25u;
        }
        lastUserActivity = millis();
    }
}

namespace {
const char *batteryTestPhase(unsigned phase) {
    if (batteryEndurance.clockTest()) {
        static const char *names[]{"idle360", "calc360", "idle180", "calc180", "idle90", "calc90"};
        return names[std::min(phase, 5u)];
    }
    static const char *names[]{"idle", "gif", "calc"};
    return names[std::min(phase, 2u)];
}
bool batteryTestWrite(const std::string &text) {
    if (!batteryEndurance.log ||
        batteryEndurance.log.write(reinterpret_cast<const std::uint8_t *>(text.data()),
                                   text.size()) != text.size())
        return false;
    for (unsigned char byte : text)
        batteryEndurance.expectedHash = (batteryEndurance.expectedHash ^ byte) * 16777619u;
    batteryEndurance.bytes += text.size();
    return true;
}
}
void printBatteryEndurance() {
    const auto elapsed = batteryEndurance.running ? millis() - batteryEndurance.startedAt
                                                  : batteryEndurance.elapsedMs;
    console.printf(
        "BATTERY_TEST armed=%u running=%u complete=%u failed=%u interrupted=%u phase=%s elapsed_ms=%u minutes=%u calculations=%u path=%s reason=%s\n",
        unsigned(batteryEndurance.armed), unsigned(batteryEndurance.running),
        unsigned(batteryEndurance.complete), unsigned(batteryEndurance.failed),
        unsigned(batteryEndurance.interrupted), batteryTestPhase(batteryEndurance.phase),
        unsigned(elapsed), batteryEndurance.minutes, batteryEndurance.calculations,
        batteryEndurance.path.c_str(), batteryEndurance.reason.c_str());
}
void stopBatteryEndurance(const char *reason, bool requestShip) {
    if (!batteryEndurance.active())
        return;
    auto &run = batteryEndurance;
    if (batterySafetyShutdownWaiting || lowBatteryShutdownPending) {
        run.armed = run.running = false;
        run.failed = true;
        run.reason = "emergency power stop";
        return;
    }
    if (run.savedMhz) {
        const bool restored = setCpuFrequencyMhz(run.savedMhz) &&
                              getCpuFrequencyMhz() == run.savedMhz;
        if (!backlight.setLevel(shell.brightness) || !restored)
            reason = "clock or brightness restore failed";
        run.savedMhz = 0;
    }
    const bool completed = std::strcmp(reason, "completed") == 0;
    run.elapsedMs = run.running ? millis() - run.startedAt : 0;
    run.armed = run.running = false;
    run.reason = reason;
    run.failed = !completed;
    stopScreenAnimation(false);
    bool verified = false;
    if (run.log) {
        run.log.flush();
        run.log.close();
    }
    if (cardReady && !usbStorage.session.active && !batterySafetyShutdownWaiting) {
        File file = storageFiles().open((run.path + ".part").c_str(), FILE_READ);
        std::uint32_t hash = 2166136261u;
        std::uint64_t bytes = 0;
        std::array<std::uint8_t, 1024> block{};
        while (file && file.available()) {
            const auto count = file.read(block.data(), block.size());
            if (!count)
                break;
            for (std::size_t i = 0; i < count; ++i)
                hash = (hash ^ block[i]) * 16777619u;
            bytes += count;
            serviceUsbLink();
            serviceBattery(false);
            if (batterySafetyShutdownWaiting)
                break;
        }
        file.close();
        verified = !batterySafetyShutdownWaiting && bytes == run.bytes && hash == run.expectedHash;
        if (verified)
            verified =
                storageFiles().rename((run.path + ".part").c_str(), (run.path + ".csv").c_str());
        // Publish metadata separately; a partial CSV is never claimed complete.
        bool coverage = completed;
        std::string metadata =
            "{\"version\":1,\"duration_minutes\":" + std::to_string(run.minutes) +
            ",\"brightness\":" + std::to_string(run.clockTest() ? 1u : shell.brightness) +
            ",\"calculations\":" + std::to_string(run.calculations) + ",\"reason\":\"" +
            run.reason + "\",\"csv_verified\":" + (verified ? "true" : "false") +
            ",\"csv_fnv1a32\":" + std::to_string(run.expectedHash) +
            ",\"csv_bytes\":" + std::to_string(run.bytes) + ",\"phases\":[";
        for (unsigned i = 0; i < run.phases(); ++i) {
            const auto result = run.energy[i].result();
            coverage = coverage && result.valid &&
                       (run.clockTest() ? result.acceptedCoverageMs >= 55000 && !result.gapCount &&
                                              !result.invalidCount
                                        : result.acceptedCoverageMs >= run.phaseDurationMs * 995ull / 1000ull);
            char row[384];
            snprintf(
                row, sizeof(row),
                "%s{\"phase\":\"%s\",\"coverage_ms\":%llu,\"gap_ms\":%llu,\"average_mw\":%.6f,\"net_mwh\":%.6f,\"net_mah\":%.6f}",
                i ? "," : "", batteryTestPhase(i),
                static_cast<unsigned long long>(result.acceptedCoverageMs),
                static_cast<unsigned long long>(result.gapMs), result.averagePowerMw, result.netMwh,
                result.netMah);
            metadata += row;
        }
        run.complete = coverage && verified;
        run.failed = !run.complete;
        metadata += "],\"complete\":" + std::string(run.complete ? "true" : "false") + "}\n";
        File out = storageFiles().open((run.path + ".json.part").c_str(), FILE_WRITE);
        const bool written =
            out && out.write(reinterpret_cast<const std::uint8_t *>(metadata.data()),
                             metadata.size()) == metadata.size();
        if (out) {
            out.flush();
            out.close();
        }
        bool published = false;
        if (written) {
            File check = storageFiles().open((run.path + ".json.part").c_str(), FILE_READ);
            std::string actual(metadata.size(), '\0');
            const bool matches = check && check.size() == metadata.size() &&
                                 check.read(reinterpret_cast<std::uint8_t *>(actual.data()),
                                            actual.size()) == actual.size() &&
                                 actual == metadata;
            check.close();
            if (matches)
                published = storageFiles().rename((run.path + ".json.part").c_str(),
                                                  (run.path + ".json").c_str());
        }
        if (!published) {
            run.complete = false;
            run.failed = true;
            run.reason = "metadata publication failed";
        }
    }
    if (!verified) {
        run.failed = true;
        run.complete = false;
    }
    if (settings.putBool("batTestActive", false) != 1) {
        run.complete = false;
        run.failed = true;
        run.reason = "completion marker save failed";
    }
    settings.putUChar("batTestState", run.complete ? 3 : 4);
    settings.putString("batTestReason", run.reason.c_str());
    batteryCacheRestorePending = shell.busy;
    if (!shell.busy)
        engine.configureResultCache(casCacheEnabled ? dentaku::config::casCacheEntries : 0,
                                    casCacheEnabled ? dentaku::config::casCacheBytes : 0);
    lastUserActivity = millis();
    status = run.complete ? "Battery test complete; reconnect USB"
                          : "Battery test stopped: " + run.reason;
    if (!powerSuspended && !batterySafetyShutdownWaiting)
        redraw();
    printBatteryEndurance();
    if (requestShip && !batterySafetyShutdownWaiting)
        powerOffRequested = true;
}
void armBatteryEndurance(unsigned minutes) {
    if (minutes != 6 && minutes != 30 && minutes != 60 && minutes != 120)
        throw std::runtime_error("Unsupported test duration");
    if (batteryEndurance.active() || shell.busy || graphCompilePending || graphTools.busy ||
        sdAppRunning || powerOffRequested || shutdownGifPending || shutdownConfirmation.active ||
        calibrating || calibrationTesting)
        throw std::runtime_error("Finish current work before battery test");
    if (board::prototype || !batteryAvailable || !batterySample.present ||
        !batteryProfileVerified || !batteryFlowConfirmed || batterySafety.locked() ||
        batterySample.stateOfChargePercent < 30 || millis() - lastBatterySuccess > 3000u ||
        !chargerStatusValid)
        throw std::runtime_error(
            "Battery test needs fresh verified battery, no faults and at least 30 percent");
    if (!cardReady || usbStorage.session.active)
        throw std::runtime_error("Eject USB drive and mount SD before battery test");
    if (advancedActive)
        showScreen(dentaku::ui::Screen::Home);
    auto &fs = storageFiles();
    if (!fs.exists("/dentaku"))
        fs.mkdir("/dentaku");
    if (!fs.exists("/dentaku/battery-tests") && !fs.mkdir("/dentaku/battery-tests"))
        throw std::runtime_error("Cannot create battery test directory");
    const auto stamp = captureStorageTime();
    std::string path;
    for (unsigned slot = 0; slot < 1000; ++slot) {
        path = std::string(minutes == 6 ? "/dentaku/battery-tests/clock-" : "/dentaku/battery-tests/energy-") +
               (stamp.valid() ? std::to_string(stamp.utc) : "undated") + "-" +
               std::to_string(millis()) + "-" + std::to_string(slot);
        if (!fs.exists((path + ".part").c_str()) && !fs.exists((path + ".csv").c_str()) &&
            !fs.exists((path + ".json").c_str()) && !fs.exists((path + ".json.part").c_str()))
            break;
        path.clear();
    }
    if (path.empty())
        throw std::runtime_error("No unused battery test filename");
    batteryEndurance = BatteryEnduranceRun{};
    batteryEndurance.path = path;
    batteryEndurance.minutes = minutes;
    batteryEndurance.phaseDurationMs = minutes * 60000u / batteryEndurance.phases();
    batteryEndurance.log = fs.open((path + ".part").c_str(), FILE_WRITE);
    if (!batteryTestWrite(std::string(
            "phase,uptime_ms,sequence,age_ms,voltage_mv,current_ma,gauge_power_mw,temp_k,valid,vin") +
            (batteryEndurance.clockTest() ? ",mhz,brightness,elapsed_ms,calculations\n" : "\n")))
        throw std::runtime_error("Cannot open battery test log");
    if (settings.putString("batTestPath", path.c_str()) != path.size() ||
        settings.putUShort("batTestMins", minutes) != sizeof(std::uint16_t) ||
        settings.putUChar("batTestState", 1) != 1 || settings.putBool("batTestActive", true) != 1) {
        batteryEndurance.log.close();
        throw std::runtime_error("Cannot persist battery test marker");
    }
    activityClock(true);
    batteryEndurance.armed = true;
    batteryEndurance.armedAt = millis();
    batteryEndurance.lastFlushAt = millis();
    batteryEndurance.log.flush();
    stopScreenAnimation(false);
    showScreen(dentaku::ui::Screen::Home);
    paintBatteryEnduranceProgress();
    printBatteryEndurance();
}
void serviceBatteryEndurance() {
    auto &run = batteryEndurance;
    if (!run.active()) {
        if (run.interrupted) {
            run.interrupted = false;
            powerOffRequested = true;
            status = "Battery test interrupted; stopping";
        }
        return;
    }
    const auto now = millis();
    if (batterySafetyShutdownWaiting || lowBatteryShutdownPending || powerSuspended) {
        run.failed = true;
        run.reason = "emergency power stop";
        run.armed = run.running = false;
        return; // Emergency power handling must not wait for a file flush.
    }
    if (powerOffRequested || shutdownGifPending) {
        stopBatteryEndurance("power off requested", false);
        return;
    }
    if (batterySafety.locked()) {
        stopBatteryEndurance("battery safety lock", false);
        return;
    }
    if (!batteryAvailable || !chargerStatusValid || now - lastBatterySuccess > 5000u) {
        stopBatteryEndurance("battery monitoring lost", true);
        return;
    }
    if (!cardReady || usbStorage.session.active) {
        stopBatteryEndurance("storage unavailable", true);
        return;
    }
    if (batterySample.stateOfChargePercent <= 20 || batterySample.voltageMillivolts <= 3400) {
        stopBatteryEndurance("reserve battery threshold", true);
        return;
    }
    if (run.armed) {
        if (chargerStatus.adapterPresent()) {
            run.disconnectedAt = 0;
            if (now - run.armedAt >= 300000u)
                stopBatteryEndurance("USB removal timeout", false);
        } else {
            if (!run.disconnectedAt)
                run.disconnectedAt = now;
            if (now - run.disconnectedAt >= 15000u && batterySample.averageCurrentMilliamps < -5) {
                if (run.clockTest()) {
                    run.savedMhz = getCpuFrequencyMhz();
                    if (!backlight.setLevel(1) || !setCpuFrequencyMhz(360)) {
                        stopBatteryEndurance("clock test setup failed", false);
                        return;
                    }
                }
                run.armed = false;
                run.running = true;
                run.startedAt = now;
                run.phase = 0;
                run.lastValidAt = now;
                run.lastSequence = batterySampleSequence;
                console.printf("BATTERY_TEST battery-only confirmed; duration_minutes=%u\n",
                               run.minutes);
            }
        }
    } else {
        const auto elapsed = now - run.startedAt;
        if (chargerStatus.adapterPresent()) {
            stopBatteryEndurance("USB reattached early", false);
            return;
        }
        if (run.clockTest() && shell.busy && elapsed >= (run.phase + 1) * run.phaseDurationMs) {
            if (elapsed - (run.phase + 1) * run.phaseDurationMs > 5000u)
                stopBatteryEndurance("worker timeout", false);
            return;
        }
        if (elapsed >= run.phases() * run.phaseDurationMs) {
            stopBatteryEndurance("completed", false);
            return;
        }
        const auto phase = std::min(run.phases() - 1, unsigned(elapsed / run.phaseDurationMs));
        if (phase != run.phase) {
            stopScreenAnimation(false);
            run.phase = phase;
            run.log.flush();
            if (run.clockTest()) {
                run.lastSequence = batterySampleSequence;
                run.calculation = 0;
                if (!setCpuFrequencyMhz(run.targetMhz())) {
                    stopBatteryEndurance("CPU clock change failed", false);
                    return;
                }
            }
            if (run.clockTest() ? phase == 1 : phase == 2)
                engine.configureResultCache(0, 0);
            redraw();
        }
        if (run.clockTest() && (getCpuFrequencyMhz() != run.targetMhz() ||
                                !backlight.enabled() || backlight.level() != 1)) {
            stopBatteryEndurance("CPU or PWM mismatch", false);
            return;
        }
        if (run.lastSequence != batterySampleSequence) {
            run.lastSequence = batterySampleSequence;
            dentaku::battery::energy::Sample sample;
            sample.uptimeMs = lastBatterySuccess;
            sample.sequence = batterySampleSequence;
            sample.ageMs = now - lastBatterySuccess;
            sample.voltageMv = batterySample.voltageMillivolts;
            sample.currentMa = -batterySample.averageCurrentMilliamps;
            sample.gaugeAveragePowerMw = -batterySample.averagePowerMilliwatts;
            sample.temperatureK = batterySample.temperatureDeciKelvin / 10.0;
            sample.valid = batteryAvailable && batterySample.present;
            sample.vinPresent = chargerStatus.adapterPresent();
            sample.gaugePowerValid = sample.temperatureValid = true;
            run.energy[run.phase].add(sample);
            char line[256];
            snprintf(line, sizeof(line), "%s,%u,%u,%u,%.0f,%.0f,%.0f,%.1f,%u,%u",
                     batteryTestPhase(run.phase), unsigned(sample.uptimeMs),
                     unsigned(sample.sequence), unsigned(sample.ageMs), sample.voltageMv,
                     sample.currentMa, sample.gaugeAveragePowerMw, sample.temperatureK,
                     unsigned(sample.valid), unsigned(sample.vinPresent));
            if (run.clockTest()) {
                const auto used = std::strlen(line);
                snprintf(line + used, sizeof(line) - used, ",%u,%u,%u,%u",
                         unsigned(getCpuFrequencyMhz()), backlight.level(),
                         unsigned(sample.uptimeMs - run.startedAt), run.calculations);
            }
            if (!batteryTestWrite(std::string(line) + "\n")) {
                stopBatteryEndurance("SD write failed", true);
                return;
            }
            run.lastValidAt = now;
        }
        const bool load = run.clockTest() ? (run.phase % 2 == 1) : run.phase == 2;
        if (load && !shell.busy && !graphCompilePending && !graphTools.busy) {
            static const char *inputs[]{"sum(mod(k,7),k,1,1024)", "sum(k^2,k,1,2000)"};
            static const char *answers[]{"3069", "2668667000"};
            const auto index = run.calculation++ % 2u;
            auto job = std::make_unique<CalculationJob>();
            job->input = Parser(tokenize(inputs[index])).parse();
            job->resolvedInput = cloneAst(*job->input);
            job->recordHistory = false;
            job->batteryEndurance = true;
            job->expectedResult = answers[index];
            job->submittedAt = micros();
            auto *request = job.get();
            if (!submitWorkerJob(calculationRequests, request)) {
                stopBatteryEndurance("worker queue unavailable", true);
                return;
            }
            job.release();
            shell.busy = true;
        }
    }
    if (now - run.lastFlushAt >= 30000u) {
        run.log.flush();
        run.lastFlushAt = now;
    }
    if (now - run.lastOverlayAt >= 1000u) {
        paintBatteryEnduranceProgress();
        run.lastOverlayAt = now;
    }
}

bool batteryProfileMatches(const BoardBatteryProfile::Inspection &p) {
    return p.deviceType == BoardBatteryProfile::expectedDeviceType &&
           p.firmwareVersion == BoardBatteryProfile::supportedFirmwareVersion &&
           p.chemistryId == BoardBatteryProfile::chemistry1202 && p.blockChecksumValid &&
           p.sealed && p.calibrationChecksumValid && p.calibrationPolarityCorrect &&
           p.designCapacityMah == BoardBatteryProfile::targetCapacityMah &&
           p.designEnergyMwh == BoardBatteryProfile::targetEnergyMwh &&
           p.terminateVoltageMv == BoardBatteryProfile::targetTerminateMv &&
           p.taperRate == BoardBatteryProfile::targetTaperRate && (p.flags & 0x0030u) == 0;
}
void printBatteryProfile(const char *phase, const BoardBatteryProfile::Inspection &p) {
    console.printf(
        "BATTERY_PROFILE phase=%s id=0x%04x fw=0x%04x chemistry=0x%04x control=0x%04x flags=0x%04x sealed=%u capacity_mah=%u energy_mwh=%u terminate_mv=%u taper_rate=%u checksum_ok=%u\n",
        phase, unsigned(p.deviceType), unsigned(p.firmwareVersion), unsigned(p.chemistryId),
        unsigned(p.controlStatus), unsigned(p.flags), unsigned(p.sealed),
        unsigned(p.designCapacityMah), unsigned(p.designEnergyMwh), unsigned(p.terminateVoltageMv),
        unsigned(p.taperRate), unsigned(p.blockChecksumValid));
    console.print("BATTERY_PROFILE_BLOCK ");
    for (const auto byte : p.stateBlock)
        console.printf("%02x", unsigned(byte));
    console.println();
    console.printf("BATTERY_CALIBRATION phase=%s sign_byte=0x%02x polarity_ok=%u checksum_ok=%u\n",
                   phase, unsigned(p.ccGainSignByte), unsigned(p.calibrationPolarityCorrect),
                   unsigned(p.calibrationChecksumValid));
    console.print("BATTERY_CALIBRATION_BLOCK ");
    for (const auto byte : p.calibrationBlock)
        console.printf("%02x", unsigned(byte));
    console.println();
}
bool inspectBatteryProfile() {
    std::string why;
    const bool ok = batteryProfile.inspect(batteryProfileInspection, why);
    if (ok)
        printBatteryProfile("inspect", batteryProfileInspection);
    batteryProfileVerified = ok && batteryProfileMatches(batteryProfileInspection);
    console.printf("BATTERY_PROFILE_INSPECT ok=%u message=%s\n", unsigned(ok), why.c_str());
    return ok;
}
bool inspectBatteryChemistry() {
    BoardBatteryProfile::ChemistryInspection inspection{};
    std::string why;
    const bool ok = batteryProfile.inspectChemistry(inspection, why);
    console.printf(
        "BATTERY_CHEMISTRY ok=%u checksum_ok=%u access_restored=%u charge_term_mv=%u taper_mv=%u message=%s\n",
        unsigned(ok), unsigned(inspection.checksumValid), unsigned(inspection.accessRestored),
        unsigned(inspection.chargeTerminationVoltageMv), unsigned(inspection.taperVoltageMv),
        why.c_str());
    if (ok) {
        console.print("BATTERY_CHEMISTRY_BLOCK ");
        for (const auto byte : inspection.block)
            console.printf("%02x", unsigned(byte));
        console.println();
    }
    return ok;
}
bool configureBatteryProfile(bool persist) {
    // No automatic charge restart is part of gauge configuration. A failed or
    // partial write must leave charging disabled and the SOC display hidden.
    if (!charger.setChargingAllowed(false))
        return false;
    batteryProfileVerified = false;
    if (persist) {
        batteryRestoreChargingAllowed = false;
        chargeCompletion.reset();
        batteryFlowConfirmed = false;
        if (settings.putBool("batFlowOk", false) != 1)
            return false;
        if (settings.putBool("batChargeOn", false) != 1)
            return false;
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
        prototypeUsbOnly = true;
        if (settings.putBool("devUsbOnly", true) != 1)
            return false;
#endif
    }
    batteryChargePositiveSamples = batteryDischargeNegativeSamples = 0;
    console.println("BATTERY_PROFILE_CONFIG begin; charging disabled");
    const auto result = batteryProfile.configureEemb1100();
    console.printf("BATTERY_PROFILE_COMMIT attempts=%u valid=%u expected=0x%02x actual=0x%02x\n",
                   result.blockReadbackAttempts, unsigned(result.blockReadbackValid),
                   unsigned(result.expectedBlockChecksum), unsigned(result.actualBlockChecksum));
    console.printf("BATTERY_POLARITY_COMMIT changed=%u attempts=%u valid=%u\n",
                   unsigned(result.polarityCorrectionPerformed), result.calibrationReadbackAttempts,
                   unsigned(result.calibrationReadbackValid));
    printBatteryProfile("before", result.before);
    if (result.afterInspectionValid)
        printBatteryProfile("after", result.after);
    batteryProfileInspection = result.after;
    batteryProfileVerified = result.success && result.cleanupSucceeded &&
                             result.configUpdateExited && result.resealed &&
                             result.afterInspectionValid && batteryProfileMatches(result.after);
    if (batteryProfileVerified && persist) {
        if (settings.putUChar("batProfileV", 1) != 1)
            batteryProfileVerified = false;
        else
            batteryProfileEnabled = true;
    }
    console.printf("BATTERY_PROFILE_CONFIG success=%u cleanup=%u exited=%u sealed=%u message=%s\n",
                   unsigned(batteryProfileVerified), unsigned(result.cleanupSucceeded),
                   unsigned(result.configUpdateExited), unsigned(result.resealed),
                   result.status.c_str());
    return batteryProfileVerified;
}
void restoreBatteryProfile() {
    if (!batteryProfileRestorePending || shell.busy || graphCompilePending || graphTools.busy ||
        sdAppRunning || calibrating || calibrationTesting || shutdownConfirmation.active ||
        powerOffRequested || usbStorage.session.active)
        return;
    // A gauge powered by an unplugged battery cannot answer yet. Keep the
    // restoration request pending until a normal paced read has succeeded.
    if (!batteryIdentified || !batteryAvailable || !batterySample.present ||
        !batterySample.plausibleVoltage || !charger.ready() ||
        std::int32_t(millis() - batteryProfileRetryAt) < 0)
        return;
    batteryProfileRestorePending = false;
    ++batteryProfileRestoreAttempts;
    const bool flowWasConfirmed = batteryFlowConfirmed && settings.getBool("batFlowOk", false);
    if (!charger.setChargingAllowed(false)) {
        batteryProfileRestorePending = batteryProfileRestoreAttempts < 3;
        batteryProfileRetryAt = millis() + 5000u;
        return;
    }
    const bool inspected = inspectBatteryProfile();
    if (inspected && !batteryProfileVerified)
        configureBatteryProfile(false);
    // A verified direction belongs to this board's physical sense path. A
    // volatile gauge reset does not change that wiring. Keep it only after
    // the complete model/checksum/polarity/SEALED verification succeeds.
    // Explicit setup and genuine probe faults still invalidate batFlowOk.
    batteryFlowConfirmed = batteryProfileVerified && flowWasConfirmed;
    // The desired charge policy is stored independently of the profile.
    const bool policyRestored =
        !(batteryProfileVerified && batteryFlowConfirmed) ||
        charger.setChargingAllowed(batteryRestoreChargingAllowed && !batterySafety.locked());
    if (!policyRestored)
        console.println("BATTERY_PROFILE_POWER restore failed; charging remains disabled");
    if (!batteryProfileVerified)
        console.println("BATTERY_PROFILE restore failed; charging remains disabled");
    serviceBattery(true);
    if ((!batteryProfileVerified || !policyRestored) && batteryProfileRestoreAttempts < 3) {
        batteryProfileRestorePending = true;
        batteryProfileRetryAt = millis() + 5000u;
        console.printf("BATTERY_PROFILE_RETRY attempt=%u\n", batteryProfileRestoreAttempts);
    } else
        console.printf("BATTERY_PROFILE_RESTORE done verified=%u flow_verified=%u\n",
                       unsigned(batteryProfileVerified), unsigned(batteryFlowConfirmed));
}
void prepareBatteryBeforeDisplay() {
    if (board::prototype || !batteryProfileRestorePending)
        return;
    const auto waitingSince = millis();
    for (;;) {
        // Keep USB attachment and its existing current budget responsive while
        // the LCD is still dark. Gauge polling retains its >=500ms pacing.
        serviceUsbLink();
        if (charger.ready() && !charger.setUsbBudget(usbChargingAllowed(false)))
            console.println("BATTERY_STARTUP USB budget update failed; charging remains disabled");
        serviceBattery(true);
        const bool ready = batteryIdentified && batteryAvailable && batterySample.present &&
                           batterySample.plausibleVoltage && charger.ready();
        if (!ready) {
            // USB-only operation must not wait indefinitely for a battery.
            // Leave the existing lazy hot-plug restoration request intact.
            if (millis() - waitingSince >= 2000u)
                return;
        } else if (std::int32_t(millis() - batteryProfileRetryAt) >= 0) {
            const auto before = batteryProfileRestoreAttempts;
            restoreBatteryProfile();
            if (!batteryProfileRestorePending || batteryProfileRestoreAttempts == before)
                return;
        }
        // The existing attempt limit and five-second backoff remain in force.
        // All boot-time retries finish before the LCD or workers are started.
        if (batteryProfileRestoreAttempts >= 3)
            return;
        delay(10);
    }
}
bool stopBatteryChargeProbe(const char *reason) {
    batteryChargeProbeActive = false;
    const bool disabled = charger.setChargingAllowed(false);
    const bool restored = disabled && charger.setChargeCurrent(charger.chargeSetpointMa());
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    if (batteryChargeProbeCpuMhz)
        setCpuFrequencyMhz(batteryChargeProbeCpuMhz);
    batteryChargeProbeCpuMhz = 0;
#endif
    if (shell.backlightAvailable)
        backlight.setLevel(shell.brightness);
    console.printf("BATTERY_CHARGE_PROBE stopped reason=%s disabled=%u current_restored=%u\n",
                   reason, unsigned(disabled), unsigned(restored));
    return restored;
}
// This path never waits for a calculation, SD write, popup, or USB eject.
// With VIN attached BQ25186 defers physical Shutdown until VIN removal.
void enterBatterySafetyShutdown() {
    charger.setChargeInterlock(true);
    if (!charger.ready())
        charger.begin(false);
    const bool issued = batterySafetyShutdownIssued = charger.requestShutdown();
    batterySafety.shutdownIssued();
    batterySafetyShutdownWaiting = true;
    animationAbortRequested = true;
    shutdownGifPending = false;
    batterySafetyRetryAt = millis() + 1000u;
    shutdownConfirmation.cancel();
    powerOffRequested = false;
    powerWakeRequest.clear();
    powerSuspended = true;
    if (displayReady)
        backlight.turnOff();
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
    tud_disconnect();
    invalidateUsbInput();
#endif
    console.printf(
        "BATTERY_SAFETY Shutdown requested=%u reasons=0x%x; remove VIN for cutoff; reconnect USB to wake\n",
        unsigned(issued), batterySafety.reasons());
}
void persistBatterySafetyLock() {
    animationAbortRequested = true;
    shutdownGifPending = false;
    // Stop physically first, then record a reboot-persistent consent lock.
    if (!charger.setChargeInterlock(true))
        batterySafety.observe(dentaku::battery::StopFailed);
    batteryRestoreChargingAllowed = false;
    chargeCompletion.reset();
    batteryChargeProbeActive = false;
    retainedBatterySafety = 0x42530000u | batterySafety.reasons();
    if (settings.putUInt("batSafLock", batterySafety.reasons()) != sizeof(std::uint32_t))
        console.println("BATTERY_SAFETY persistence failed; runtime/retained lock remains");
    settings.putBool("batChargeOn", false);
    shutdownConfirmation.cancel();
    powerOffRequested = false;
    console.printf("BATTERY_SAFETY locked reasons=0x%x\n", batterySafety.reasons());
    if (powerSuspended && !batterySafety.shutdownPending()) {
        // USB still powers SYS: wake the screen for the warning, never
        // restart charging or wait for POWER while a decision is pending.
        powerSequence.resume(charger);
        powerSuspended = false;
        if (shell.backlightAvailable)
            backlight.setLevel(shell.brightness);
    }
}
void serviceBatterySafety(bool freshGauge) {
    if (board::prototype || batterySafetyShutdownWaiting)
        return;
    const bool recent = batteryHasSample && millis() - lastBatterySuccess < dentaku::battery::gaugeMaxAgeMs;
    dentaku::battery::SafetyObservation observation;
    observation.chargerValid = chargerStatusValid;
    observation.stat1 = chargerStatus.button;
    observation.flags = chargerStatus.faults;
    observation.freshGauge = (freshGauge || recent) && batteryAvailable;
    observation.batteryPresent = batterySample.present;
    observation.millivolts = batterySample.voltageMillivolts;
    observation.gaugeFlags = batterySample.flags;
    observation.monitoringLost = batteryProfileVerified && batteryFlowConfirmed &&
                                 batteryRestoreChargingAllowed && batteryHasSample &&
                                 (gaugeHealth.lost() || !recent || !charger.ready() ||
                                  !chargerStatusValid);
    const auto previousReasons = batterySafety.currentReasons();
    const auto previousDialog = batterySafety.dialog();
    const bool newlyLocked = batterySafety.observe(dentaku::battery::safetyReasons(observation));
    if (newlyLocked)
        persistBatterySafetyLock();
    if (previousReasons != batterySafety.currentReasons() || newlyLocked)
        console.printf(
            "BATTERY_SAFETY observation=0x%x saved=0x%x charger_valid=%u stat1=0x%02x flags=0x%02x gauge_fresh=%u gauge_flags=0x%04x gauge_temp_deci_k=%u\n",
            batterySafety.currentReasons(), batterySafety.reasons(),
            unsigned(observation.chargerValid), observation.stat1, observation.flags,
            unsigned(observation.freshGauge), observation.gaugeFlags,
            unsigned(batterySample.temperatureDeciKelvin));
    if (batterySafety.shutdownPending()) {
        enterBatterySafetyShutdown();
        return;
    }
    if ((newlyLocked || previousDialog != batterySafety.dialog()) && displayReady)
        redraw();
}
void handleBatterySafetyKey(unsigned key) {
    using Dialog = dentaku::battery::BatterySafety::Dialog;
    if (key == 5 || key == 10 || key == 41 || key == 42) {
        batterySafety.cancel();
        redraw();
        return;
    }
    if (key != 57)
        return;
    if (batterySafety.dialog() == Dialog::Shutdown) {
        batterySafety.confirmShutdown();
        enterBatterySafetyShutdown();
        return;
    }
    serviceBattery(true);
    const bool healthy = batteryChargingApprovalHealthy();
    if (!batterySafety.mayApprove(healthy)) {
        redraw();
        return;
    }
    // Keep the driver interlocked until all persistence operations succeed.
    if (settings.putBool("batChargeOn", true) != 1)
        return;
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    if (settings.putBool("devUsbOnly", false) != 1)
        return;
#endif
    if (settings.putBool("batDbgPend", false) != 1 || settings.getBool("batDbgPend", true))
        return;
    if (settings.putUInt("batSafLock", 0) != sizeof(std::uint32_t))
        return;
    if (!batterySafety.approve(healthy))
        return;
    retainedBatterySafety = 0;
    batteryRestoreChargingAllowed = true;
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    prototypeUsbOnly = false;
#endif
    charger.setChargeInterlock(false);
    if (!charger.setChargingAllowed(true)) {
        batterySafety.restore(dentaku::battery::MonitoringLost);
        charger.setChargeInterlock(true);
        batteryRestoreChargingAllowed = false;
        retainedBatterySafety = 0x42530000u | batterySafety.reasons();
        settings.putUInt("batSafLock", batterySafety.reasons());
        settings.putBool("batChargeOn", false);
    }
    redraw();
}
void serviceBattery(bool force) {
    if (board::prototype || batterySafetyShutdownWaiting)
        return;
    const auto now = millis();
    bool fresh = false;
    if (!batteryPolled ||
        now - lastBatteryPoll >= (batteryRetryPending ? dentaku::battery::gaugeRetryMs
                                                      : dentaku::battery::gaugePollMs) ||
        (force && now - lastBatteryPoll >= dentaku::battery::gaugeRetryMs)) {
        batteryPolled = true;
        lastBatteryPoll = now;
        if (rtcBusStarted && !batteryIdentified) {
            // TI DEVICE_TYPE query only; never unseal, reset, change chemistry,
            // or rewrite the gauge's battery profile while displaying status.
            const std::uint8_t command[]{0x01, 0x00};
            std::uint8_t reply[2]{};
            if (batteryBus.writeBlock(0x00, command, sizeof(command))) {
                delay(2);
                if (batteryBus.readBlock(0x00, reply, sizeof(reply))) {
                    batteryDeviceType = std::uint16_t(reply[0]) | (std::uint16_t(reply[1]) << 8);
                    batteryIdentified = batteryDeviceType == 0x0427;
                }
            }
        }
        const bool readOk = rtcBusStarted && batteryIdentified && batteryGauge.read(batterySample);
        if (readOk) {
            batteryAvailable = batteryHasSample = true;
            gaugeHealth.success();
            batteryRetryPending = false;
            lastBatterySuccess = now;
            ++batterySampleSequence;
            fresh = true;
        } else {
            const auto error = batteryBus.lastError();
            const auto age = now - lastBatterySuccess;
            gaugeHealth.failure(error);
            batteryRetryPending = gaugeHealth.retry(error);
            // A cached display must never authorize charging or a diagnostic probe.
            batteryAvailable = dentaku::battery::canDeferGaugeRead(error, batteryHasSample, age);
            const bool busy = error == dentaku::i2c::RegisterBusError::LockBusy;
            if (busy)
                ++batteryBusyReads;
            else
                ++batteryFailedReads;
            console.printf("BATTERY_READ %s error=%u tx_status=%u age_ms=%u available=%u\n",
                           busy ? "deferred" : (batteryRetryPending ? "retry" : "failed"), unsigned(error),
                           unsigned(batteryBus.lastTransmissionStatus()),
                           unsigned(batteryHasSample ? age : 0), unsigned(batteryAvailable));
        }
    }
    serviceBatterySafety(fresh);
    if (batterySafetyShutdownWaiting)
        return;
    const bool onBattery = charger.ready() && chargerStatusValid &&
                           !chargerStatus.adapterPresent() && batteryAvailable &&
                           batterySample.present && batterySample.plausibleVoltage;
    if (onBattery) {
        if (!batteryOnlyActive) {
            batteryOnlyActive = true;
            batteryOnlySince = now;
            ++batteryOnlySessions;
        }
        batteryOnlyLongestMs =
            std::max(batteryOnlyLongestMs, std::uint32_t(now - batteryOnlySince));
        if (!batteryOnlyMinimumMv || batterySample.voltageMillivolts < batteryOnlyMinimumMv)
            batteryOnlyMinimumMv = batterySample.voltageMillivolts;
    } else if (batteryOnlyActive) {
        batteryOnlyLongestMs =
            std::max(batteryOnlyLongestMs, std::uint32_t(now - batteryOnlySince));
        batteryOnlyActive = false;
    }
    if (fresh && onBattery && now - batteryOnlySince >= 5000u &&
        batterySample.averageCurrentMilliamps < -5)
        batteryDischargeNegativeSamples = std::min(100u, batteryDischargeNegativeSamples + 1);
    const unsigned chargeState = (chargerStatus.charger >> 5) & 3u;
    if (fresh && chargerStatusValid && chargerStatus.adapterPresent() &&
        charger.chargingEnabled() && (chargeState == 1u || chargeState == 2u) &&
        batterySample.averageCurrentMilliamps > 5)
        batteryChargePositiveSamples = std::min(100u, batteryChargePositiveSamples + 1);
    if (batteryChargeProbeActive) {
        const auto elapsed = now - batteryChargeProbeStarted;
        if (fresh && elapsed >= 5000u)
            batteryChargeProbeNegativeSamples = batterySample.averageCurrentMilliamps < -5
                                                    ? batteryChargeProbeNegativeSamples + 1
                                                    : 0;
        const auto faultMask = dentaku::battery::probeFaultMask(
            {batteryAvailable && batterySample.present && batterySample.plausibleVoltage,
             chargerStatusValid, charger.ready(), chargerStatus.faults, chargerStatus.button,
             batterySample.voltageMillivolts, batterySample.temperatureDeciKelvin,
             batterySample.flags});
        if (faultMask || batteryChargeProbeNegativeSamples >= 3) {
            console.printf(
                "BATTERY_PROBE_FAULT mask=0x%03x read_error=%u tx_status=%u available=%u status_valid=%u ready=%u stat0=0x%02x stat1=0x%02x flags=0x%02x mv=%u temp_deci_k=%u age_ms=%u negative=%u\n",
                unsigned(faultMask), unsigned(batteryBus.lastError()),
                unsigned(batteryBus.lastTransmissionStatus()), unsigned(batteryAvailable),
                unsigned(chargerStatusValid), unsigned(charger.ready()),
                unsigned(chargerStatus.charger), unsigned(chargerStatus.button),
                unsigned(chargerStatus.faults), unsigned(batterySample.voltageMillivolts),
                unsigned(batterySample.temperatureDeciKelvin),
                unsigned(batteryHasSample ? now - lastBatterySuccess : 0),
                batteryChargeProbeNegativeSamples);
            batteryFlowConfirmed = false;
            settings.putBool("batFlowOk", false);
            stopBatteryChargeProbe(faultMask ? "power_or_gauge_error" : "negative_current");
            if (batterySafety.observe(dentaku::battery::MonitoringLost))
                persistBatterySafetyLock();
        } else if (elapsed >= 60000u || !chargerStatus.adapterPresent()) {
            if (!stopBatteryChargeProbe(elapsed >= 60000u ? "timeout" : "usb_removed"))
                powerOffRequested = true;
        }
    }
    auto displaySample = batterySample;
    displaySample.socReady =
        displaySample.socReady && batteryProfileVerified && batteryFlowConfirmed;
    const bool cachedDisplay = batteryRetryPending && batteryHasSample && !gaugeHealth.lost() &&
                               now - lastBatterySuccess < dentaku::battery::gaugeMaxAgeMs;
    auto indicator = dentaku::battery::makeBatteryIndicator(
        displaySample, batteryAvailable || cachedDisplay, chargerStatus, charger.ready() && chargerStatusValid,
        charger.chargingEnabled());
    // Percentage is trusted only after the profile and physical flow checks.
    const auto completion = chargeCompletion.update(
        fresh, indicator.percentageValid, indicator.percent, (batterySample.flags & 0x0200u) != 0,
        chargerStatusValid && chargerStatus.adapterPresent(), charger.chargingEnabled(),
        chargeState, batteryRestoreChargingAllowed);
    if (completion != dentaku::platform::ChargeCompletionGuard::Action::None) {
        const bool resume = completion == dentaku::platform::ChargeCompletionGuard::Action::Resume;
        if (!charger.setChargingAllowed(resume && !batterySafety.locked()))
            throw std::runtime_error("Battery charge completion control failed");
        console.printf("BATTERY_FULL hold=%u charging=%u\n", unsigned(chargeCompletion.held()),
                       unsigned(charger.chargingEnabled()));
    }
    if (chargeCompletion.held() && chargerStatusValid && chargerStatus.adapterPresent() &&
        batterySample.averageCurrentMilliamps >= -5)
        indicator.flow = dentaku::ui::BatteryFlow::Full;
    indicator.chargeLocked = batterySafety.locked();
    const bool wasWarning = lowBattery.warningActive();
    const auto protection =
        lowBattery.update(indicator, fresh, chargerStatusValid && chargerStatus.adapterPresent());
    if (protection.lockChanged) {
        retainedLowBatteryLock = lowBattery.locked() ? 0x4c4f5731u : 0;
        lowBatteryLockedAt = lowBattery.locked() ? now : 0;
        if (settings.putBool("batLowLock", lowBattery.locked()) != 1)
            console.println("BATTERY_LOW lock persistence failed; runtime restriction retained");
        if (!lowBattery.locked())
            console.println("BATTERY_LOW recovered; normal operation enabled");
    }
    if (protection.shutdownRequested) {
        shutdownConfirmation.cancel();
        lowBatteryShutdownPending = true;
        powerOffRequested = true;
        console.println("BATTERY_LOW critical; forced Ship requested");
    }
    if (protection.warningOpened)
        console.println("BATTERY_LOW warning; EXE acknowledges");
    const bool changed = !indicator.samePresentation(shell.battery);
    shell.battery = indicator;
    if (!powerSuspended && displayReady &&
        (wasWarning != lowBattery.warningActive() || protection.lockChanged ||
         (lowBattery.chargeOnly() && changed))) {
        redraw();
        return;
    }
    if (!changed || animationUse != AnimationUse::None)
        return;
    if (!powerSuspended && displayReady &&
        batterySafety.dialog() == dentaku::battery::BatterySafety::Dialog::None && !calibrating &&
        !calibrationTesting && !shutdownConfirmation.active && !powerOffRequested &&
        !shutdownGifPending) {
        header("");
        canvas.flush(lcd, 0, 0, board::width, dentaku::ui::ShellGeometry::headerHeight);
    }
}
void serviceBoardPower() {
    if (board::prototype || powerSuspended)
        return;
    const auto now = millis();
    if (!charger.ready()) {
        chargerStatusValid = false;
        if (now - lastPowerRetry >= 5000) {
            lastPowerRetry = now;
            if (charger.begin(true, usbChargingAllowed(false))) {
                powerStartedAt = now;
                console.println("BQ25186 recovered; configured USB budget preserved");
            }
        }
        return;
    }
    bool interrupt = false;
    portENTER_CRITICAL(&powerIrqMux);
    interrupt = powerIrqPending;
    powerIrqPending = false;
    portEXIT_CRITICAL(&powerIrqMux);
    if (interrupt || now - lastPowerPoll >= 250) {
        lastPowerPoll = now;
        if (!charger.readStatus(chargerStatus)) {
            chargerStatusValid = false;
            console.println("BQ25186 read failed; power key disabled until recovery");
            return;
        }
        chargerStatusValid = true;
        serviceBatterySafety(false);
        if (batterySafetyShutdownWaiting)
            return;
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
        const bool testingKey = powerKeyTestUntil != 0 && std::int32_t(powerKeyTestUntil - now) > 0;
        if (testingKey && (chargerStatus.button & 3))
            console.printf("POWER_KEY_EVENT status0=0x%02x status1=0x%02x wake1=%u wake2=%u\n",
                           unsigned(chargerStatus.charger), unsigned(chargerStatus.button),
                           unsigned((chargerStatus.button >> 1) & 1),
                           unsigned(chargerStatus.button & 1));
        if (!testingKey && !batterySafety.locked() && !shutdownConfirmation.active &&
            chargerStatus.powerKeyHeld() && now - powerStartedAt >= 3000)
            powerOffRequested = true;
#else
        if (!batterySafety.locked() && !shutdownConfirmation.active &&
            chargerStatus.powerKeyHeld() && now - powerStartedAt >= 3000)
            powerOffRequested = true;
#endif
    }
    // Keep the configured USB budget while flushing SD and displaying the
    // shutdown image. requestShip() reduces it only after these operations.
    if (!charger.setUsbBudget(usbChargingAllowed(false))) {
        if (!lowBatteryShutdownPending)
            throw std::runtime_error("Charging configuration failed; check BQ25186");
        console.println("BATTERY_LOW USB budget update failed; emergency stop still pending");
    }
    // At a locked boot, show the charge request briefly, then avoid draining
    // the depleted cell if no adapter has been connected.
    if (lowBattery.chargeOnly() && !chargerStatus.adapterPresent() &&
        now - lowBatteryLockedAt >= 5000u)
        lowBatteryShutdownPending = powerOffRequested = true;
    if (lowBatteryShutdownPending) {
        if (std::int32_t(now - lowBatteryShipRetryAt) < 0)
            return;
        // Critical shutdown must not wait indefinitely for CAS or a host eject.
        // Stop accepting storage I/O; save only when no worker owns the state.
        if (usbStorage.session.active && !usbStorage.stopCard())
            console.println("BATTERY_LOW USB stop incomplete; continuing emergency stop");
        if (cardReady && !shell.busy && !graphCompilePending && !graphTools.busy) {
            try {
                archiveRamHistory();
            } catch (...) {
                console.println("BATTERY_LOW history save failed; continuing emergency stop");
            }
        }
        if (displayReady) {
            lowBattery.paintChargeOnly(canvas, shell);
            canvas.flush(lcd);
        }
        backlight.turnOff();
        if (!powerSequence.begin(charger, chargerStatus.adapterPresent())) {
            // Remain locked with the LCD off; retry without enabling any app.
            lowBatteryLockedAt = now;
            lowBatteryShipRetryAt = now + 5000u;
            console.println("BATTERY_LOW Ship command failed; retrying");
            return;
        }
        lowBatteryShutdownPending = false;
        powerOffRequested = false;
        powerWakeRequest.clear();
        powerSuspended = true;
        lastPowerPoll = millis();
        console.println(
            powerSequence.issued()
                ? "POWER_OFF ship requested"
                : "POWER_OFF USB attached; Ship pending until USB removal; hold POWER to resume");
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
        if (powerSequence.issued())
            tud_disconnect();
        invalidateUsbInput();
#endif
        return;
    }
    if ((!powerOffRequested && !shutdownGifPending) || shell.busy || graphCompilePending ||
        graphTools.busy)
        return;
    if (!shutdownGifPending) {
        powerOffRequested = false;
        if (usbStorage.session.active)
            throw std::runtime_error("Eject USB SD before powering off");
        shutdownHadCard = cardReady;
        try {
            if (cardReady) {
                if (!archiveRamHistory() || !shell.history().empty())
                    throw std::runtime_error("Power off cancelled: history save failed");
                const auto &advancedEditor = advancedActive ? editor : inactiveEditor;
                if ((!advancedEditor.root().children.empty() || !workspace.parameters().empty()) &&
                    !checkpointWorkspace(!advancedActive))
                    throw std::runtime_error(
                        "Power off cancelled: finish/save Advanced expression");
            }
            shutdownGifPending = true;
            stopScreenAnimation(false);
            if (!beginScreenAnimation(AnimationUse::Shutdown)) {
                if (powerSuspended || batterySafetyShutdownWaiting) {
                    shutdownGifPending = false;
                    return;
                }
                showShutdownImage();
                shutdownFallbackUntil = millis() + 1000u;
            }
            return;
        } catch (...) {
            shutdownGifPending = false;
            stopScreenAnimation(false);
            redraw();
            throw;
        }
    }
    if (screenAnimation.active() || animationUse == AnimationUse::TvOff ||
        (shutdownFallbackUntil && std::int32_t(now - shutdownFallbackUntil) < 0))
        return;
    shutdownGifPending = false;
    shutdownFallbackUntil = 0;
    powerOffRequested = false;
    if (usbStorage.session.active)
        throw std::runtime_error("Eject USB SD before powering off");
    // Animation completed with its final frame delay. Storage still belongs
    // exclusively to the calculator; only now close it and request Ship.
    const bool hadCard = shutdownHadCard;
    try {
        if (cardReady) {
            endStorage();
            cardReady = false;
        }
        backlight.turnOff();
        // Consume old RC button flags so the press that shut us down cannot
        // immediately wake the still-powered USB prototype again.
        if (!charger.readStatus(chargerStatus))
            throw std::runtime_error("Power off cancelled: button status unavailable");
        if (!powerSequence.begin(charger, chargerStatus.adapterPresent()))
            throw std::runtime_error("Power off cancelled: BQ25186 command not acknowledged");
    } catch (...) {
        powerSequence = dentaku::power::ShipSequence{};
        if (hadCard && !cardReady)
            mountCard();
        if (shell.backlightAvailable)
            backlight.setLevel(shell.brightness);
        showScreen(advancedActive ? dentaku::ui::Screen::Advanced : dentaku::ui::Screen::Calculate);
        throw;
    }
    powerWakeRequest.clear();
    powerSuspended = true;
    lastPowerPoll = millis();
    console.println(
        powerSequence.issued()
            ? "POWER_OFF ship requested"
            : "POWER_OFF USB attached; Ship pending until USB removal; hold POWER to resume");
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
    // Keep USB configured while VIN supplies SYS. This preserves its permitted
    // input budget and normal pushbutton detection until physical Ship entry.
    if (powerSequence.issued())
        tud_disconnect();
    invalidateUsbInput();
#endif
    backlight.turnOff();
}
void servicePowerWake() {
    if (batterySafetyShutdownWaiting) {
        // Never allow a POWER event, uploader recovery, or normal Ship wake
        // path to cancel a safety Shutdown while VIN is still attached.
        if (!batterySafetyShutdownIssued && std::int32_t(millis() - batterySafetyRetryAt) >= 0) {
            batterySafetyRetryAt = millis() + 1000u;
            charger.setChargeInterlock(true);
            if (!charger.ready())
                charger.begin(false);
            batterySafetyShutdownIssued = charger.requestShutdown();
        }
        return;
    }
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    // Only the explicitly enabled diagnostic keeps CDC alive while off.
    // Permit status reads and the prototype's uploader recovery command.
    if (powerSuspendDiagnostics && inputEvents) {
        InputEvent event;
        if (xQueueReceive(inputEvents, &event, 0) == pdTRUE && event.kind == InputKind::Command) {
            const std::string command(event.text);
            if (command == "info" || command == "powerstatus" ||
                command == "powerkey chargeprobe" || command == "dev bootloader") {
                try {
                    dispatch(command);
                } catch (const std::exception &e) {
                    console.printf("ERROR %s\n", e.what());
                }
            }
        }
    }
#endif
    // With VIN present the MCU can remain powered after a Ship request.
    // A real battery-only Ship cutoff wakes through TS/MR and cold-boots;
    // this path handles the still-powered case using the same WAKE2 press.
    if (board::prototype)
        return;
    bool adapterPresent = chargerStatus.adapterPresent();
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
    adapterPresent = usbLink.present();
#endif
    if (charger.ready()) {
        // A failed budget update must not prevent observing or retrying WAKE2.
        // begin(false) can also leave a ready driver without a charge profile.
        if (charger.chargingProfile())
            charger.setUsbBudget(usbChargingAllowed(false));
        // Ship entry is deferred only while the adapter supplies SYS. With a
        // battery this command cuts SYS when USB is removed; without one the
        // removal itself removes power. No Shutdown or hardware reset command.
        if (!powerWakeRequest.pending())
            powerSequence.service(charger, adapterPresent);
    }
    if (millis() - lastPowerPoll < 250u)
        return;
    bool interrupt = false;
    portENTER_CRITICAL(&powerIrqMux);
    interrupt = powerIrqPending;
    powerIrqPending = false;
    portEXIT_CRITICAL(&powerIrqMux);
    if (!interrupt && millis() - lastPowerPoll < 1000u)
        return;
    lastPowerPoll = millis();
    dentaku::power::Status status;
    const bool statusRead = charger.readStatus(status);
    chargerStatusValid = statusRead;
    if (statusRead)
        chargerStatus = status;
    serviceBattery(false);
    if (batterySafetyShutdownWaiting || !powerSuspended)
        return;
    if (statusRead)
        powerWakeRequest.observe(status);
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    if (powerSuspendDiagnostics && statusRead && (status.button & 3u))
        console.printf("POWER_WAKE_EVENT status1=0x%02x wake1=%u wake2=%u\n",
                       unsigned(status.button), unsigned((status.button >> 1) & 1u),
                       unsigned(status.button & 1u));
    static std::uint32_t lastDiagnostic = 0;
    if (powerSuspendDiagnostics && millis() - lastDiagnostic >= 1000u) {
        lastDiagnostic = millis();
        std::uint8_t control = 0;
        const bool controlRead = chargerBus.read(0x09, control);
        console.printf(
            "POWER_WAIT read=%u ready=%u status0=0x%02x status1=0x%02x control_read=%u ship_rst=0x%02x wake_pending=%u\n",
            unsigned(statusRead), unsigned(charger.ready()), unsigned(status.charger),
            unsigned(status.button), unsigned(controlRead), unsigned(control),
            unsigned(powerWakeRequest.pending()));
    }
#endif
    // REG01 is read-to-clear. Retain the request across any transient I2C,
    // profile-recovery or Ship-cancel failure and retry the same button press.
    if (!powerWakeRequest.tryResume(charger, powerSequence, usbChargingAllowed(false)))
        return;
    retainedPowerWake = 0x50575231u;
    // Start with fresh USB, input queues, SD state and the saved workspace.
    // Do not issue BQ hardware reset or substitute Shutdown mode for Ship.
    esp_restart();
}
} // namespace
void dentakuSetup() {
    bootTiming.begin = millis();
    powerButtonResume = esp_reset_reason() == ESP_RST_SW && retainedPowerWake == 0x50575231u;
    retainedPowerWake = 0;
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    dentaku::diagnostic::beginPanicCapture();
#endif
    previousDiagnosticValid = retainedDiagnosticMagic == 0x44544731u;
    if (previousDiagnosticValid) {
        previousWorkerStage = retainedWorkerStage;
        previousUiStage = retainedUiStage;
    }
    retainedDiagnosticMagic = 0x44544731u;
    retainedWorkerStage = retainedUiStage = 0;
    if (!board::configured()) {
        // No guessed UART or peripheral pins are activated. Configure the root pins file.
        return;
    }
    if (board::lcdLed >= 0) {
        // Keep a controllable backlight dark until the startup frame is ready.
        digitalWrite(board::lcdLed, LOW);
        pinMode(board::lcdLed, OUTPUT);
    }
    if constexpr (dentaku::config::p4) {
        // LCD VCC is not switchable. Hold reset during power settling.
        digitalWrite(board::lcdReset, LOW);
        pinMode(board::lcdReset, OUTPUT);
        lcdResetHeldAt = millis();
    }
    if (board::usbPhyOff >= 0) {
        digitalWrite(board::usbPhyOff, LOW);
        pinMode(board::usbPhyOff, OUTPUT);
    }
    console.setRxBufferSize(dentaku::config::serialRxBytes);
    usbStorage.attachFlash(flashStorage);
    const bool storageUsbReady = usbStorage.begin();
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
    pinMode(board::usbDetect, INPUT); // External divider; never pull it to 3.3V.
    usbLink.begin(digitalRead(board::usbDetect) == HIGH, millis());
    console.setTxTimeoutMs(10);
    console.enableReboot(DENTAKU_USB_DEV_REBOOT != 0); // Production stays OFF.
    USB.onEvent(usbEvent);
    console.onEvent(usbEvent);
    // P4's Arduino default is the same serial "0" for every unit. Set the
    // stable factory identity before enumeration so two boards can coexist.
    std::array<std::uint8_t, 6> usbMac{};
    if (esp_efuse_mac_get_default(usbMac.data()) == ESP_OK) {
        const auto serial = dentaku::platform::usbSerialFromMac(usbMac);
        USB.serialNumber(serial.data()); // USB copies the string here.
    }
    USB.productName("Dentaku CDC + Drive");
    USB.usbAttributes(0);
    USB.usbPower(500);
    console.begin(115200);
    usbReady = USB.begin(); // Also required with our custom P4 app_main.
    if (usbReady && !usbLink.present())
        tud_disconnect();
#else
    console.begin(115200, SERIAL_8N1, board::uartRx, board::uartTx);
    USB.productName("Dentaku SD");
    USB.usbAttributes(0);
    USB.usbPower(500);
    USB.begin(); // Native MSC; experimental console still uses UART/USB bridge.
    // The console bridge is already enumerated; native MSC need not be awaited.
#endif
    if (!storageUsbReady)
        console.println("USB_SD initialization failed; local calculator remains available");
    markBootStage("usb", bootTiming.usb); // Never wait for a host or DTR.
    if (board::batteryAlert >= 0)
        pinMode(board::batteryAlert, INPUT);
    if (board::rtcFout >= 0)
        pinMode(board::rtcFout, INPUT);
    for (int pin : {board::lcdCs, board::touchCs}) {
        digitalWrite(pin, HIGH);
        pinMode(pin, OUTPUT);
    }
    pinMode(board::touchIrq, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(board::touchIrq), touchInterrupt, FALLING);
    // Also capture a finger already held down when the handler is attached.
    if (digitalRead(board::touchIrq) == LOW) {
        portENTER_CRITICAL(&touchIrqMux);
        touchIrqPending = true;
        portEXIT_CRITICAL(&touchIrqMux);
    }
    for (int pin : {board::sdCs, board::modeButton, board::actionButton})
        if (pin >= 0) {
            if (pin == board::sdCs) {
                digitalWrite(pin, HIGH);
                pinMode(pin, OUTPUT);
            } else
                pinMode(pin, INPUT_PULLUP);
        }
    if (board::sdDetect >= 0)
        pinMode(board::sdDetect, INPUT_PULLUP);
    if (board::keypadIrq >= 0)
        pinMode(board::keypadIrq, INPUT_PULLUP);
    if (board::keypadReset >= 0) {
        digitalWrite(board::keypadReset, LOW);
        pinMode(board::keypadReset, OUTPUT);
        delayMicroseconds(200); // TI: >=120 us RESET low and recovery.
        digitalWrite(board::keypadReset, HIGH);
        delay(1);
    }
    if (!board::prototype) {
        Wire.setTimeOut(20);
        rtcBusStarted = Wire.begin(board::i2cSda, board::i2cScl, board::i2cClockHz);
        keypadReady = rtcBusStarted && keypad.begin();
        rtcPresent = rtcBusStarted && rtc.begin();
        console.println(keypadReady ? "TCA8418 ready: 7 rows, 10 columns, 57 physical keys"
                                    : "TCA8418 unavailable; serial/touch remain usable");
        if (board::chargerIrq >= 0) {
            pinMode(board::chargerIrq, INPUT_PULLUP);
            attachInterrupt(digitalPinToInterrupt(board::chargerIrq), powerInterrupt, FALLING);
        }
        powerStartedAt = lastPowerRetry = millis();
        console.println(charger.begin(true)
                            ? "BQ25186 ready: 4.19V/300mA, USB budget controlled; KEY65 saved ship"
                            : "BQ25186 unavailable; charging setup/power key disabled");
    } else
        console.println("Prototype LCD wiring: GPIO MODE/EXE; TCA8418 disabled");
    settings.begin(dentaku::config::ili9488 ? "dentaku-3520" : "dentaku-2807", false);
    dentaku::platform::IdentityStore identityStore;
    deviceInfoView.identity = dentaku::identity::readIdentity(identityStore);
    deviceInfoView.chipModel = std::string(ESP.getChipModel()) + " rev " +
                               std::to_string(ESP.getChipRevision() / 100) + "." +
                               std::to_string(ESP.getChipRevision() % 100);
    std::array<std::uint8_t, 6> identityMac{};
    if (esp_efuse_mac_get_default(identityMac.data()) == ESP_OK)
        deviceInfoView.chipId = dentaku::platform::usbSerialFromMac(identityMac).data();
    const auto retainedSafety = (retainedBatterySafety & 0xffff0000u) == 0x42530000u
                                    ? unsigned(retainedBatterySafety & 0xffffu)
                                    : 0u;
    batterySafety.restore(settings.getUInt("batSafLock", 0) | retainedSafety |
                          (settings.getBool("batDbgPend", false)
                               ? unsigned(dentaku::battery::ConfigurationIncomplete)
                               : 0u));
    charger.setChargeInterlock(batterySafety.locked());
    rtcOffsetMinutes = std::clamp(int(settings.getShort("rtcOffset", 540)), -840, 840);
    batteryProfileEnabled = settings.getUChar("batProfileV", 0) == 1;
    lowBattery.restore(settings.getBool("batLowLock", false) ||
                       (esp_reset_reason() == ESP_RST_SW && retainedLowBatteryLock == 0x4c4f5731u));
    lowBatteryLockedAt = lowBattery.locked() ? millis() : 0;
    batteryFlowConfirmed = batteryProfileEnabled && settings.getBool("batFlowOk", false);
    shell.usbAdapterPower = settings.getBool("usbAdapter", false);
#if DENTAKU_WIRING == DENTAKU_WIRING_PCB
    knownUsbAdapter = shell.usbAdapterPower;
#endif
    batteryRestoreChargingAllowed =
        settings.getBool("batChargeOn", false) && !batterySafety.locked();
    batteryProfileRestorePending = batteryProfileEnabled;
    if (!charger.setChargingAllowed(false))
        console.println("Battery profile pending; charging disable failed");
    if (!board::prototype && charger.ready()) {
        const unsigned current = settings.getUShort("batDebugMa", 300);
        if (!dentaku::battery::debug::validChargeCurrent(current) ||
            !charger.setChargeCurrent(current)) {
            batteryRestoreChargingAllowed = false;
            console.println("Debug charge setting invalid/unverified; charging remains disabled");
        }
    }
#if CONFIG_IDF_TARGET_ESP32P4 && DENTAKU_USB_DEV_REBOOT
    prototypeUsbOnly = settings.getBool("devUsbOnly", false);
    if (batteryProfileEnabled)
        batteryRestoreChargingAllowed = batteryRestoreChargingAllowed && !prototypeUsbOnly;
    prototypeLowLoad = settings.getBool("devLowLoad", false);
    if (prototypeLowLoad && !setCpuFrequencyMhz(180))
        console.println("Prototype low-load CPU setting unsupported");
    if (prototypeUsbOnly && !charger.setChargingAllowed(false))
        console.println("Prototype USB-only charging policy failed; charging disabled on error");
#endif
    internalStorageSelected = settings.getBool("internalDrive", false);
    flashStorage.setInitialized(settings.getBool("internalReady", false));
    shell.internalStorage = internalStorageSelected;
    usbStorage.setSource(internalStorageSelected);
    spi.begin(board::spiClock, board::spiMiso, board::spiMosi, -1);
    // Apply the host's actual USB configuration before optional card startup;
    // do not leave an already-configured device at the pre-enumeration budget.
    serviceUsbLink();
    if (charger.ready() && !charger.setUsbBudget(usbChargingAllowed(false)))
        console.println("Initial storage USB power budget failed");
    chargerStatusValid = charger.ready() && charger.readStatus(chargerStatus);
    serviceBattery(true);
    prepareBatteryBeforeDisplay();
    if (batterySafetyShutdownWaiting)
        return;
    markBootStage("power", bootTiming.power);
    mountCard();
    markBootStage("storage", bootTiming.storage);
    if (!psramFound() || ESP.getPsramSize() < dentaku::config::requiredPsram || !canvas.begin()) {
        report("Expected PSRAM capacity not available");
        return;
    }
    graphBackground = static_cast<uint16_t *>(
        heap_caps_malloc(board::width * board::height * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!graphBackground) {
        report("Graph buffer allocation failed");
        return;
    }
    engine.configureResultCache(dentaku::config::casCacheEntries, dentaku::config::casCacheBytes);
    calculationRequests = xQueueCreate(1, sizeof(CalculationJob *));
    calculationResults = xQueueCreate(1, sizeof(CalculationJob *));
    graphRequests = xQueueCreate(1, sizeof(GraphAnalysisJob *));
    graphResults = xQueueCreate(1, sizeof(GraphAnalysisJob *));
    graphCompileRequests = xQueueCreate(1, sizeof(GraphCompileJob *));
    graphCompileResults = xQueueCreate(1, sizeof(GraphCompileJob *));
    if (!calculationRequests || !calculationResults || !graphRequests || !graphResults ||
        !graphCompileRequests || !graphCompileResults ||
        xTaskCreatePinnedToCore(calculationWorker, "dentaku-cas", dentaku::config::casStackBytes,
                                nullptr, 0, &calculationWorkerHandle,
                                dentaku::config::casCore) != pdPASS) {
        report("CAS worker allocation failed");
        return;
    }
    inputEvents = xQueueCreate(dentaku::config::inputQueueEntries, sizeof(InputEvent));
    inputKeyEvents = xQueueCreate(dentaku::config::inputKeyQueueEntries, sizeof(std::uint8_t));
    if (!inputEvents || !inputKeyEvents ||
        xTaskCreatePinnedToCore(inputWorker, "dentaku-input", 8192, nullptr,
                                dentaku::config::inputPriority, &inputWorkerHandle,
                                dentaku::config::inputCore) != pdPASS)
        report("Input worker allocation failed");
    else if (board::keypadIrq >= 0) {
        attachInterrupt(digitalPinToInterrupt(board::keypadIrq), keypadInterrupt, FALLING);
        // Include a press already pending when the handler was installed.
        if (digitalRead(board::keypadIrq) == LOW)
            xTaskNotifyGive(inputWorkerHandle);
    }
    markBootStage("workers", bootTiming.workers);
    if constexpr (dentaku::config::p4) {
        console.printf("LCD_START minimum_reset_ms=%u at_ms=%u\n",
                       unsigned(dentaku::config::lcdPowerSettleMs), unsigned(millis()));
        while (millis() - lcdResetHeldAt < dentaku::config::lcdPowerSettleMs) {
            // Continue USB attach/detach handling and apply the existing USB
            // budget during settling. Never wait for a host, DTR or a battery.
            serviceUsbLink();
            if (charger.ready() && !charger.setUsbBudget(usbChargingAllowed(false)))
                console.println("LCD_START charging configuration failed");
            delay(10);
        }
        console.printf("LCD_INIT at_ms=%u\n", unsigned(millis()));
    }
    lcd.begin(board::lcdClockHz);
    lcd.setRotation(dentaku::config::lcdRotation);
    markBootStage("lcd", bootTiming.lcd);
    displayReady = true;
    // Drivers, transfer buffers and task stacks are ready on both boards.
    // Prefer PSRAM before the first calculation, not only after changing apps.
    restoreNormalAllocator();
    loadNamedMemory();
    archiveRamHistory();
    shell.light = settings.getBool("light", false);
    shell.largeMath = settings.getBool("large", false);
    shell.cursorBlink = settings.getBool("blink", true);
    shell.idleGifSeconds = settings.getUInt("idleGifSecs", 300);
    if (shell.idleGifSeconds != 0 && shell.idleGifSeconds != 30 && shell.idleGifSeconds != 60 &&
        shell.idleGifSeconds != 120 && shell.idleGifSeconds != 300 && shell.idleGifSeconds != 600 &&
        shell.idleGifSeconds != 1800)
        shell.idleGifSeconds = 300;
    batteryEndurance.interrupted = settings.getBool("batTestActive", false);
    batteryEndurance.path = settings.getString("batTestPath", "").c_str();
    batteryEndurance.minutes = settings.getUShort("batTestMins", 60);
    batteryEndurance.reason = settings.getString("batTestReason", "").c_str();
    batteryEndurance.complete = settings.getUChar("batTestState", 0) == 3;
    batteryEndurance.failed = settings.getUChar("batTestState", 0) == 4;
    if (batteryEndurance.interrupted) {
        settings.putBool("batTestActive", false);
        batteryEndurance.reason = "previous test interrupted by reset";
        batteryEndurance.failed = true;
    }
    shell.brightness =
        dentaku::platform::backlight_detail::clampLevel(settings.getUChar("brightness", 10));
    auto notation = settings.getUChar("derivative", DENTAKU_DERIVATIVE_NOTATION);
    if (notation > 2)
        notation = 0;
    shell.derivativeNotation = notation;
    renderer.setDerivativeNotation(static_cast<dentaku::ui::DerivativeNotation>(notation));
    resultRenderer.setDerivativeNotation(static_cast<dentaku::ui::DerivativeNotation>(notation));
    shell.engineeringImaginary = settings.getBool("engineering", false);
    shell.certifiedNumbers = settings.getBool("certified", false);
    shell.certifiedDigits = settings.getUChar("digits", 32) == 48 ? 48 : 32;
    shell.degrees = settings.getBool("degrees", false);
    shell.piNumeric = settings.getBool("piNumeric", false);
    shell.decimalResults = settings.getBool("decimal", false);
    renderer.setEngineeringImaginary(shell.engineeringImaginary);
    resultRenderer.setEngineeringImaginary(shell.engineeringImaginary);
    updateTheme();
    if (settings.getBytesLength("touch") == sizeof(calibration))
        settings.getBytes("touch", &calibration, sizeof(calibration));
    try {
        if (settings.getBool("graphSaved", false)) {
            std::vector<dentaku::graph::CurveDefinition> saved(dentaku::config::graphFunctions);
            for (std::size_t i = 0; i < saved.size(); ++i) {
                const auto key = "graph" + std::to_string(i);
                auto &d = saved[i];
                d.first = settings.getString(key.c_str(), "").c_str();
                auto mode = settings.getUChar((key + "m").c_str(), 0);
                d.mode = static_cast<dentaku::graph::CurveMode>(mode <= 4 ? mode : 0);
                d.second = settings.getString((key + "y").c_str(), "").c_str();
                d.lower = settings.getString((key + "a").c_str(), "0").c_str();
                d.upper = settings.getString((key + "b").c_str(), "2*pi").c_str();
            }
            try {
                setGraphDefinitions(saved);
            } catch (const std::exception &) {
                setGraph("sin(x);1/x");
            }
        } else
            setGraph("sin(x);1/x");
        setupDemonstration = true;
        setDemo();
        setupDemonstration = false;
        status = shell.busy ? "Calculating..." : "Ready";
        showScreen(dentaku::ui::Screen::Home);
        // Full diagnostics/help remain available on demand, not on the boot path.
        if (!calibration.valid()) {
            calibrating = true;
            calibrationIndex = 0;
            touchArmed = true;
            calibrationScreen();
            console.println("Touch calibration: tap each cross and release; cancel to skip.");
        }
    } catch (const std::exception &error) {
        report(error.what());
    }
    // Read the image and send its complete frame while the backlight is dark.
    // Only then illuminate the panel; the visible hold starts after lighting.
    showStartupScreen();
    shell.backlightAvailable = backlight.begin(board::lcdLed, shell.brightness);
    console.printf("LCD_BACKLIGHT at_ms=%u level=%u ready=%u\n", unsigned(millis()),
                   unsigned(shell.brightness), unsigned(shell.backlightAvailable));
    bootTiming.backlight = millis();
    const auto startupShownAt = millis();
    while (millis() - startupShownAt < dentaku::config::startupImageHoldMs) {
        serviceUsbLink();
        if (charger.ready() && !charger.setUsbBudget(usbChargingAllowed(false)))
            break;
        delay(10);
    }
    if (calibrating)
        calibrationScreen();
    else
        redraw();
    console.printf("STARTUP_SCREEN done_ms=%u\n", unsigned(millis()));
    lastUserActivity = millis();
    markBootStage("ready", bootTiming.ready);
}
namespace {
// Only automatic idle can request normal Ship. Check after the input queues
// and touch handling so a wake event wins at the five-minute boundary.
void serviceIdleShip() {
    if (!automaticIdle || animationUse != AnimationUse::Idle ||
        millis() - automaticIdleSince < 300000u)
        return;
    if (usbStorage.session.active || shell.busy || graphCompilePending || graphTools.busy ||
        sdAppRunning || batteryEndurance.active() || batteryChargeProbeActive ||
        batterySafety.locked() || batterySafetyShutdownWaiting || powerSuspended ||
        lowBattery.warningActive() || lowBattery.chargeOnly() || shutdownConfirmation.active ||
        shutdownGifPending || powerOffRequested || !charger.ready() || !chargerStatusValid)
        return;
    if (!cardReady && (!shell.history().empty() || !workspace.parameters().empty() ||
                       !(advancedActive ? editor : inactiveEditor).root().children.empty()))
        return;
    stopScreenAnimation(false);
    lastUserActivity = millis();
    powerOffRequested = true;
    console.println("POWER_OFF automatic idle timeout");
}
void serviceActivityBacklight() {
    if (!shell.backlightAvailable || powerSuspended || batteryChargeProbeActive ||
        (batteryEndurance.running && batteryEndurance.clockTest()))
        return;
    const bool inhibited = batteryEndurance.active() || batterySafetyShutdownWaiting ||
        batterySafety.dialog() != dentaku::battery::BatterySafety::Dialog::None ||
        lowBattery.warningActive() || lowBattery.chargeOnly() || shutdownConfirmation.active ||
        shutdownGifPending || powerOffRequested || calibrating || calibrationTesting;
    const bool idleGif = animationUse == AnimationUse::Idle;
    const auto level = dentaku::platform::backlight_detail::activityLevel(
        shell.brightness, batteryOnlyActive, inhibited, idleGif, millis() - lastUserActivity);
    if (level == backlight.level())
        return;
    if (!backlight.setLevel(level)) {
        shell.backlightAvailable = false;
        console.println("BACKLIGHT PWM failed; fixed-on fallback");
        return;
    }
    if (level < shell.brightness) {
        if (idleGif)
            ++gifDimEntries;
        else
            ++dimEntries;
    }
}
} // namespace
void dentakuLoop() {
    serviceUsbLink();
    if (powerSuspended) {
        servicePowerWake();
        serviceBatteryDebug();
        delay(10);
        return;
    }
    if (!board::configured()) {
        delay(100);
        return;
    }
    try {
        serviceSdPresence();
        receiveCalculation();
        receiveGraphAnalysis();
        receiveGraphCompilation();
        if (!bootTiming.loop && !shell.busy && !graphCompilePending)
            markBootStage("loop", bootTiming.loop);
        serviceBoardPower();
        if (powerSuspended)
            return;
        restoreBatteryProfile();
        serviceBattery(false);
        serviceBatteryDebug();
        serviceBatteryEndurance();
        if (!lowBattery.chargeOnly())
            serviceUsbStorage();
        InputEvent event;
        for (unsigned count = 0;
             inputEvents && inputKeyEvents && count < dentaku::config::inputBatch; ++count) {
            std::uint8_t key;
            if (xQueueReceive(inputKeyEvents, &key, 0) == pdTRUE) {
                if (!key) {
                    keyModes.reset();
                    shell.keyMode = 0;
                    shell.alphaModifiers = 0;
                    redraw();
                    throw std::runtime_error(
                        "Key input lost; NORMAL restored; re-enter expression");
                }
                if (key < 254) {
                    physicalKey(key);
                    continue;
                }
                event.kind = key == 254 ? InputKind::Mode : InputKind::Action;
            } else if (xQueueReceive(inputEvents, &event, 0) != pdTRUE)
                break;
            if (event.kind == InputKind::Overflow)
                throw std::runtime_error("Command too long; discarded");
            if (event.kind == InputKind::Command)
                dispatch(event.text);
            else if (displayReady) {
                lastUserActivity = millis();
                activityClock(false, true);
                if (animationUse == AnimationUse::Idle && wakeIdleAnimation())
                    continue;
                if (lowBattery.chargeOnly())
                    continue;
                if (lowBattery.warningActive()) {
                    if (event.kind == InputKind::Action)
                        dispatch("exe");
                    continue;
                }
                if (calibrating || calibrationTesting) {
                    if (event.kind == InputKind::Mode) {
                        calibrating = calibrationTesting = touchDiagnostics = false;
                        showScreen(dentaku::ui::Screen::Settings,
                                   dentaku::ui::CalculatorShell::settingIndex(
                                       dentaku::ui::Setting::Calibration));
                    } else if (calibrationTesting)
                        startCalibration();
                    continue;
                }
                if (event.kind == InputKind::Mode && graphTools.open)
                    handleGraphToolAction(dentaku::ui::GraphToolAction::Close);
                else if (event.kind == InputKind::Mode && graphEditing)
                    showScreen(dentaku::ui::Screen::Graph);
                else if (event.kind == InputKind::Mode)
                    showScreen(dentaku::ui::Screen::Home);
                else
                    // Use the shared EXE dispatcher for Science, Licenses,
                    // parameter fields, graph tools and the calculator alike.
                    dispatch("exe");
            }
        }
        if (displayReady) {
            activityClock();
            serviceScreenAnimation();
            serviceActivityBacklight();
            if (animationUse != AnimationUse::None) {
                touchEvent();
                serviceIdleShip();
                delay(2);
                return;
            }
            if (lowBattery.chargeOnly() || lowBattery.warningActive()) {
                touchEvent();
                delay(10);
                return;
            }
            if (shell.screen == dentaku::ui::Screen::SdApps && sdApps.opened &&
                !sdApps.resultPage && !shell.busy && !calibrating && !calibrationTesting &&
                shell.cursorBlink &&
                millis() - lastCursorBlink >= dentaku::config::cursorPeriodMs) {
                lastCursorBlink = millis();
                cursorVisible = !cursorVisible;
                redraw();
            }
            if (graphEditing && !calibrating && !calibrationTesting && shell.cursorBlink &&
                millis() - lastCursorBlink >= dentaku::config::cursorPeriodMs) {
                lastCursorBlink = millis();
                cursorVisible = !cursorVisible;
                renderGraphEditor(true);
            }
            if (!calibrating && !calibrationTesting &&
                dentaku::ui::WorkspaceView::calculationScreen(shell.screen) &&
                !editorRedrawPending && !workspaceView.variables && shell.cursorBlink &&
                millis() - lastCursorBlink >= dentaku::config::cursorPeriodMs) {
                lastCursorBlink = millis();
                cursorVisible = !cursorVisible;
                renderCursor();
            }
            if (advancedActive && workspaceDirty && !shell.busy) {
                workspaceDirty = false;
                try {
                    auto ast = editor.expression();
                    setResult(*ast);
                } catch (const std::exception &e) {
                    status = "Finish expression before adjusting";
                    console.printf("WORKSPACE_PENDING %s\n", e.what());
                }
            }
            touchEvent();
            if (graphRedrawPending && graphMode && !graphTools.open && !graphEditing &&
                !calibrating && !calibrationTesting)
                renderGraph();
            if (editorRedrawPending && !calibrating && !calibrationTesting &&
                dentaku::ui::WorkspaceView::calculationScreen(shell.screen)) {
                editorRedrawPending = false;
                renderEditorNow();
            }
        }
    } catch (const std::exception &error) {
        report(error.what());
    } catch (...) {
        report("Unknown demo error");
    }
    delay(2);
}
