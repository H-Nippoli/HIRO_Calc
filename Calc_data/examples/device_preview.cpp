// Host raster preview of the shared UI painters and AST math renderer.
#include "core/parser.hpp"
#include "core/tokenizer.hpp"
#include "graph/graph.hpp"
#include "ui/bitmap_raster.hpp"
#include "ui/calculator_shell.hpp"
#include "ui/graph_painter.hpp"
#include "ui/math_layout.hpp"
#include "ui/graph_editor.hpp"
#include "ui/graph_tools.hpp"
#include "ui/math_painter.hpp"
#include "ui/math_viewport.hpp"
#include "ui/workspace_view.hpp"
#include "ui/surface_orientation.hpp"
#include "ui/license_viewer.hpp"
#include "ui/keymap_viewer.hpp"
#include "ui/units_app.hpp"
#include "ui/science_library.hpp"
#include "ui/sd_apps.hpp"
#include "ui/startup_screen.hpp"
#include "ui/storage_view.hpp"
#include "ui/clock_view.hpp"
#include "ui/shutdown_confirmation.hpp"
#include "ui/battery_debug_view.hpp"
#include "ui/device_info_view.hpp"
#include "ui/named_memory_view.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

class Canvas {
  public:
    int w, h;
    std::vector<uint16_t> pixels;
    dentaku::ui::Rect clipRegion;
    Canvas(int width = dentaku::config::width, int height = dentaku::config::height)
        : w(width), h(height), pixels(width * height), clipRegion{0, 0, width, height} {}
    void clip(int x, int y, int width, int height) {
        clipRegion = {x, y, width, height};
    }
    void resetClip() {
        clipRegion = {0, 0, w, h};
    }
    void pixel(int x, int y, uint16_t c) {
        if (x >= 0 && y >= 0 && x < w && y < h && clipRegion.contains(x, y))
            pixels[y * w + x] = c;
    }
    void fillRect(int x, int y, int width, int height, uint16_t c) {
        for (int j = std::max(0, y); j < std::min(h, y + height); ++j)
            for (int i = std::max(0, x); i < std::min(w, x + width); ++i)
                pixel(i, j, c);
    }
    void fillScreen(uint16_t c) {
        std::fill(pixels.begin(), pixels.end(), c);
    }
    void drawFastHLine(int x, int y, int width, uint16_t c) {
        fillRect(x, y, width, 1, c);
    }
    void drawRect(int x, int y, int width, int height, uint16_t c) {
        if (width <= 0 || height <= 0)
            return;
        fillRect(x, y, width, 1, c);
        fillRect(x, y + height - 1, width, 1, c);
        fillRect(x, y, 1, height, c);
        fillRect(x + width - 1, y, 1, height, c);
    }
    void drawLine(int x, int y, int ex, int ey, uint16_t c) {
        int dx = std::abs(ex - x), sx = x < ex ? 1 : -1, dy = -std::abs(ey - y),
            sy = y < ey ? 1 : -1, error = dx + dy;
        for (;;) {
            pixel(x, y, c);
            if (x == ex && y == ey)
                break;
            int e = error * 2;
            if (e >= dy) {
                error += dy;
                x += sx;
            }
            if (e <= dx) {
                error += dx;
                y += sy;
            }
        }
    }
    void fillRoundRect(int x, int y, int width, int height, int r, uint16_t c) {
        for (int j = 0; j < height; ++j)
            for (int i = 0; i < width; ++i) {
                int dx = std::max({r - i, 0, i - (width - r - 1)}),
                    dy = std::max({r - j, 0, j - (height - r - 1)});
                if (dx * dx + dy * dy <= r * r)
                    pixel(x + i, y + j, c);
            }
    }
    void drawRoundRect(int x, int y, int width, int height, int r, uint16_t c) {
        fillRoundRect(x, y, width, height, r, c);
        fillRoundRect(x + 1, y + 1, width - 2, height - 2, r - 1,
                      dentaku::ui::palette(false).background);
    }
    void text(int x, int y, const std::string &s, uint16_t c, int size) {
        dentaku::ui::bitmap::rasterText(pixels.data(), w, h, clipRegion.x, clipRegion.y,
                                        clipRegion.width, clipRegion.height, x, y, s, c, size / 2,
                                        size);
    }
    void label(int x, int y, const std::string &s, uint16_t c) {
        dentaku::ui::bitmap::rasterText(pixels.data(), w, h, clipRegion.x, clipRegion.y,
                                        clipRegion.width, clipRegion.height, x, y, s, c, 6, 8);
    }
    void math(const dentaku::ui::MathLayout &layout, int x, int y, uint16_t c) {
        const bool mathLight = ((c >> 11) & 0x1f) < 16;
        for (const auto &cmd : layout.commands)
            if (cmd.kind == dentaku::ui::DrawKind::Text)
                text(x + cmd.x, y + cmd.y, cmd.text,
                     dentaku::ui::mathCommandColor(cmd, c, mathLight), cmd.fontSize);
            else if (cmd.kind == dentaku::ui::DrawKind::Line)
                drawLine(x + cmd.x, y + cmd.y, x + cmd.x2, y + cmd.y2,
                         dentaku::ui::mathCommandColor(cmd, c, mathLight));
            else {
                drawLine(x + cmd.x, y + cmd.y, x + cmd.x2, y + cmd.y, c);
                drawLine(x + cmd.x, y + cmd.y2, x + cmd.x2, y + cmd.y2, c);
                drawLine(x + cmd.x, y + cmd.y, x + cmd.x, y + cmd.y2, c);
                drawLine(x + cmd.x2, y + cmd.y, x + cmd.x2, y + cmd.y2, c);
            }
    }
    void save(const std::filesystem::path &path) {
        std::ofstream out(path, std::ios::binary);
        out << "P6\n" << w << " " << h << "\n255\n";
        for (auto c : pixels) {
            unsigned char rgb[] = {static_cast<unsigned char>((c >> 11) * 255 / 31),
                                   static_cast<unsigned char>(((c >> 5) & 63) * 255 / 63),
                                   static_cast<unsigned char>((c & 31) * 255 / 31)};
            out.write(reinterpret_cast<char *>(rgb), 3);
        }
    }
};
int main(int argc, char **argv) {
    using namespace dentaku::ui;
    auto dir = std::filesystem::path(argc > 1 ? argv[1] : ".");
    std::filesystem::create_directories(dir);
    CalculatorShell shell;
    Canvas canvas;
    MathRenderer renderer;
    auto makeBox = [](const std::string &expression) {
        auto tokens = tokenize(expression);
        auto ast = Parser(tokens).parse();
        return boxFromAst(*ast);
    };
    shell.addHistory("factor(x^2-1)", "(x-1)*(x+1)", "");
    shell.addHistory("diff(sin(x),x)", "cos(x)", "");
    shell.addHistory("(1+sqrt(5))/2", "(1+sqrt(5))/2", "");
    shell.addHistory("integrate(x^2,x,0,3)", "9", "");
    for (bool light : {false, true}) {
        shell.light = light;
        auto p = palette(light);
        for (auto dimensions : {std::pair<int, int>{320, 240}, {480, 320}}) {
            CalculatorShell clockShell;
            clockShell.light = light;
            clockShell.geometry.width = dimensions.first;
            clockShell.geometry.height = dimensions.second;
            clockShell.navigate(Screen::Clock);
            Canvas clockCanvas(dimensions.first, dimensions.second);
            ClockView clock;
            clock.open({2026, 10, 29, 12, 34, 56}, 540, true, true);
            const auto stem =
                std::string(light ? "light-" : "dark-") + std::to_string(dimensions.first);
            auto paintClock = [&]() {
                clockCanvas.fillScreen(p.background);
                clockShell.chrome(clockCanvas, false);
                clock.page(clockCanvas, clockShell.geometry, p);
            };
            paintClock();
            clockCanvas.save(dir / ("clock-" + stem + ".ppm"));
            clock.key("RIGHT");
            clock.key("1");
            clock.key("3");
            int64_t epoch = 0;
            int offset = 0;
            std::string message;
            clock.prepareSave(epoch, offset, message);
            clockShell.statusError = true;
            clockShell.status = message;
            paintClock();
            clockCanvas.save(dir / ("clock-error-" + stem + ".ppm"));
            ShutdownConfirmation confirm;
            confirm.request();
            for (bool usbPowered : {false, true}) {
                paintClock();
                confirm.paint(clockCanvas, clockShell, usbPowered);
                clockCanvas.save(dir /
                                 (std::string(usbPowered ? "shutdown-usb-" : "shutdown-battery-") +
                                  stem + ".ppm"));
            }
        }
        paintStartupScreen(canvas, canvas.w, canvas.h, light, dentaku::config::model);
        canvas.save(dir / (std::string(light ? "startup-light" : "startup-dark") + ".ppm"));
        Canvas largeStartup(480, 320);
        paintStartupScreen(largeStartup, largeStartup.w, largeStartup.h, light,
                           dentaku::config::model);
        largeStartup.save(dir /
                          (std::string(light ? "startup-light" : "startup-dark") + "-480.ppm"));
        const auto driveCapacity = dentaku::config::p4 ? 20ull * 1024 * 1024 : 4ull * 1024 * 1024;
        auto saveStoragePreview = [&](Canvas &target, const std::string &name, bool usbOwned,
                                      bool initialize) {
            CalculatorShell storageShell;
            storageShell.light = light;
            storageShell.navigate(Screen::Storage);
            storageShell.internalStorage = true;
            if (target.w != storageShell.geometry.width ||
                target.h != storageShell.geometry.height) {
                storageShell.geometry.width = target.w;
                storageShell.geometry.height = target.h;
            }
            StorageView storageView;
            storageView.paint(target, storageShell, false, usbOwned, initialize, driveCapacity,
                              usbOwned     ? "PC owns drive"
                              : initialize ? "Blank drive; initialize first"
                                           : "Internal drive ready");
            if (initialize) {
                storageView.move(1);
                storageView.paint(target, storageShell, false, usbOwned, initialize, driveCapacity,
                                  "Blank drive; initialize first");
            }
            target.save(dir / name);
        };
        saveStoragePreview(
            canvas,
            std::string(light ? "storage-internal-init-light" : "storage-internal-init-dark") +
                ".ppm",
            false, true);
        saveStoragePreview(
            canvas,
            std::string(light ? "storage-usb-owned-light" : "storage-usb-owned-dark") + ".ppm",
            true, false);
        Canvas largeStorage(480, 320);
        saveStoragePreview(
            largeStorage,
            std::string(light ? "storage-internal-init-light" : "storage-internal-init-dark") +
                "-480.ppm",
            false, true);
        saveStoragePreview(
            largeStorage,
            std::string(light ? "storage-usb-owned-light" : "storage-usb-owned-dark") + "-480.ppm",
            true, false);
        for (int screen = 0; screen < 4; ++screen) {
            shell.navigate(static_cast<Screen>(screen));
            shell.status = "Ready";
            if (screen >= 2)
                shell.page(canvas);
            else {
                canvas.fillScreen(p.background);
                if (screen == 0) {
                    shell.editorPanels(canvas);
                    canvas.math(renderer.measure(*makeBox("(1+sqrt(5))/2"), 16), 16,
                                shell.geometry.top + 26, p.text);
                    canvas.math(renderer.measure(*makeBox("(1+sqrt(5))/2"), 16), 16,
                                shell.geometry.resultTop() + 24, p.text);
                } else {
                    int gh = shell.geometry.graphHeight();
                    dentaku::graph::GraphPlot plot;
                    plot.setViewport({-10, 10, -2, 2, canvas.w, gh});
                    plot.add(*Parser(tokenize("sin(x)")).parse());
                    plot.add(*Parser(tokenize("cos(x)")).parse());
                    paintGraph(canvas, plot.render(), shell.geometry.top, p.background, p.panel,
                               p.muted, shell.colors().accent, p.warning, p.muted);
                    shell.status = "x=0.0000  y=0.0000";
                }
                if (screen == 1)
                    shell.graphControls(canvas);
                shell.chrome(canvas);
            }
            canvas.save(dir / (std::string(light ? "paper-" : "midnight-") +
                               std::to_string(screen) + ".ppm"));
        }
    }
    shell.light = false;
    shell.navigate(Screen::Calculate);
    const auto colors = palette(false);
    for (int style = 0; style < 3; ++style) {
        renderer.setDerivativeNotation(static_cast<DerivativeNotation>(style));
        canvas.fillScreen(colors.background);
        shell.editorPanels(canvas);
        canvas.math(renderer.measure(*makeBox("diff(x^3,x)"), 16), 16, shell.geometry.top + 26,
                    colors.text);
        canvas.math(renderer.measure(*makeBox("3*x^2"), 16), 16, shell.geometry.resultTop() + 24,
                    colors.text);
        shell.status = style == 0 ? "Lagrange" : style == 1 ? "Leibniz" : "Partial";
        shell.chrome(canvas);
        canvas.save(dir / ("calculus-" + std::to_string(style) + ".ppm"));
    }
    for (bool definite : {false, true}) {
        canvas.fillScreen(colors.background);
        shell.editorPanels(canvas);
        canvas.math(
            renderer.measure(*makeBox(definite ? "integrate(x^2,x,0,1)" : "integrate(x^2,x)"), 16),
            16, shell.geometry.top + 24, colors.text);
        auto ast = Parser(tokenize(definite ? "1/3" : "x^3/3")).parse();
        auto row = boxFromResult(*ast, !definite);
        canvas.math(renderer.measure(*row, 16), 16, shell.geometry.resultTop() + 24, colors.text);
        shell.status = definite ? "Definite integral" : "Indefinite integral";
        shell.chrome(canvas);
        canvas.save(dir / (definite ? "integral-definite.ppm" : "integral-indefinite.ppm"));
    }
    for (bool light : {false, true})
        for (auto dimensions : {std::pair<int, int>{320, 240}, {480, 320}}) {
            Canvas preview(dimensions.first, dimensions.second);
            CalculatorShell previewShell;
            previewShell.light = light;
            previewShell.geometry.width = dimensions.first;
            previewShell.geometry.height = dimensions.second;
            previewShell.navigate(Screen::Calculate);
            const auto colors = palette(light);
            const auto suffix =
                std::string(light ? "light-" : "dark-") + std::to_string(dimensions.first);
            preview.fillScreen(colors.background);
            previewShell.editorPanels(preview);
            preview.math(renderer.measure(*makeBox("integrate(C*x,x)"), 16), 16,
                         previewShell.geometry.top + 24, colors.text);
            auto primitive = Parser(tokenize("C*x^2/2")).parse();
            auto decorated = boxFromResult(*primitive, true);
            preview.math(renderer.measure(*decorated, 16), 16,
                         previewShell.geometry.resultTop() + 24, colors.text);
            previewShell.chrome(preview);
            preview.save(dir / ("integration-constant-" + suffix + ".ppm"));
            for (const auto &example : std::vector<std::pair<std::string, std::string>>{
                     {"sigma", "sum(k^2,k,1,n)"},
                     {"modulo", "mod(-7,3)"},
                     {"limit", "limit(sin(x)/x,x,0,1)"},
                     {"limit-long", "limit((x^2+x+1)/(x^2+2),x,0,-1)"},
                     {"pi-symbol", "2*pi+sin(pi/2)"}}) {
                preview.fillScreen(colors.background);
                previewShell.editorPanels(preview);
                preview.math(renderer.measure(*makeBox(example.second), 16), 16,
                             previewShell.geometry.top + 24, colors.text);
                previewShell.chrome(preview);
                preview.save(dir / (example.first + "-" + suffix + ".ppm"));
            }
            MathRenderer syntaxRenderer;
            syntaxRenderer.setNamedMemoryNames(std::vector<std::string>{"Gain"});
            MathEditor styled;
            styled.insertLiteral("fft([1,0])+Gain*2");
            preview.fillScreen(colors.background);
            previewShell.editorPanels(preview);
            preview.math(syntaxRenderer.measure(styled.root(), 16), 16,
                         previewShell.geometry.top + 24, colors.text);
            previewShell.chrome(preview);
            preview.save(dir / ("syntax-" + suffix + ".ppm"));
            previewShell.keyMode = 2;
            previewShell.alphaModifiers = 3;
            syntaxRenderer.setNamedMemoryNames(std::vector<std::string>{"α", "Α", "theta"});
            for (const auto &example : std::vector<std::pair<std::string, std::string>>{
                     {"greek-memory", "sin(α)+Α"},
                     {"greek-beta", "β+α+Γ"},
                     {"greek-integral", "integrate(α*x,x,β,Γ)"},
                     {"greek-limit", "lim(sin(θ)/θ,θ,0)"}}) {
                auto box = boxFromAst(*Parser(tokenize(example.second, true)).parse());
                preview.fillScreen(colors.background);
                previewShell.editorPanels(preview);
                preview.math(syntaxRenderer.measure(*box, 16), 16, previewShell.geometry.top + 24,
                             colors.text);
                previewShell.chrome(preview);
                preview.save(dir / (example.first + "-" + suffix + ".ppm"));
            }
        }

    GraphFunctionEditor functions;
    functions.open({"sin(x)", "cos(x)", "x^2/5"});
    shell.navigate(Screen::Graph);
    shell.status = "Edit functions; PLOT applies, BACK cancels";
    MathBox field(BoxKind::Text, functions.text() + "|");
    functions.paint(canvas, shell, renderer.measureResult(field));
    shell.chrome(canvas);
    canvas.save(dir / "graph-functions.ppm");
    shell.navigate(Screen::Calculate);
    canvas.fillScreen(colors.background);
    shell.editorPanels(canvas);
    canvas.math(renderer.measureResult(*makeBox("[[1,2],[3,4]]*[5,6]")), 16,
                shell.geometry.top + 24, colors.text);
    canvas.math(renderer.measureResult(*makeBox("[17,39]")), 16, shell.geometry.resultTop() + 24,
                colors.text);
    shell.status = "Matrix x vector";
    shell.chrome(canvas);
    canvas.save(dir / "matrix-calculation.ppm");

    shell.navigate(Screen::Graph);
    auto plotting = compileGraphFunctions({"x^2-1", "x"},
                                          {-3, 3, -2, 4, canvas.w, shell.geometry.graphHeight()});
    GraphTools tools;
    tools.begin(plotting, 0, 1);
    shell.status = "A/B choose; tap bounds to edit";
    tools.paint(canvas, shell, plotting.programs());
    shell.chrome(canvas);
    canvas.save(dir / "graph-tools.ppm");
    tools.touch(10, shell.geometry.top + 30, shell.geometry, plotting.size());
    tools.paint(canvas, shell, plotting.programs());
    shell.chrome(canvas);
    canvas.save(dir / "graph-bounds.ppm");
    dentaku::graph::AnalysisRequest request;
    request.kind = dentaku::graph::AnalysisKind::Table;
    request.lower = -2;
    request.upper = 2;
    request.step = .25;
    tools.finish(request.kind,
                 dentaku::graph::analyze(plotting.programs(), plotting.viewport(), request));
    tools.paint(canvas, shell, plotting.programs());
    shell.chrome(canvas);
    canvas.save(dir / "graph-table.ppm");
    request.kind = dentaku::graph::AnalysisKind::Intersections;
    request.lower = -3;
    request.upper = 3;
    tools.finish(request.kind,
                 dentaku::graph::analyze(plotting.programs(), plotting.viewport(), request));
    tools.paint(canvas, shell, plotting.programs());
    shell.chrome(canvas);
    canvas.save(dir / "graph-crossings.ppm");
    const std::vector<dentaku::graph::CurveDefinition> definitions{
        {dentaku::graph::CurveMode::Parametric, "cos(t)", "sin(t)", "0", "2*pi"},
        {dentaku::graph::CurveMode::Polar, "2*cos(3*theta)", "", "0", "2*pi"}};
    auto shapes = compileGraphDefinitions(
        definitions, {-2.5, 2.5, -2.2, 2.2, canvas.w, shell.geometry.graphHeight()});
    canvas.fillScreen(colors.background);
    paintGraph(canvas, shapes.render(), shell.geometry.top, colors.background, colors.panel,
               colors.muted, colors.accent, 0xfd20, colors.muted);
    shell.graphControls(canvas);
    shell.status = "Circle x/y(t) + polar rose r(theta)";
    shell.chrome(canvas);
    canvas.save(dir / "graph-parametric-polar.ppm");
    functions.openDefinitions(definitions);
    functions.nextField();
    MathBox parametricField(BoxKind::Text, functions.text() + "|");
    functions.paint(canvas, shell, renderer.measureResult(parametricField));
    shell.chrome(canvas);
    canvas.save(dir / "graph-parametric-editor.ppm");

    auto sequence =
        compileGraphDefinitions({{dentaku::graph::CurveMode::Sequence, "n^2", "", "-5", "5"}},
                                {-6, 6, -1, 28, canvas.w, shell.geometry.graphHeight()});
    canvas.fillScreen(colors.background);
    paintGraph(canvas, sequence.render(), shell.geometry.top, colors.background, colors.panel,
               colors.muted, colors.accent, 0xfd20, colors.muted);
    shell.graphControls(canvas);
    shell.status = "Sequence a(n)=n^2";
    shell.chrome(canvas);
    canvas.save(dir / "graph-sequence.ppm");
    auto surface = compileGraphSurfaces({{dentaku::graph::CurveMode::Surface, "sin(x)*cos(y)", ""}},
                                        canvas.w, shell.geometry.graphHeight());
    canvas.fillScreen(colors.background);
    paintGraph(canvas, surface.render(), shell.geometry.top, colors.background, colors.panel,
               colors.muted, surfaceSeriesColor(0, shell.light), surfaceSeriesColor(1, shell.light),
               colors.muted);
    shell.graphSurface = true;
    shell.graphControls(canvas, true);
    shell.status = "3D: arrows rotate, XYZ trace";
    shell.chrome(canvas);
    paintSurfaceOrientation(canvas, surface.view(), shell.geometry.top, colors);
    canvas.save(dir / "graph-3d.ppm");

    shell.graphSurface = false;
    auto calculus = compileGraphFunctions({"diff(sin(x),x)", "integrate(x^2,x,2)"},
                                          {-10, 10, -5, 5, canvas.w, shell.geometry.graphHeight()});
    shell.status = "Derivative + integral (C=2)";
    auto paintCalculus = [&] {
        canvas.fillScreen(colors.background);
        paintGraph(canvas, calculus.render(), shell.geometry.top, colors.background, colors.panel,
                   colors.muted, colors.accent, 0xfd20, colors.muted);
        shell.graphControls(canvas);
        shell.chrome(canvas);
    };
    paintCalculus();
    shell.navigate(Screen::Home);
    shell.page(canvas);
    canvas.save(dir / "home.ppm");
    shell.navigate(Screen::Graph);
    paintCalculus();
    functions.open({"integrate(x^2,x,5)"});
    functions.paint(canvas, shell, renderer.measureResult(*makeBox(functions.text())));
    shell.status = "Integral: third argument is C";
    shell.chrome(canvas);
    canvas.save(dir / "graph-integral-editor.ppm");
    int integralIndex = 0;
    for (const auto *expression :
         {"integrate(x^2,x)", "integrate(x,x,pi/2)", "integrate(t^2,t,0,x)"}) {
        functions.open({expression});
        functions.paint(canvas, shell, renderer.measureResult(*makeBox(expression)));
        shell.status = "Integral";
        shell.chrome(canvas);
        canvas.save(dir / ("graph-integral-" + std::to_string(++integralIndex) + ".ppm"));
    }

    renderer.setDerivativeNotation(DerivativeNotation::Leibniz);
    for (const auto *expr : {"diff(x^4,x,2)", "partial(x^2*y,x,2)", "ndiff(sin(x),x,1,2)",
                             "doubleintegrate(x*y,x,0,1,y,0,1)", "[[1,2,3],[4,5,6],[7,8,9]]"}) {
        shell.navigate(Screen::Graph);
        functions.open({expr});
        auto structured = makeBox(expr);
        auto bounds = GraphFunctionEditor::previewBounds(shell.geometry);
        auto &layout = renderer.measureResult(
            *structured, renderer.viewportFontSize(*structured, 16, bounds.height));
        functions.paint(canvas, shell, layout);
        shell.status = "Expression preview";
        shell.chrome(canvas);
        static int index = 0;
        canvas.save(dir / ("new-input-" + std::to_string(++index) + ".ppm"));
    }
    shell.navigate(Screen::Calculate);
    for (bool engineering : {false, true}) {
        renderer.setEngineeringImaginary(engineering);
        canvas.fillScreen(colors.background);
        shell.editorPanels(canvas);
        auto matrix = makeBox("[[1/3,2,3],[4,sqrt(2),6],[7,8,9]]");
        auto &input = renderer.measureResult(
            *matrix, renderer.viewportFontSize(*matrix, 16, shell.geometry.editorMathHeight()));
        canvas.clip(14, shell.geometry.top + 24, canvas.w - 28,
                    shell.geometry.editorMathHeight() + 4);
        canvas.math(input, 16, shell.geometry.top + 26, colors.text);
        canvas.resetClip();
        auto complex = makeBox("3+2*i");
        canvas.math(renderer.measureResult(*complex, 14), 16, shell.geometry.resultTop() + 24,
                    colors.text);
        shell.status = engineering ? "Imaginary unit j" : "Imaginary unit i";
        shell.chrome(canvas);
        canvas.save(dir / (engineering ? "matrix-j.ppm" : "matrix-i.ppm"));
    }

    shell.navigate(Screen::Calculate);
    renderer.setEngineeringImaginary(false);
    for (const auto *expr :
         {"88888888+x+y+theta", "sin(theta)+cos(x)+tan(y)", "asin(x)+acos(y)+atan(theta)",
          "48.1234567890123456789012345678901234567890123456"}) {
        canvas.fillScreen(colors.background);
        shell.editorPanels(canvas);
        auto box = makeBox(expr);
        auto &l = renderer.measureResult(
            *box, renderer.viewportFontSize(*box, 16, shell.geometry.editorMathHeight()));
        canvas.clip(14, shell.geometry.top + 24, canvas.w - 28,
                    shell.geometry.editorMathHeight() + 4);
        canvas.math(l, 16, shell.geometry.top + 26, colors.text);
        canvas.resetClip();
        shell.status = "Math visibility";
        shell.chrome(canvas);
        static int n = 0;
        canvas.save(dir / ("visibility-" + std::to_string(++n) + ".ppm"));
    }
    auto scrollPreview = [&](const char *expression, const char *name, int dx, int dy) {
        shell.navigate(Screen::Calculate);
        canvas.fillScreen(colors.background);
        shell.editorPanels(canvas);
        auto current = makeBox(expression);
        const int height = shell.geometry.editorMathHeight();
        const int size = renderer.viewportFontSize(*current, 16, height);
        const auto &layout = renderer.measureResult(*current, size);
        MathViewport viewport;
        viewport.pan(dx, dy, layout.width, layout.height, canvas.w - 32, height);
        canvas.clip(14, shell.geometry.top + 24, canvas.w - 28,
                    shell.geometry.editorMathHeight() + 4);
        canvas.math(layout, 16 - viewport.x, shell.geometry.top + 26 - viewport.y, colors.text);
        canvas.resetClip();
        shell.status = "Drag formula to read";
        shell.chrome(canvas);
        canvas.save(dir / name);
    };
    scrollPreview("48.1234567890123456789012345678901234567890123456", "scroll-number-start.ppm", 0,
                  0);
    scrollPreview("48.1234567890123456789012345678901234567890123456", "scroll-number-end.ppm",
                  10000, 0);
    scrollPreview("[[12345678901234567890,12345678901234567890,12345678901234567890]]",
                  "scroll-matrix-start.ppm", 0, 0);
    scrollPreview("[[12345678901234567890,12345678901234567890,12345678901234567890]]",
                  "scroll-matrix-end.ppm", 10000, 0);
    scrollPreview("[[1],[2],[3],[4],[5],[6],[7],[8]]", "scroll-matrix-bottom.ppm", 0, 10000);
    shell.navigate(Screen::Graph);
    functions.open({"sin(theta)+cos(x)+tan(y)+asin(x)+acos(y)+atan(theta)"});
    auto wideGraph = makeBox(functions.text());
    const auto bounds = GraphFunctionEditor::previewBounds(shell.geometry);
    const auto &wideLayout = renderer.measureResult(
        *wideGraph, renderer.viewportFontSize(*wideGraph, 16, bounds.height));
    functions.paint(canvas, shell, wideLayout);
    shell.chrome(canvas);
    canvas.save(dir / "scroll-graph-start.ppm");
    functions.panPreview(10000, 0);
    functions.paint(canvas, shell, wideLayout);
    shell.chrome(canvas);
    canvas.save(dir / "scroll-graph-end.ppm");
    for (const auto &expression : std::vector<std::pair<std::string, std::string>>{
             {"", "empty"}, {"sin(x)", "complete"}, {"sin(x)+(", "incomplete"}}) {
        functions.open({expression.first});
        const auto layout = renderer.measure(functions.input().root(), 16);
        for (bool visible : {true, false}) {
            functions.paint(canvas, shell, layout, visible);
            shell.chrome(canvas);
            canvas.save(dir /
                        ("graph-cursor-" + expression.second + (visible ? "-on.ppm" : "-off.ppm")));
        }
    }
    functions.open({"8+sin(x)+cos(y)+tan(theta)+asin(x)+acos(y)+atan(theta)"});
    const auto glyphLayout = renderer.measure(functions.input().root(), 16);
    functions.paint(canvas, shell, glyphLayout);
    shell.chrome(canvas);
    canvas.save(dir / "graph-glyphs-start.ppm");
    functions.panPreview(10000, 0);
    functions.paint(canvas, shell, glyphLayout);
    shell.chrome(canvas);
    canvas.save(dir / "graph-glyphs-end.ppm");
    functions.open({"sin(x)*cos(y)"});
    const auto productLayout = renderer.measure(functions.input().root(), 16);
    functions.paint(canvas, shell, productLayout);
    shell.chrome(canvas);
    canvas.save(dir / "graph-multiplication.ppm");
    shell.navigate(Screen::Advanced);
    MathEditor slots;
    slots.insert("ncr");
    for (bool visible : {true, false}) {
        canvas.fillScreen(colors.background);
        shell.editorPanels(canvas);
        const auto frame =
            renderer.update(slots.root(), 16, slots.cursorRow(), slots.cursorOffset(), visible);
        canvas.math(frame.layout, 16, shell.geometry.top + 26, colors.text);
        shell.chrome(canvas);
        canvas.save(dir / (visible ? "advanced-slot-on.ppm" : "advanced-slot-off.ppm"));
    }
    shell.navigate(Screen::Calculate);
    auto matrixScroll =
        makeBox("[[8888888888888888,1/3,8888888888888888,8888888888888888],[4,5,6,7],[8,9,10,11]]");
    for (bool end : {false, true}) {
        canvas.fillScreen(colors.background);
        shell.editorPanels(canvas);
        for (bool output : {false, true}) {
            const int height =
                output ? shell.geometry.resultMathHeight() : shell.geometry.editorMathHeight();
            const auto layout = renderer.measureResult(
                *matrixScroll, renderer.viewportFontSize(*matrixScroll, 16, height));
            MathViewport viewport;
            viewport.pan(end ? 10000 : 0, end ? 10000 : 0, layout.width, layout.height,
                         canvas.w - 32, height);
            const int origin = output ? shell.geometry.resultTop() + 24 : shell.geometry.top + 26;
            canvas.clip(14, origin - 2, canvas.w - 28, height + 4);
            canvas.math(layout, 16 - viewport.x, origin - viewport.y, colors.text);
            canvas.resetClip();
        }
        shell.chrome(canvas);
        canvas.save(dir / (end ? "matrix-padding-end.ppm" : "matrix-padding-start.ppm"));
    }
    for (auto screen : {Screen::Calculate, Screen::Advanced})
        for (bool decimal : {false, true}) {
            shell.navigate(screen);
            shell.decimalResults = decimal;
            shell.geometry.top = ShellGeometry::contentTop + (screen == Screen::Advanced ? 24 : 0);
            const auto value = presentResult(*Parser(tokenize("33/5", true)).parse(), decimal);
            shell.resultRounded = value.rounded;
            canvas.fillScreen(colors.background);
            shell.editorPanels(canvas);
            canvas.math(renderer.measure(*makeBox("3.3*2"), 16), 16, shell.geometry.top + 26,
                        colors.text);
            canvas.math(renderer.measure(*boxFromAst(*value.expression), 16), 16,
                        shell.geometry.resultTop() + 24, colors.text);
            shell.chrome(canvas);
            canvas.save(dir / (std::string(screen == Screen::Advanced ? "advanced" : "calc") +
                               (decimal ? "-decimal.ppm" : "-fraction.ppm")));
        }
    shell.geometry.top = ShellGeometry::contentTop;
    shell.decimalResults = false;
    shell.navigate(Screen::Settings);
    shell.selection = CalculatorShell::settingCount - 1;
    shell.page(canvas);
    canvas.save(dir / "settings-last.ppm");
    shell.navigate(Screen::Licenses);
    LicenseViewer licenses;
    licenses.paint(canvas, shell);
    canvas.save(dir / "licenses.ppm");
    shell.navigate(Screen::Keymap);
    KeymapViewer keymap;
    dentaku::keypad::KeyModes keys;
    for (unsigned mode = 0; mode < 5; ++mode) {
        keymap.mode = mode;
        shell.keyMode = mode;
        keymap.paint(canvas, shell, keys);
        canvas.save(dir / ("keymap-" + std::to_string(mode) + ".ppm"));
    }
    shell.keyMode = 0;
    shell.navigate(Screen::Units);
    UnitsApp units;
    MathRenderer unitOutput;
    units.load("12*V/(3*A)");
    units.calculate();
    units.paint(canvas, shell, renderer, unitOutput, true);
    canvas.save(dir / "units-ohm.ppm");
    units.load("(3+4*j)*ohm");
    units.calculate();
    shell.engineeringImaginary = true;
    units.paint(canvas, shell, renderer, unitOutput, true);
    canvas.save(dir / "units-impedance.ppm");
    shell.engineeringImaginary = false;
    units.browsing = true;
    for (unsigned category = 0; category < 4; ++category) {
        units.category = category;
        units.page = 0;
        units.paint(canvas, shell, renderer, unitOutput, true);
        canvas.save(dir / ("units-catalog-" + std::to_string(category) + ".ppm"));
    }
    shell.navigate(Screen::Keymap);
    keymap.detailKey = 20;
    keymap.mode = 1;
    keymap.page = 1;
    keymap.paint(canvas, shell, keys);
    canvas.save(dir / "keymap-popup.ppm");
    shell.navigate(Screen::Science);
    ScienceLibrary science;
    science.index([](const std::string &, std::size_t) -> std::string {
        throw std::runtime_error("Insert SD and select RELOAD");
    });
    science.paint(canvas, shell);
    canvas.save(dir / "science-absent.ppm");

    shell.navigate(Screen::Advanced);
    dentaku::workspace::CalculationWorkspace workspace;
    for (int i = 0; i < 12; ++i)
        workspace.set("gain_" + std::to_string(i), std::to_string(i) + "/10");
    workspace.range("gain_0", "0", "10", "1/10");
    WorkspaceView workspaceView;
    workspaceView.variables = true;
    workspaceView.paint(canvas, shell, workspace);
    canvas.save(dir / "workspace-variables.ppm");
    workspaceView.begin(workspace.parameters()[0]);
    workspaceView.draft = "1/3";
    workspaceView.paint(canvas, shell, workspace);
    canvas.save(dir / "workspace-value.ppm");
    workspaceView.chooseField(1, workspace.parameters()[0]);
    workspaceView.paint(canvas, shell, workspace);
    canvas.save(dir / "workspace-step.ppm");
    workspaceView.draft = "0";
    try {
        workspaceView.accept(workspace);
    } catch (const std::exception &) {
    }
    workspaceView.paint(canvas, shell, workspace);
    canvas.save(dir / "workspace-step-invalid.ppm");
    workspaceView.chooseField(0, workspace.parameters()[0]);
    workspaceView.draft = "83.-3";
    try {
        workspaceView.accept(workspace);
    } catch (const std::exception &) {
    }
    workspaceView.paint(canvas, shell, workspace);
    canvas.save(dir / "workspace-value-invalid.ppm");
    shell.navigate(Screen::Home);
    shell.selection = CalculatorShell::homeIndex(Screen::Advanced);
    shell.page(canvas);
    canvas.save(dir / "home-advanced.ppm");
    shell.selection = CalculatorShell::homeIndex(Screen::SdApps);
    shell.page(canvas);
    canvas.save(dir / "home-sd-apps.ppm");
    shell.navigate(Screen::Settings);
    shell.selection = CalculatorShell::settingIndex(Setting::Brightness);
    shell.brightness = 6;
    shell.backlightAvailable = true;
    shell.page(canvas);
    canvas.save(dir / "settings-brightness.ppm");
    shell.navigate(Screen::SdApps);
    SdApps apps;
    auto readApp = [](const std::string &file, std::size_t limit) {
        std::ifstream stream(std::filesystem::path("sd_card/dentaku/apps") / file,
                             std::ios::binary);
        if (!stream)
            throw std::runtime_error("Missing SD program fixture");
        std::string text((std::istreambuf_iterator<char>(stream)), {});
        if (text.size() > limit)
            throw std::length_error("SD fixture size limit");
        return text;
    };
    apps.reload(readApp);
    apps.paint(canvas, shell, renderer, unitOutput, true);
    canvas.save(dir / "sd-apps-list.ppm");
    apps.open(readApp);
    apps.paint(canvas, shell, renderer, unitOutput, true);
    canvas.save(dir / "sd-apps-input.ppm");
    auto appProgram = dentaku::extensions::parseProgram(apps.program(readApp));
    std::vector<dentaku::extensions::Value> arguments;
    for (const auto &value : apps.values)
        arguments.push_back(dentaku::extensions::parseValue(value));
    auto appAnswer = dentaku::extensions::run(appProgram, arguments);
    apps.showResult(*appAnswer.toAst());
    apps.paint(canvas, shell, renderer, unitOutput, false);
    canvas.save(dir / "sd-apps-result.ppm");

    for (bool light : {false, true}) {
        shell.light = light;
        shell.graphSurface = false;
        shell.keyMode = 0;
        const std::string prefix = light ? "color-paper-" : "color-midnight-";
        shell.navigate(Screen::Home);
        shell.selection = 0;
        shell.page(canvas);
        canvas.save(dir / (prefix + "home.ppm"));
        shell.navigate(Screen::Settings);
        shell.selection = 1;
        shell.page(canvas);
        canvas.save(dir / (prefix + "settings.ppm"));
        shell.navigate(Screen::History);
        shell.page(canvas);
        canvas.save(dir / (prefix + "history.ppm"));
        shell.navigate(Screen::Units);
        units.browsing = true;
        units.category = 0;
        units.paint(canvas, shell, renderer, unitOutput, true);
        canvas.save(dir / (prefix + "units.ppm"));
        shell.navigate(Screen::Advanced);
        workspaceView.editing = false;
        workspaceView.paint(canvas, shell, workspace);
        canvas.save(dir / (prefix + "variables.ppm"));
        shell.navigate(Screen::SdApps);
        apps.paint(canvas, shell, renderer, unitOutput, true);
        canvas.save(dir / (prefix + "sd-result.ppm"));
        shell.navigate(Screen::Graph);
        functions.open({"sin(x)", "cos(x)", "x/3", "-x/3"});
        auto formula = renderer.measure(functions.input().root(), 16);
        functions.paint(canvas, shell, formula);
        shell.chrome(canvas);
        canvas.save(dir / (prefix + "graph-input.ppm"));
        const auto p = shell.colors();
        canvas.fillScreen(p.background);
        dentaku::graph::GraphPlot plot;
        plot.setViewport({-6, 6, -2, 2, canvas.w, shell.geometry.graphHeight()});
        for (const auto *f : {"sin(x)", "cos(x)", "x/3", "-x/3"})
            plot.add(*Parser(tokenize(f)).parse());
        paintGraph(canvas, plot.render(), shell.geometry.top, p.background, p.panel, p.muted,
                   p.accent, p.warning, p.muted);
        shell.graphControls(canvas);
        shell.status = "y1 sin(x) / y2 cos(x) / y3 x/3";
        shell.chrome(canvas);
        canvas.save(dir / (prefix + "graph.ppm"));
        shell.graphSurface = true;
        canvas.fillScreen(p.background);
        auto mesh =
            compileGraphSurfaces({{dentaku::graph::CurveMode::Surface, "sin(x)*cos(y)", ""}},
                                 canvas.w, shell.geometry.graphHeight());
        paintGraph(canvas, mesh.render(), shell.geometry.top, p.background, p.panel, p.muted,
                   surfaceSeriesColor(0, light), surfaceSeriesColor(1, light), p.muted);
        shell.status = "3D: rotate / move / trace";
        shell.graphControls(canvas, true);
        shell.chrome(canvas);
        paintSurfaceOrientation(canvas, mesh.view(), shell.geometry.top, p);
        canvas.save(dir / (prefix + "surface.ppm"));
        shell.graphSurface = false;
        shell.navigate(Screen::Calculate);
        canvas.fillScreen(p.background);
        shell.editorPanels(canvas);
        auto definite = makeBox("integrate(x^2,x,0,3)");
        const auto fitted =
            renderer.viewportFontSize(*definite, 16, shell.geometry.editorMathHeight());
        canvas.math(renderer.measure(*definite, fitted), 16, shell.geometry.top + 26, p.text);
        canvas.math(renderer.measure(*makeBox("9"), 16), 16, shell.geometry.resultTop() + 24,
                    p.text);
        shell.status = "Calculated / exact result";
        shell.chrome(canvas);
        canvas.save(dir / (prefix + "calc.ppm"));
    }
    for (const auto size : {std::pair<int, int>{320, 240}, {480, 320}}) {
        for (bool light : {false, true}) {
            Canvas diagnostic(size.first, size.second);
            CalculatorShell debugShell;
            debugShell.geometry.width = size.first;
            debugShell.geometry.height = size.second;
            debugShell.light = light;
            debugShell.navigate(Screen::Memory);
            dentaku::memory::NamedMemory memory;
            memory.define("", "Gain", "3/2");
            memory.define("", "Power", "Gain^2+1");
            NamedMemoryView memoryView;
            memoryView.open(memory);
            const auto memoryPrefix =
                std::string("memory-") + (light ? "light-" : "dark-") + std::to_string(size.first);
            memoryView.paint(diagnostic, debugShell);
            diagnostic.save(dir / (memoryPrefix + "-list.ppm"));
            memoryView.key("EDIT");
            memoryView.paint(diagnostic, debugShell);
            diagnostic.save(dir / (memoryPrefix + "-edit.ppm"));
            debugShell.navigate(Screen::DeviceInfo);
            DeviceInfoView device;
            device.identity.state = dentaku::identity::State::Ready;
            device.identity.record.lot = "PROTO-001";
            for (unsigned i = 0; i < device.identity.record.serial.size(); ++i)
                device.identity.record.serial[i] = std::uint8_t(i * 17);
            device.chipModel = "ESP32-P4 rev 1.3";
            device.chipId = "CHIP-EXAMPLE";
            device.paint(diagnostic, debugShell);
            diagnostic.save(dir / (std::string("device-info-") + (light ? "light-" : "dark-") +
                                   std::to_string(size.first) + ".ppm"));
            debugShell.navigate(Screen::Debug);
            BatteryDebugView debug;
            for (int i = 0; i < 20; ++i)
                debug.statusLines.push_back("Diagnostic row " + std::to_string(i + 1));
            debug.message = "Use UP/DOWN for more details";
            for (const char *position : {"top", "middle", "bottom"}) {
                if (std::string(position) != "top")
                    for (int i = 0; i < 10; ++i)
                        debug.key("DOWN");
                diagnostic.fillScreen(debugShell.colors().background);
                debugShell.chrome(diagnostic, false);
                debug.page(diagnostic, debugShell.geometry, debugShell.colors());
                diagnostic.save(dir / (std::string("debug-scroll-") + (light ? "light-" : "dark-") +
                                       std::to_string(size.first) + "-" + position + ".ppm"));
            }
        }
    }
}
