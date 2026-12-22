#include "core/engine/calculator_engine.hpp"
#include "core/parser.hpp"
#include "core/tokenizer.hpp"
#include "graph/graph.hpp"
#include "ui/math_editor.hpp"
#include "ui/math_layout.hpp"
#include <fstream>
#include <iostream>

namespace {
std::string escape(const std::string &value) {
    std::string result;
    for (char c : value) {
        if (c == '&')
            result += "&amp;";
        else if (c == '<')
            result += "&lt;";
        else if (c == '>')
            result += "&gt;";
        else if (c == '"')
            result += "&quot;";
        else
            result += c;
    }
    return result;
}
void draw(std::ostream &out, const dentaku::ui::MathLayout &layout, int y) {
    using namespace dentaku::ui;
    out << "<g transform='translate(18," << y << ")' stroke='#e8f3f0' fill='#e8f3f0'>";
    for (const auto &cmd : layout.commands) {
        if (cmd.kind == DrawKind::Text)
            out << "<text stroke='none' font-family='monospace' font-size='" << cmd.fontSize
                << "' textLength='" << cmd.x2 - cmd.x << "' lengthAdjust='spacingAndGlyphs' x='"
                << cmd.x << "' y='" << cmd.y + cmd.fontSize * 3 / 4 << "'>" << escape(cmd.text)
                << "</text>";
        else if (cmd.kind == DrawKind::Line)
            out << "<line x1='" << cmd.x << "' y1='" << cmd.y << "' x2='" << cmd.x2 << "' y2='"
                << cmd.y2 << "'/>";
        else
            out << "<rect fill='none' x='" << cmd.x << "' y='" << cmd.y << "' width='"
                << cmd.x2 - cmd.x << "' height='" << cmd.y2 - cmd.y << "'/>";
    }
    out << "</g>";
}
void segments(std::ostream &out, const std::vector<dentaku::graph::Segment> &lines,
              const char *color) {
    for (const auto &line : lines)
        out << "<line stroke='" << color << "' x1='" << line.x1 << "' y1='" << line.y1 << "' x2='"
            << line.x2 << "' y2='" << line.y2 << "'/>";
}
} // namespace
int main(int argc, char **argv) {
    if (argc != 2) {
        std::cerr << "Usage: ast_display_demo output.html\n";
        return 1;
    }
    std::ofstream out(argv[1]);
    if (!out)
        return 1;
    using namespace dentaku::ui;
    MathEditor editor;
    editor.key(Key::Fraction);
    editor.insert("1");
    editor.key(Key::Down);
    editor.key(Key::Root);
    editor.insert("2");
    MathRenderer renderer;
    auto input = renderer.update(editor.root(), 20, editor.cursorRow(), editor.cursorOffset());
    CalculatorEngine engine;
    auto calculation = engine.executeAst(*editor.expression());
    if (!calculation) {
        std::cerr << calculation.message();
        return 1;
    }
    auto result = boxFromAst(*calculation.value().resultAst);
    MathEditor incomplete;
    incomplete.key(Key::Fraction);
    incomplete.key(Key::Root);
    auto blank = renderer.measure(incomplete.root(), 20);
    dentaku::graph::GraphPlot graph;
    graph.add(*Parser(tokenize("sin(x)")).parse());
    graph.add(*Parser(tokenize("1/x")).parse());
    auto frame = graph.render();
    out << "<!doctype html><html lang='ja'><meta charset='utf-8'><title>Dentaku AST display "
           "demo</title>"
           "<style>body{background:#102027;color:#e8f3f0;font:16px "
           "system-ui;margin:40px}main{max-width:1000px;margin:auto}"
           "section{display:flex;gap:28px;flex-wrap:wrap}article{background:#1b3038;padding:20px;"
           "border-radius:12px}"
           "svg{width:480px;max-width:100%;height:auto;border:1px solid "
           "#49636a}p{line-height:1.8;color:#bad0d5}h1{font-size:28px}"
           "</style><main><h1>DentakuCAS · "
           "AST直接描画</"
           "h1><p>LaTeXを使わず、実装したC++"
           "の編集・描画・グラフ処理から生成した表示例。各画面は320×240です。</"
           "p><section><article><h2>数式編集と計算</h2>"
           "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 320 240'><rect width='320' "
           "height='240' fill='#091b22'/>"
           "<text x='18' y='20' fill='#7acbbd' font-size='12' font-family='monospace'>INPUT / "
           "PHYSICAL KEYS</text>";
    draw(out, input.layout, 30);
    out << "<text x='18' y='125' fill='#7acbbd' font-size='12' "
           "font-family='monospace'>RESULT</text>";
    draw(out, renderer.measure(*result, 20), 137);
    out << "</svg><p>分数・根号とカーソルを描画。計算結果もASTから表示。</p></"
           "article><article><h2>2D関数グラフ</h2>"
           "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 320 240'><rect width='320' "
           "height='240' fill='#091b22'/>";
    segments(out, frame.grid, "#203b44");
    segments(out, frame.axes, "#718d94");
    for (const auto &line : frame.curves)
        segments(out, {line}, line.series == 0 ? "#58e0bc" : "#f0b56b");
    if (auto trace = graph.trace(0, 200))
        out << "<circle cx='" << trace->px << "' cy='" << trace->py << "' r='3' fill='white'/>";
    out << "</svg><p>緑：sin(x) ／ "
           "橙：1/x。発散をまたぐ線を抑制。</p></article><article><h2>未入力の構造</h2>"
           "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 320 120'><rect width='320' "
           "height='120' fill='#091b22'/>";
    draw(out, blank, 20);
    out << "</svg><p>空欄を保持して編集可能。未完成の式は計算時に拒否します。</p></article></"
           "section>"
           "<p>"
           "これはPC上の描画確認です。LCD転送、実フォント、物理キー走査、タッチ座標補正は実機側で接"
           "続します。</p></main></html>";
    return out ? 0 : 1;
}
