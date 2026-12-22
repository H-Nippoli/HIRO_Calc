#include <dummy.h>

#include <Arduino.h>
#include <SPI.h>
#include <Sipeed_ST7789.h>
#include <DentakuCAS.h>

SPIClass lcdSpi(SPI0); // MaixDuino onboard LCD must use SPI0
Sipeed_ST7789 lcd(320, 240, lcdSpi);

namespace {
constexpr size_t INPUT_CAP = 192;
constexpr size_t RESULT_CAP = 1024;
constexpr size_t LATEX_CAP = 1536;
constexpr size_t CONDITION_CAP = 256;
char input[INPUT_CAP] = {};
char result[RESULT_CAP] = {};
char latex[LATEX_CAP] = {};
char conditions[CONDITION_CAP] = {};
size_t inputLength = 0;
dentaku_engine *engine = nullptr;

struct BenchCase {
    const char *name;
    const char *expression;
    const char *expected;
};
const BenchCase cases[] = {
    {"rational", "1/3+1/3+1/3", "1"},
    {"multivar", "xy+2yx", "3 * x * y"},
    {"power", "x^2x^3", "x ^ 5"},
    {"expand", "expand((x+1)^5)", "x ^ 5 + 5 * x ^ 4 + 10 * x ^ 3 + 10 * x ^ 2 + 5 * x + 1"},
    {"diff", "diff(x^3,x)", "3 * x ^ 2"},
    {"factor", "factor(x^2-1,x)", "(x + 1) * (x - 1)"},
    {"integral", "integrate(x^2,x,0,3)", "9"},
    {"latex", "\\frac{1}{3}+\\frac{1}{3}", "2/3"}};

void wrapped(const char *text, int x, int y, uint16_t color, int columns, int lines) {
    lcd.setTextColor(color);
    lcd.setTextSize(1);
    lcd.setCursor(x, y);
    int column = 0, line = 0;
    while (*text && line < lines) {
        if (*text == '\n' || column == columns) {
            ++line;
            column = 0;
            if (line == lines)
                break;
            lcd.setCursor(x, y + line * 10);
            if (*text == '\n') {
                ++text;
                continue;
            }
        }
        lcd.write(*text++);
        ++column;
    }
}

void header(const char *title) {
    lcd.fillScreen(COLOR_BLACK);
    lcd.fillRect(0, 0, 320, 24, COLOR_DARKCYAN);
    lcd.setTextColor(COLOR_WHITE);
    lcd.setTextSize(2);
    lcd.setCursor(5, 4);
    lcd.print(title);
}

void prompt() {
    header("Dentaku Phase 12");
    lcd.setTextSize(1);
    lcd.setTextColor(COLOR_YELLOW);
    lcd.setCursor(4, 32);
    lcd.print("Serial 115200 input:");
    wrapped(input, 4, 48, COLOR_WHITE, 50, 8);
    lcd.setTextColor(COLOR_GREEN);
    lcd.setCursor(4, 220);
    lcd.print("!bench  !stress  !reset");
}

dentaku_error_code evaluate(const char *expression, bool draw) {
    dentaku_result_info info{};
    const uint32_t started = micros();
    const dentaku_error_code code =
        dentaku_engine_execute(engine, expression, result, sizeof(result), latex, sizeof(latex),
                               conditions, sizeof(conditions), &info);
    const uint32_t elapsed = micros() - started;
    Serial.print("EVAL,");
    Serial.print(expression);
    Serial.print(",");
    Serial.print(dentaku_error_name(code));
    Serial.print(",us=");
    Serial.print(elapsed);
    Serial.print(",tokens=");
    Serial.print(info.token_count);
    Serial.print(",nodes=");
    Serial.print(info.input_node_count);
    Serial.print("/");
    Serial.print(info.output_node_count);
    Serial.print(",depth=");
    Serial.print(info.maximum_tree_depth);
    Serial.print(",result=");
    Serial.println(code == DENTAKU_OK ? result : dentaku_engine_last_error(engine));
    if (draw) {
        header(code == DENTAKU_OK ? "CAS Result" : "CAS Error");
        wrapped(expression, 4, 32, COLOR_YELLOW, 50, 4);
        wrapped(code == DENTAKU_OK ? result : dentaku_engine_last_error(engine), 4, 82,
                code == DENTAKU_OK ? COLOR_WHITE : COLOR_RED, 50, 10);
        lcd.setTextColor(COLOR_CYAN);
        lcd.setCursor(4, 205);
        lcd.print(elapsed);
        lcd.print(" us  ");
        lcd.print(info.output_node_count);
        lcd.print(" nodes");
        if (conditions[0])
            wrapped(conditions, 4, 218, COLOR_ORANGE, 50, 2);
    }
    return code;
}

void benchmark() {
    header("Phase 12 Benchmark");
    Serial.println("BENCH_BEGIN");
    unsigned pass = 0;
    uint32_t total = 0;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const uint32_t started = micros();
        const auto code = evaluate(cases[i].expression, false);
        const uint32_t elapsed = micros() - started;
        total += elapsed;
        const bool ok = code == DENTAKU_OK && strcmp(result, cases[i].expected) == 0;
        if (ok)
            ++pass;
        lcd.setTextColor(ok ? COLOR_GREEN : COLOR_RED);
        lcd.setTextSize(1);
        lcd.setCursor(4, 34 + 20 * i);
        lcd.print(cases[i].name);
        lcd.print(" ");
        lcd.print(elapsed);
        lcd.print("us ");
        lcd.print(ok ? "PASS" : "FAIL");
        yield();
    }
    lcd.setTextColor(COLOR_WHITE);
    lcd.setCursor(4, 210);
    lcd.print("PASS ");
    lcd.print(pass);
    lcd.print("/8 total ");
    lcd.print(total);
    lcd.print("us");
    Serial.print("BENCH_END,pass=");
    Serial.print(pass);
    Serial.print("/8,total_us=");
    Serial.println(total);
}

void stress() {
    header("1000-cycle stress");
    Serial.println("STRESS_BEGIN");
    unsigned failures = 0;
    const uint32_t started = millis();
    for (unsigned i = 0; i < 1000; ++i) {
        const BenchCase &c = cases[i % 8];
        if (evaluate(c.expression, false) != DENTAKU_OK || strcmp(result, c.expected))
            ++failures;
        if ((i % 25) == 0) {
            lcd.fillRect(4, 70, 312, 20, COLOR_BLACK);
            lcd.setCursor(4, 70);
            lcd.setTextColor(COLOR_CYAN);
            lcd.print(i);
            lcd.print(" / 1000");
            yield();
        }
    }
    const uint32_t elapsed = millis() - started;
    lcd.setCursor(4, 110);
    lcd.setTextColor(failures ? COLOR_RED : COLOR_GREEN);
    lcd.print("failures=");
    lcd.print(failures);
    lcd.print(" time(ms)=");
    lcd.print(elapsed);
    Serial.print("STRESS_END,failures=");
    Serial.print(failures);
    Serial.print(",ms=");
    Serial.println(elapsed);
}

void submit() {
    input[inputLength] = 0;
    if (!strcmp(input, "!bench"))
        benchmark();
    else if (!strcmp(input, "!stress"))
        stress();
    else if (!strcmp(input, "!reset")) {
        dentaku_engine_reset(engine);
        Serial.println("RESET_OK");
    } else if (inputLength)
        evaluate(input, true);
    inputLength = 0;
    input[0] = 0;
}
}

void setup() {
    Serial.begin(115200);
    lcd.begin(15000000, COLOR_BLACK);
    lcd.setRotation(1);
    dentaku_limits limits = dentaku_default_limits();
    limits.max_input_length = INPUT_CAP - 1;
    limits.max_tokens = 128;
    limits.max_nodes = 512;
    limits.max_tree_depth = 32;
    limits.max_output_length = RESULT_CAP - 1;
    engine = dentaku_engine_create(&limits);
    prompt();
    Serial.println("Phase12 MaixDuino: expression | !bench | !stress | !reset");
    if (!engine) {
        lcd.setCursor(4, 100);
        lcd.setTextColor(COLOR_RED);
        lcd.print("ENGINE CREATE FAILED");
        while (true)
            delay(1000);
    }
}

void loop() {
    while (Serial.available()) {
        const char c = Serial.read();
        if (c == '\r' || c == '\n') {
            if (inputLength)
                submit();
        } else if (c == '\b' || c == 0x7f) {
            if (inputLength)
                input[--inputLength] = 0;
            prompt();
        } else if (c >= 0x20 && c <= 0x7e && inputLength + 1 < INPUT_CAP) {
            input[inputLength++] = c;
            input[inputLength] = 0;
            prompt();
        }
    }
    delay(1);
}
