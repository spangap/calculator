/* Host test for the device engine against test/vectors.txt (format described
 * there), the same file the browser engine's test reads.
 *
 *   g++ -std=c++17 -fno-exceptions -Wall -Wextra -I../../include test_engine.cpp ../../src/calc_engine.cpp -o /tmp/test_engine && /tmp/test_engine ../../../test/vectors.txt
 */
#include "calc_engine.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace calc;

static std::string trim(const std::string& s)
{
    size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

static std::vector<std::string> split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    std::istringstream in(s);
    while (std::getline(in, cur, sep)) out.push_back(sep == '|' ? trim(cur) : cur);
    if (!s.empty() && s.back() == sep) out.push_back("");
    return out;
}

static void setup(Calc& c, const std::vector<std::string>& w)
{
    if (w[0] == "prog") {
        c.setMode(Mode::PROG);
        c.setBase(w[1] == "hex" ? 16 : w[1] == "oct" ? 8 : w[1] == "bin" ? 2 : 10);
        c.setWord(std::stoi(w[2]));
        c.setSigned(w[3] == "signed");
    } else {
        c.setMode(Mode::SCI);
        c.setAngle(w[0] == "rad" ? Angle::RAD : w[0] == "grad" ? Angle::GRAD : Angle::DEG);
    }
}

static const char* errName(Err e)
{
    switch (e) {
    case Err::SYNTAX: return "!syntax";
    case Err::DIV0: return "!div0";
    case Err::DOMAIN: return "!domain";
    case Err::OVERFLOW: return "!overflow";
    default: return "";
    }
}

int main(int argc, char** argv)
{
    std::ifstream f(argc > 1 ? argv[1] : "../../../test/vectors.txt");
    if (!f) { std::printf("no vectors file\n"); return 2; }
    std::string line;
    int n = 0, pass = 0, failn = 0;
    while (std::getline(f, line)) {
        n++;
        if (trim(line).empty() || line[0] == '#') continue;
        std::vector<std::string> parts = split(line, '|');
        std::vector<std::string> head;
        for (const std::string& w : split(parts[0], ' ')) if (!w.empty()) head.push_back(w);
        Calc c;
        setup(c, std::vector<std::string>(head.begin() + 1, head.end()));
        std::string got, want;
        if (head[0] == "eval") {
            Result r = evaluate(parts[1], c.cfg());
            got = r.err != Err::NONE ? errName(r.err)
                : c.prog() ? formatInt(r.i, 10, c.word, c.sgn) : formatReal(r.v);
            want = parts[2];
        } else {
            for (const std::string& k : split(parts[1], ' ')) if (!k.empty()) c.press(k.c_str());
            std::string pv = c.preview();
            std::string out = c.done ? c.result : !c.error.empty() ? "!" + c.error : !pv.empty() ? "~" + pv : "";
            got = c.exprText() + " | " + out;
            want = parts[2] + " | " + (parts.size() > 3 ? parts[3] : "");
        }
        if (got == want) pass++;
        else { failn++; std::printf("FAIL line %d: %s\n     got: %s\n", n, line.c_str(), got.c_str()); }
    }
    std::printf("%d passed, %d failed\n", pass, failn);
    return failn ? 1 : 0;
}
