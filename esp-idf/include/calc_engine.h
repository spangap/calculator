/**
 * calc_engine.h — the calculator engine: an expression evaluator and the keypad
 * state machine on top of it, for the device screen. The same engine exists in
 * TypeScript for the browser (browser/src/lib/calc.ts); test/vectors.txt pins
 * both to the same answers, and a change to one is made to the other.
 *
 * Basic and Scientific evaluate in doubles, Programmer in two's-complement
 * integers of the chosen word size. An expression is the UTF-8 text on the
 * display: keys append display forms ("sin(", " AND ", "−") and the lexer reads
 * them back, so what is shown is exactly what is evaluated.
 *
 * No platform includes: the host test builds it as is.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace calc {

enum class Mode : uint8_t { BASIC, SCI, PROG };
enum class Err : uint8_t { NONE, SYNTAX, DIV0, DOMAIN, OVERFLOW };
enum class Angle : uint8_t { DEG, RAD, GRAD };

const char* errorText(Err e);

struct Cfg {
    bool     prog   = false;
    Angle    angle  = Angle::DEG;
    int      base   = 10;       /* 2, 8, 10 or 16 */
    int      word   = 64;       /* 8, 16, 32 or 64 */
    bool     sgn    = true;     /* decimal reads the word as two's complement */
    double   ans    = 0;
    uint64_t ansInt = 0;
};

struct Result {
    Err      err = Err::NONE;
    double   v   = 0;           /* Basic/Scientific */
    uint64_t i   = 0;           /* Programmer, masked to the word */
};

Result      evaluate(const std::string& expr, const Cfg& c);
/** A result as shown: 15 significant digits, positional from 1E−7 up to 1E15. */
std::string formatReal(double v);
/** A value as an expression literal: every digit the double needs to read back. */
std::string realLiteral(double v);
std::string formatInt(uint64_t v, int base, int word, bool sgn);
/** Thousands separators in decimal literals; programmer literals in groups of
 *  four (hex, binary) or three (octal, decimal). */
std::string group(const std::string& s, bool prog, int base);
uint64_t    maskInt(uint64_t v, int word);
int64_t     toSigned(uint64_t v, int word);

struct HistoryEntry {
    std::string expr;
    std::string result;
    std::string value;          /* the answer as a literal: shortest double, or decimal integer */
    Mode        mode = Mode::BASIC;
    int         base = 10;
};

class Calc {
public:
    Mode mode = Mode::BASIC;
    Angle angle = Angle::DEG;
    int  base = 10;
    int  word = 64;
    bool sgn  = true;

    /** The expression being typed, or the one just evaluated when `done`. */
    std::string expr;
    /** '=' was pressed and `result` holds its answer. */
    bool        done = false;
    std::string result;
    /** The error of the last '=', shown in place of a result until the next key. */
    std::string error;
    /** 2nd and hyp: shifts of the scientific keys, dropped by the next key. */
    bool        inv = false;
    bool        hyp = false;
    double      memory = 0;
    double      ans    = 0;
    uint64_t    ansInt = 0;
    std::vector<HistoryEntry> history;     /* newest first */

    bool prog() const { return mode == Mode::PROG; }
    Cfg  cfg() const;

    std::string exprText() const;
    /** The answer the expression has so far, shown dim under it while typing. */
    std::string preview() const;
    /** The integer the base rows show: the answer, else the expression so far. */
    uint64_t    progValue();
    std::string fmtInt(uint64_t v, int base) const;
    bool        keyEnabled(const char* id) const;

    /** What a key is now: its 2nd function while 2nd is latched. */
    const char* keyNow(const char* id) const;
    /** The label a key shows now, following 2nd and hyp. */
    const char* keyLabel(const char* id) const;

    void setMode(Mode m);
    void setAngle(Angle a) { angle = a; }
    void setBase(int b);
    void setWord(int w);
    void setSigned(bool s);

    void press(const char* key);
    /** A typed key (an LVGL key code or a character), as the key id it stands
     *  for; nullptr when it is not ours. */
    const char* keyFor(uint32_t key) const;
    void recall(size_t i);
    void clearHistory() { history.clear(); }

private:
    enum class Kind { EMPTY, OPERAND, BINOP, OPEN, NEG, EXP };

    double      m_resVal  = 0;
    uint64_t    m_resInt  = 0;
    std::string m_lastOp;
    uint64_t    m_lastProg = 0;
    /* An answer continued into a new expression is shown as its 15 digits and
     * evaluated as the full double, so 1÷3 = × 3 = is 1. */
    bool        m_carry = false;
    std::string m_carryText;
    double      m_carryV = 0;

    Kind        kindOf(const std::string& s) const;
    Kind        kind() const { return kindOf(expr); }
    std::string endsWithBinop(const std::string& s) const;
    std::string tailLiteral() const;
    bool        isLoneLiteral() const;
    std::string evalText() const;
    void        startFresh();
    void        continueFromResult();
    void        append(const std::string& s);
    void        digit(char d);
    void        point();
    void        exponent();
    void        operand(const std::string& text);
    void        binary(const std::string& op);
    void        postfix(const char* p);
    void        close();
    void        negate();
    void        backspace();
    void        clear();
    bool        currentValue(double& v) const;
    void        equals();
    std::string findLastOp() const;
    std::string mapLiterals(int toBase, bool maskTo, int toWord) const;
};

}  // namespace calc
