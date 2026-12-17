/**
 * calc_engine.cpp — see calc_engine.h. Mirrors browser/src/lib/calc.ts function
 * for function; the comments that explain a rule live there and here alike.
 */
#include "calc_engine.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace calc {

namespace {

const char* const MINUS = "\xE2\x88\x92";   /* − */
const double kPi = 3.141592653589793;
const double kE  = 2.718281828459045;
const double kSqrtHalf = 0.7071067811865476;   /* Math.SQRT1_2 */

bool startsWith(const std::string& s, size_t p, const char* t)
{
    size_t n = strlen(t);
    return s.size() - p >= n && s.compare(p, n, t) == 0;
}
bool endsWith(const std::string& s, const std::string& t)
{
    return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}
std::string rtrim(const std::string& s)
{
    size_t n = s.size();
    while (n && s[n - 1] == ' ') n--;
    return s.substr(0, n);
}
std::string upper(std::string s)
{
    for (auto& c : s) c = (char)toupper((unsigned char)c);
    return s;
}
bool isDigit(char c) { return c >= '0' && c <= '9'; }
int hexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
bool isInteger(double x) { return std::isfinite(x) && x == std::floor(x); }

/* ---- the lexer ---- */

enum class TK : uint8_t { NUM, CONST, FUNC, OP, POST, PRE, LP, RP };
/* pos..end is the token's source text; s is its canonical name. */
struct Tok { TK k; std::string s; size_t pos, end; double v = 0; uint64_t i = 0; };

/* The first failure of the evaluation under way. The platform builds without
 * C++ exceptions, so a failure is recorded and the caller returns at once
 * wherever going on would loop or divide by zero; elsewhere the evaluation
 * runs on to its end on whatever value it has, and evaluate() reports this. */
Err s_err = Err::NONE;
void fail(Err e) { if (s_err == Err::NONE) s_err = e; }

/* Display form → canonical name. Longest forms first where one is a prefix of
 * another ("sinh⁻¹(" before "sinh(" before "sin("). */
struct Form { const char* form; const char* name; };
const Form REAL_FUNCS[] = {
    { "sinh⁻¹(", "asinh" }, { "cosh⁻¹(", "acosh" }, { "tanh⁻¹(", "atanh" },
    { "sin⁻¹(", "asin" }, { "cos⁻¹(", "acos" }, { "tan⁻¹(", "atan" },
    { "asinh(", "asinh" }, { "acosh(", "acosh" }, { "atanh(", "atanh" },
    { "asin(", "asin" }, { "acos(", "acos" }, { "atan(", "atan" },
    { "sinh(", "sinh" }, { "cosh(", "cosh" }, { "tanh(", "tanh" },
    { "sin(", "sin" }, { "cos(", "cos" }, { "tan(", "tan" },
    { "log₂(", "log2" }, { "log2(", "log2" }, { "log(", "log" }, { "ln(", "ln" },
    { "abs(", "abs" }, { "³√(", "cbrt" }, { "cbrt(", "cbrt" }, { "√(", "sqrt" }, { "sqrt(", "sqrt" },
};
struct Word { const char* w; TK k; const char* s; };
const Word REAL_WORDS[] = {
    { "yroot", TK::OP, "yroot" }, { "mod", TK::OP, "mod" }, { "Ans", TK::CONST, "Ans" },
    { "pi", TK::CONST, "π" }, { "π", TK::CONST, "π" }, { "e", TK::CONST, "e" },
    { "⁻¹", TK::POST, "⁻¹" }, { "²", TK::POST, "²" }, { "³", TK::POST, "³" },
    { "!", TK::POST, "!" }, { "%", TK::POST, "%" },
    { "+", TK::OP, "+" }, { "−", TK::OP, "−" }, { "-", TK::OP, "−" }, { "×", TK::OP, "×" },
    { "*", TK::OP, "×" }, { "÷", TK::OP, "÷" }, { "/", TK::OP, "÷" }, { "^", TK::OP, "^" },
};
/* Words are matched case-insensitively and before a literal, so the A and D of
 * AND are never read as hex digits. */
const Word PROG_WORDS[] = {
    { "NAND", TK::OP, "NAND" }, { "AND", TK::OP, "AND" }, { "XOR", TK::OP, "XOR" },
    { "NOR", TK::OP, "NOR" }, { "OR", TK::OP, "OR" }, { "NOT", TK::PRE, "NOT" },
    { "MOD", TK::OP, "mod" }, { "ROL", TK::OP, "RoL" }, { "ROR", TK::OP, "RoR" },
    { "ANS", TK::CONST, "Ans" }, { "<<", TK::OP, "<<" }, { ">>", TK::OP, ">>" },
    { "+", TK::OP, "+" }, { "−", TK::OP, "−" }, { "-", TK::OP, "−" }, { "×", TK::OP, "×" },
    { "*", TK::OP, "×" }, { "÷", TK::OP, "÷" }, { "/", TK::OP, "÷" },
};

bool progWordAt(const std::string& up, size_t p, const Word** out)
{
    for (const Word& w : PROG_WORDS) {
        if (startsWith(up, p, w.w)) { if (out) *out = &w; return true; }
    }
    return false;
}

std::vector<Tok> lex(const std::string& src, bool prog, int base)
{
    std::vector<Tok> out;
    const std::string up = prog ? upper(src) : std::string();
    size_t p = 0;
    while (p < src.size()) {
        char c = src[p];
        if (c == ' ') { p++; continue; }
        if (c == '(') { out.push_back({ TK::LP, "(", p, p + 1 }); p++; continue; }
        if (c == ')') { out.push_back({ TK::RP, ")", p, p + 1 }); p++; continue; }
        if (prog) {
            const Word* w = nullptr;
            if (progWordAt(up, p, &w)) {
                size_t n = strlen(w->w);
                out.push_back({ w->k, w->s, p, p + n });
                p += n;
                continue;
            }
            size_t i = p;
            uint64_t v = 0;
            while (i < src.size() && hexVal(src[i]) >= 0) {
                const Word* x = nullptr;
                if (progWordAt(up, i, &x) && strlen(x->w) > 1) break;
                int d = hexVal(src[i]);
                if (d >= base) { fail(Err::SYNTAX); return out; }
                v = v * (uint64_t)base + (uint64_t)d;
                i++;
            }
            if (i == p) { fail(Err::SYNTAX); return out; }
            Tok t{ TK::NUM, src.substr(p, i - p), p, i };
            t.i = v;
            out.push_back(t);
            p = i;
            continue;
        }
        bool hit = false;
        for (const Form& f : REAL_FUNCS) {
            if (startsWith(src, p, f.form)) {
                size_t n = strlen(f.form);
                out.push_back({ TK::FUNC, f.name, p, p + n });
                p += n;
                hit = true;
                break;
            }
        }
        if (hit) continue;
        if (isDigit(c) || c == '.') {
            size_t i = p;
            while (i < src.size() && isDigit(src[i])) i++;
            if (i < src.size() && src[i] == '.') { i++; while (i < src.size() && isDigit(src[i])) i++; }
            if (i - p == 1 && c == '.') { fail(Err::SYNTAX); return out; }
            std::string num = src.substr(p, i - p);
            if (i < src.size() && src[i] == 'E') {
                num += 'E';
                i++;
                if (i < src.size() && (src[i] == '+' || src[i] == '-')) num += src[i++];
                else if (startsWith(src, i, MINUS)) { num += '-'; i += 3; }
                size_t d0 = i;
                while (i < src.size() && isDigit(src[i])) num += src[i++];
                if (i == d0) { fail(Err::SYNTAX); return out; }
            }
            if (i < src.size() && (isDigit(src[i]) || src[i] == '.')) { fail(Err::SYNTAX); return out; }
            Tok t{ TK::NUM, src.substr(p, i - p), p, i };
            t.v = strtod(num.c_str(), nullptr);
            out.push_back(t);
            p = i;
            continue;
        }
        for (const Word& w : REAL_WORDS) {
            if (startsWith(src, p, w.w)) {
                size_t n = strlen(w.w);
                out.push_back({ w.k, w.s, p, p + n });
                p += n;
                hit = true;
                break;
            }
        }
        if (hit) continue;
        fail(Err::SYNTAX);
        return out;
    }
    return out;
}

/* ---- real arithmetic ---- */

const double LANCZOS[] = { 0.99999999999980993, 676.5203681218851, -1259.1392167224028,
    771.32342877765313, -176.61502916214059, 12.507343278686905, -0.13857109526572012,
    9.9843695780195716e-6, 1.5056327351493116e-7 };

double gammaFn(double z)
{
    if (z < 0.5) return kPi / (std::sin(kPi * z) * gammaFn(1 - z));
    z -= 1;
    double x = LANCZOS[0];
    for (int i = 1; i < 9; i++) x += LANCZOS[i] / (z + i);
    double t = z + 7.5;
    return std::sqrt(2 * kPi) * std::pow(t, z + 0.5) * std::exp(-t) * x;
}

double factorial(double n)
{
    if (isInteger(n)) {
        if (n < 0) { fail(Err::DOMAIN); return 0; }
        if (n > 170) { fail(Err::OVERFLOW); return 0; }
        double r = 1;
        for (int i = 2; i <= (int)n; i++) r *= i;
        return r;
    }
    if (n < 0 && isInteger(n + 1)) { fail(Err::DOMAIN); return 0; }
    /* Γ of a half-integer from Γ(½) = √π by the recurrence, exactly to the
     * last digit, which the Lanczos sum is not */
    double z = n + 1;
    if (isInteger(z - 0.5) && std::fabs(z) < 200) {
        double g = std::sqrt(kPi), a = 0.5;
        while (a < z) { g *= a; a += 1; }
        while (a > z) { a -= 1; g /= a; }
        return g;
    }
    return gammaFn(z);
}

/* A sum that cancels to a few ulps of its operands is a zero the binary
 * fractions could not represent: 0.1+0.2−0.3. */
double addSnap(double a, double b)
{
    double r = a + b;
    return r != 0 && std::fabs(r) < std::max(std::fabs(a), std::fabs(b)) * 1e-14 ? 0 : r;
}

/* A sine or cosine within an ulp of zero, of an argument that is not itself
 * tiny, is a multiple of π the double could not hold exactly. */
double snapTrig(double r, double x)
{
    return std::fabs(x) > 0.1 && std::fabs(r) < 1e-15 * std::max(1.0, std::fabs(x)) ? 0 : r;
}

/* Units in a full circle: 360 degrees, 400 gradians; 0 for radians. */
double circleOf(Angle a) { return a == Angle::DEG ? 360 : a == Angle::GRAD ? 400 : 0; }

double trig(const std::string& name, double x, double circle)
{
    if (circle) {
        double half = circle / 2, quarter = circle / 4, eighth = circle / 8;
        if (name == "tan") {
            double r = std::fmod(std::fmod(x, half) + half, half);
            if (r == quarter) fail(Err::DOMAIN);
            if (r == 0) return 0;
            if (r == eighth) return 1;
            if (r == quarter + eighth) return -1;
            return std::tan(r * kPi / half);
        }
        double r = std::fmod(std::fmod(x, circle) + circle, circle);
        if (std::fmod(r, quarter) == 0) {
            static const double S[] = { 0, 1, 0, -1 }, C[] = { 1, 0, -1, 0 };
            return name == "sin" ? S[(int)(r / quarter)] : C[(int)(r / quarter)];
        }
        if (std::fmod(r, eighth) == 0) {
            static const double S[] = { 1, 1, -1, -1 }, C[] = { 1, -1, -1, 1 };
            int k = ((int)(r / eighth) - 1) / 2;   /* 45°, 135°, 225°, 315° */
            return (name == "sin" ? S[k] : C[k]) * kSqrtHalf;
        }
        return name == "sin" ? std::sin(r * kPi / half) : std::cos(r * kPi / half);
    }
    if (name == "tan") {
        if (snapTrig(std::cos(x), x) == 0) fail(Err::DOMAIN);
        return snapTrig(std::tan(x), x);
    }
    return snapTrig(name == "sin" ? std::sin(x) : std::cos(x), x);
}

double applyFunc(const std::string& n, double x, double circle)
{
    auto toAng = [circle](double r) { return circle ? r * (circle / 2) / kPi : r; };
    if (n == "sin" || n == "cos" || n == "tan") return trig(n, x, circle);
    if (n == "asin") { if (x < -1 || x > 1) fail(Err::DOMAIN); return toAng(std::asin(x)); }
    if (n == "acos") { if (x < -1 || x > 1) fail(Err::DOMAIN); return toAng(std::acos(x)); }
    if (n == "atan") return toAng(std::atan(x));
    if (n == "sinh") return std::sinh(x);
    if (n == "cosh") return std::cosh(x);
    if (n == "tanh") return std::tanh(x);
    if (n == "asinh") return std::asinh(x);
    if (n == "acosh") { if (x < 1) fail(Err::DOMAIN); return std::acosh(x); }
    if (n == "atanh") { if (x <= -1 || x >= 1) fail(Err::DOMAIN); return std::atanh(x); }
    if (n == "ln") { if (x <= 0) fail(Err::DOMAIN); return std::log(x); }
    if (n == "log") { if (x <= 0) fail(Err::DOMAIN); return std::log10(x); }
    if (n == "log2") { if (x <= 0) fail(Err::DOMAIN); return std::log2(x); }
    if (n == "sqrt") { if (x < 0) fail(Err::DOMAIN); return std::sqrt(x); }
    if (n == "cbrt") return std::cbrt(x);
    if (n == "abs") return std::fabs(x);
    fail(Err::SYNTAX);
    return 0;
}

double power(double a, double b)
{
    if (a == 0 && b < 0) fail(Err::DIV0);
    double r = std::pow(a, b);
    if (std::isnan(r)) fail(Err::DOMAIN);
    return r;
}

double yroot(double x, double n)
{
    if (n == 0) fail(Err::DOMAIN);
    if (n == 2) { if (x < 0) fail(Err::DOMAIN); return std::sqrt(x); }
    if (n == 3) return std::cbrt(x);
    if (x < 0) {
        if (!isInteger(n) || std::fmod(n, 2) == 0) fail(Err::DOMAIN);
        return -std::pow(-x, 1 / n);
    }
    if (x == 0 && n < 0) fail(Err::DIV0);
    return std::pow(x, 1 / n);
}

/* ---- the parser ----
 *
 * Lowest to highest. Real: + −  |  × ÷ mod  |  implicit ×  |  unary − +  |  ^ yroot
 * (right-assoc)  |  postfix ! % ² ³ ⁻¹  |  primary. Implicit multiplication binds
 * tighter than ÷, so 1÷2π is 1÷(2π). Programmer: OR NOR | XOR | AND NAND |
 * << >> RoL RoR | + − | × ÷ mod | implicit × | unary − NOT | primary.
 * Unclosed parentheses close at the end.
 */

struct Val { double v = 0; uint64_t i = 0; bool pct = false; };

class Parser {
public:
    Parser(const std::vector<Tok>& t, const Cfg& c) : m_t(t), m_c(c) {}

    Val run()
    {
        if (m_t.empty()) { fail(Err::SYNTAX); return Val(); }
        Val r = m_c.prog ? progOr() : add();
        if (m_p < m_t.size()) fail(Err::SYNTAX);
        return r;
    }

private:
    const std::vector<Tok>& m_t;
    const Cfg&              m_c;
    size_t                  m_p = 0;

    const Tok* peek() const { return m_p < m_t.size() ? &m_t[m_p] : nullptr; }
    bool isOp(std::initializer_list<const char*> ops) const
    {
        const Tok* k = peek();
        if (!k || k->k != TK::OP) return false;
        for (const char* o : ops) if (k->s == o) return true;
        return false;
    }
    bool startsOperand() const
    {
        const Tok* k = peek();
        return k && (k->k == TK::NUM || k->k == TK::CONST || k->k == TK::FUNC ||
                     k->k == TK::LP || k->k == TK::PRE);
    }
    static Val real(double v, bool pct = false) { Val r; r.v = v; r.pct = pct; return r; }

    /* real */
    Val add()
    {
        Val l = mul();
        while (isOp({ "+", "−" })) {
            bool plus = m_t[m_p++].s == "+";
            Val r = mul();
            /* a ± b% is a ± (b% of a) */
            double rv = r.pct ? l.v * r.v : r.v;
            l = real(addSnap(l.v, plus ? rv : -rv));
        }
        return l;
    }
    Val mul()
    {
        Val l = implicit();
        while (isOp({ "×", "÷", "mod" })) {
            std::string op = m_t[m_p++].s;
            Val r = implicit();
            if (op == "×") { l = real(l.v * r.v); continue; }
            if (r.v == 0) fail(Err::DIV0);
            l = real(op == "÷" ? l.v / r.v : l.v - r.v * std::floor(l.v / r.v));
        }
        return l;
    }
    Val implicit()
    {
        Val l = unary();
        while (startsOperand()) l = real(l.v * unary().v);
        return l;
    }
    Val unary()
    {
        if (isOp({ "−" })) { m_p++; Val r = unary(); return real(-r.v, r.pct); }
        if (isOp({ "+" })) { m_p++; return unary(); }
        return pow();
    }
    Val pow()
    {
        Val b = postfix();
        if (isOp({ "^", "yroot" })) {
            bool isPow = m_t[m_p++].s == "^";
            Val e = unary();
            return real(isPow ? power(b.v, e.v) : yroot(b.v, e.v));
        }
        return b;
    }
    Val postfix()
    {
        Val x = primary();
        for (const Tok* k = peek(); k && k->k == TK::POST; k = peek()) {
            m_p++;
            if (k->s == "!")       x = real(factorial(x.v));
            else if (k->s == "%")  x = real(x.v / 100, true);
            else if (k->s == "²")  x = real(x.v * x.v);
            else if (k->s == "³")  x = real(x.v * x.v * x.v);
            else if (k->s == "⁻¹") { if (x.v == 0) fail(Err::DIV0); x = real(1 / x.v); }
        }
        return x;
    }
    Val primary()
    {
        if (m_p >= m_t.size()) { fail(Err::SYNTAX); return Val(); }
        const Tok& k = m_t[m_p++];
        if (k.k == TK::NUM) return real(k.v);
        if (k.k == TK::CONST) return real(k.s == "π" ? kPi : k.s == "e" ? kE : m_c.ans);
        if (k.k == TK::LP || k.k == TK::FUNC) {
            Val inner = add();
            if (peek() && peek()->k == TK::RP) m_p++;
            else if (m_p < m_t.size()) fail(Err::SYNTAX);
            if (k.k == TK::LP) return real(inner.v);
            return real(applyFunc(k.s, inner.v, circleOf(m_c.angle)));
        }
        fail(Err::SYNTAX);
        return Val();
    }

    /* programmer */
    Val m(uint64_t v) const { Val r; r.i = maskInt(v, m_c.word); return r; }
    int64_t s(uint64_t v) const { return toSigned(v, m_c.word); }

    Val progOr()
    {
        Val l = progXor();
        while (isOp({ "OR", "NOR" })) {
            bool nor = m_t[m_p++].s == "NOR";
            Val r = progXor();
            l = m(nor ? ~(l.i | r.i) : l.i | r.i);
        }
        return l;
    }
    Val progXor()
    {
        Val l = progAnd();
        while (isOp({ "XOR" })) { m_p++; Val r = progAnd(); l = m(l.i ^ r.i); }
        return l;
    }
    Val progAnd()
    {
        Val l = progShift();
        while (isOp({ "AND", "NAND" })) {
            bool nand = m_t[m_p++].s == "NAND";
            Val r = progShift();
            l = m(nand ? ~(l.i & r.i) : l.i & r.i);
        }
        return l;
    }
    Val progShift()
    {
        Val l = progAdd();
        while (isOp({ "<<", ">>", "RoL", "RoR" })) {
            std::string op = m_t[m_p++].s;
            uint64_t a = l.i, b = progAdd().i, w = (uint64_t)m_c.word;
            if (op == "RoL" || op == "RoR") {
                uint64_t n = b % w;
                if (op == "RoR") n = (w - n) % w;
                l = m(n == 0 ? a : (a << n) | (a >> (w - n)));
                continue;
            }
            uint64_t n = b >= w ? w : b;
            if (op == "<<") { l = m(n >= 64 ? 0 : a << n); continue; }
            if (m_c.sgn) {
                int64_t x = s(a);
                l = m((uint64_t)(n >= 64 ? (x < 0 ? -1 : 0) : x >> n));
            } else {
                l = m(n >= 64 ? 0 : a >> n);
            }
        }
        return l;
    }
    Val progAdd()
    {
        Val l = progMul();
        while (isOp({ "+", "−" })) {
            bool plus = m_t[m_p++].s == "+";
            Val r = progMul();
            l = m(plus ? l.i + r.i : l.i - r.i);
        }
        return l;
    }
    Val progMul()
    {
        Val l = progImplicit();
        while (isOp({ "×", "÷", "mod" })) {
            std::string op = m_t[m_p++].s;
            Val r = progImplicit();
            if (op == "×") { l = m(l.i * r.i); continue; }
            if (r.i == 0) { fail(Err::DIV0); continue; }
            if (m_c.sgn) {
                int64_t x = s(l.i), y = s(r.i);
                if (x == INT64_MIN && y == -1) l = m(op == "÷" ? (uint64_t)x : 0);
                else l = m((uint64_t)(op == "÷" ? x / y : x % y));
            } else {
                l = m(op == "÷" ? l.i / r.i : l.i % r.i);
            }
        }
        return l;
    }
    Val progImplicit()
    {
        Val l = progUnary();
        while (startsOperand()) l = m(l.i * progUnary().i);
        return l;
    }
    Val progUnary()
    {
        if (isOp({ "−" })) { m_p++; return m(0 - progUnary().i); }
        if (isOp({ "+" })) { m_p++; return progUnary(); }
        const Tok* k = peek();
        if (k && k->k == TK::PRE) { m_p++; return m(~progUnary().i); }
        return progPrimary();
    }
    Val progPrimary()
    {
        if (m_p >= m_t.size()) { fail(Err::SYNTAX); return Val(); }
        const Tok& k = m_t[m_p++];
        if (k.k == TK::NUM) return m(k.i);
        if (k.k == TK::CONST) return m(m_c.ansInt);
        if (k.k == TK::LP) {
            Val inner = progOr();
            if (peek() && peek()->k == TK::RP) m_p++;
            else if (m_p < m_t.size()) fail(Err::SYNTAX);
            return inner;
        }
        fail(Err::SYNTAX);
        return Val();
    }
};

/* ---- formatting ---- */

/* Digits and decimal exponent of |v|: `sig` significant digits, or the fewest
 * that read back as the same double when sig is 0. */
void digitsOf(double v, int sig, std::string& d, int& x)
{
    char buf[40];
    double a = std::fabs(v);
    if (sig) {
        snprintf(buf, sizeof buf, "%.*e", sig - 1, a);
    } else {
        for (int p = 0; p <= 16; p++) {
            snprintf(buf, sizeof buf, "%.*e", p, a);
            if (strtod(buf, nullptr) == a) break;
        }
    }
    const char* e = strchr(buf, 'e');
    x = e ? atoi(e + 1) : 0;
    d.clear();
    for (const char* q = buf; *q && q != e; q++) if (isDigit(*q)) d += *q;
    while (d.size() > 1 && d.back() == '0') d.pop_back();
}

std::string layoutDigits(bool neg, const std::string& d, int x)
{
    std::string s;
    if (x >= -7 && x < 15) {
        if (x >= 0) {
            std::string in = d.substr(0, std::min((size_t)x + 1, d.size()));
            while ((int)in.size() < x + 1) in += '0';
            std::string frac = (size_t)x + 1 < d.size() ? d.substr(x + 1) : "";
            s = frac.empty() ? in : in + "." + frac;
        } else {
            s = "0." + std::string(-x - 1, '0') + d;
        }
    } else {
        s = d.substr(0, 1);
        if (d.size() > 1) s += "." + d.substr(1);
        s += "E";
        if (x < 0) s += MINUS;
        s += std::to_string(std::abs(x));
    }
    return neg ? MINUS + s : s;
}

/* ---- the keypad state machine's tables ---- */

const char* const REAL_BINOPS[] = { "yroot", "mod", "+", "−", "×", "÷", "^" };
const char* const PROG_BINOPS[] = { "NAND", "XOR", "NOR", "AND", "OR", "RoL", "RoR", "mod",
                                    "<<", ">>", "+", "−", "×", "÷" };
const char* const WORD_OPS[] = { "yroot", "mod", "NAND", "XOR", "NOR", "AND", "OR", "RoL", "RoR",
                                 "<<", ">>" };

bool isWordOp(const std::string& op)
{
    for (const char* w : WORD_OPS) if (op == w) return true;
    return false;
}
template <size_t N>
bool inList(const char* const (&list)[N], const std::string& s)
{
    for (const char* x : list) if (s == x) return true;
    return false;
}

/* What a key appends, for the operand-starting keys. */
const Form INSERT[] = {
    { "sin(", "sin" }, { "cos(", "cos" }, { "tan(", "tan" },
    { "sin⁻¹(", "asin" }, { "cos⁻¹(", "acos" }, { "tan⁻¹(", "atan" },
    { "sinh(", "sinh" }, { "cosh(", "cosh" }, { "tanh(", "tanh" },
    { "sinh⁻¹(", "asinh" }, { "cosh⁻¹(", "acosh" }, { "tanh⁻¹(", "atanh" },
    { "ln(", "ln" }, { "log(", "log" }, { "log₂(", "log2" }, { "e^(", "exp" }, { "10^(", "pow10" },
    { "√(", "sqrt" }, { "³√(", "cbrt" }, { "abs(", "abs" }, { "π", "pi" }, { "e", "e" },
    { "Ans", "Ans" }, { "(", "(" }, { "NOT ", "NOT" },
};
const char* insertFor(const std::string& id)
{
    for (const Form& f : INSERT) if (id == f.name) return f.form;
    return nullptr;
}
const Form POSTFIX[] = { { "!", "!" }, { "%", "%" }, { "²", "sq" }, { "³", "cube" }, { "⁻¹", "recip" } };
const char* postfixFor(const std::string& id)
{
    for (const Form& f : POSTFIX) if (id == f.name) return f.form;
    return nullptr;
}
const char* const TRIG[] = { "sin", "cos", "tan", "asin", "acos", "atan" };
/* The scientific keys' 2nd functions. */
const Form SECOND[] = {
    { "sin", "asin" }, { "cos", "acos" }, { "tan", "atan" }, { "pi", "e" }, { "ln", "exp" },
    { "log", "pow10" }, { "sqrt", "cbrt" }, { "^", "yroot" }, { "sq", "cube" }, { "recip", "abs" },
    { "!", "log2" }, { "EE", "mod" }, { "M+", "M−" },
};
/* Key faces, where the id is not its own label. */
const Form LABEL[] = {
    { "asin", "sin⁻¹" }, { "acos", "cos⁻¹" }, { "atan", "tan⁻¹" }, { "sinh", "sinh" },
    { "cosh", "cosh" }, { "tanh", "tanh" }, { "asinh", "sinh⁻¹" }, { "acosh", "cosh⁻¹" },
    { "atanh", "tanh⁻¹" }, { "pi", "π" }, { "exp", "eˣ" }, { "pow10", "10ˣ" }, { "ln", "ln" },
    { "log", "log" }, { "log2", "log₂" }, { "sqrt", "√x" }, { "cbrt", "³√x" }, { "^", "xʸ" },
    { "yroot", "ʸ√x" }, { "sq", "x²" }, { "cube", "x³" }, { "recip", "1/x" }, { "abs", "|x|" },
    { "!", "x!" }, { "EE", "EE" }, { "mod", "mod" },
};

/* Every multi-character piece a key appends, for ⌫ to take back whole, longest
 * first. */
const std::vector<std::string>& pieces()
{
    static std::vector<std::string> v;
    if (v.empty()) {
        for (const Form& f : INSERT) v.push_back(f.form);
        for (const char* w : WORD_OPS) v.push_back(std::string(" ") + w + " ");
        v.push_back("⁻¹");
        v.push_back("NOT");
        std::stable_sort(v.begin(), v.end(),
                         [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
    }
    return v;
}

const size_t HISTORY_MAX = 50;
const size_t LITERAL_MAX = 20;
const size_t EXPR_MAX    = 200;

int depthOf(const std::string& s)
{
    int d = 0;
    for (char c : s) d += c == '(' ? 1 : c == ')' ? -1 : 0;
    return d;
}

/* Strip the last UTF-8 code point. */
std::string dropLast(const std::string& s)
{
    size_t n = s.size();
    while (n && ((unsigned char)s[n - 1] & 0xC0) == 0x80) n--;
    return s.substr(0, n ? n - 1 : 0);
}

}  // namespace

/* ---- public free functions ---- */

const char* errorText(Err e)
{
    switch (e) {
    case Err::SYNTAX:   return "Syntax error";
    case Err::DIV0:     return "Can't divide by 0";
    case Err::DOMAIN:   return "Invalid input";
    case Err::OVERFLOW: return "Overflow";
    default:            return "";
    }
}

uint64_t maskInt(uint64_t v, int word)
{
    return word >= 64 ? v : v & ((1ull << word) - 1);
}

int64_t toSigned(uint64_t v, int word)
{
    if (word >= 64) return (int64_t)v;
    return (v >> (word - 1)) & 1 ? (int64_t)(v | ~((1ull << word) - 1)) : (int64_t)v;
}

Result evaluate(const std::string& expr, const Cfg& c)
{
    Result res;
    s_err = Err::NONE;
    std::vector<Tok> toks = lex(expr, c.prog, c.base);
    Val r;
    if (s_err == Err::NONE) r = Parser(toks, c).run();
    if (s_err != Err::NONE) { res.err = s_err; return res; }
    if (c.prog) { res.i = r.i; return res; }
    if (std::isnan(r.v)) { res.err = Err::DOMAIN; return res; }
    if (!std::isfinite(r.v)) { res.err = Err::OVERFLOW; return res; }
    res.v = r.v == 0 ? 0 : r.v;
    return res;
}

std::string formatReal(double v)
{
    if (v == 0) return "0";
    std::string d;
    int x;
    digitsOf(v, 15, d, x);
    return layoutDigits(v < 0, d, x);
}

std::string realLiteral(double v)
{
    if (v == 0) return "0";
    std::string d;
    int x;
    digitsOf(v, 0, d, x);
    return layoutDigits(v < 0, d, x);
}

std::string formatInt(uint64_t v, int base, int word, bool sgn)
{
    if (base == 10 && sgn) {
        int64_t s = toSigned(v, word);
        if (s < 0) return MINUS + std::to_string(0 - (uint64_t)s);
        return std::to_string(s);
    }
    if (v == 0) return "0";
    std::string out;
    for (; v; v /= (uint64_t)base) out += "0123456789ABCDEF"[v % (uint64_t)base];
    std::reverse(out.begin(), out.end());
    return out;
}

/* A literal is a digit run not touching a letter, so the exponent of 1.5E20
 * and the A of AND stay alone. */
std::string group(const std::string& s, bool prog, int base)
{
    auto isLit = [prog](char c) { return prog ? hexVal(c) >= 0 : isDigit(c); };
    auto isWordChar = [](size_t i, const std::string& str) {
        if (i >= str.size()) return false;
        char c = str[i];
        return isalnum((unsigned char)c) || c == '.';
    };
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (!isLit(s[i]) || (i > 0 && isWordChar(i - 1, s))) { out += s[i++]; continue; }
        size_t j = i;
        while (j < s.size() && isLit(s[j])) j++;
        if (isWordChar(j, s) && s[j] != '.') { out += s.substr(i, j - i); i = j; continue; }
        std::string run = s.substr(i, j - i);
        size_t n = !prog || base == 10 || base == 8 ? 3 : 4;
        char sep = prog && base != 10 ? ' ' : ',';
        for (size_t k = 0; k < run.size(); k++) {
            if (k > 0 && (run.size() - k) % n == 0) out += sep;
            out += run[k];
        }
        i = j;
        /* the fraction after a decimal point stays ungrouped */
        if (!prog && i < s.size() && s[i] == '.') {
            out += s[i++];
            while (i < s.size() && isDigit(s[i])) out += s[i++];
        }
    }
    return out;
}

/* ---- the keypad state machine ---- */

Cfg Calc::cfg() const
{
    Cfg c;
    c.prog = prog();
    c.angle = angle;
    c.base = base;
    c.word = word;
    c.sgn = sgn;
    c.ans = ans;
    c.ansInt = ansInt;
    return c;
}

std::string Calc::exprText() const { return group(expr, prog(), base); }

std::string Calc::preview() const
{
    if (done || expr.empty() || kind() != Kind::OPERAND) return "";
    if (isLoneLiteral()) return "";
    Result r = evaluate(evalText(), cfg());
    if (r.err != Err::NONE) return "";
    return prog() ? fmtInt(r.i, base) : group(formatReal(r.v), false, 10);
}

uint64_t Calc::progValue()
{
    if (done) return m_resInt;
    if (expr.empty()) return 0;
    if (kind() == Kind::OPERAND) {
        Result r = evaluate(expr, cfg());
        if (r.err == Err::NONE) m_lastProg = r.i;
    }
    return m_lastProg;
}

std::string Calc::fmtInt(uint64_t v, int b) const { return group(formatInt(v, b, word, sgn), true, b); }

bool Calc::keyEnabled(const char* id) const
{
    if (!prog()) return true;
    if (id[0] && !id[1] && hexVal(id[0]) >= 0 && !(id[0] >= 'a' && id[0] <= 'f')) return hexVal(id[0]) < base;
    return strcmp(id, ".") != 0;
}

const char* Calc::keyNow(const char* id) const
{
    if (inv && !prog()) {
        for (const Form& f : SECOND) if (!strcmp(id, f.form)) return f.name;
    }
    return id;
}

const char* Calc::keyLabel(const char* id) const
{
    std::string now = keyNow(id);
    if (hyp && inList(TRIG, now)) now += "h";
    for (const Form& f : LABEL) if (now == f.form) return f.name;
    return keyNow(id);
}

void Calc::setMode(Mode m)
{
    if (m == mode) return;
    bool wasProg = prog();
    mode = m;
    inv = hyp = false;
    if (wasProg != prog()) {
        if (prog()) ansInt = std::isfinite(ans) && std::fabs(ans) < 9223372036854775808.0
                             ? maskInt((uint64_t)(int64_t)std::trunc(ans), word) : 0;
        else ans = sgn ? (double)toSigned(ansInt, word) : (double)ansInt;
        clear();
    }
}

void Calc::setBase(int b)
{
    if (b == base) return;
    expr = mapLiterals(b, false, word);
    base = b;
    if (done) result = fmtInt(m_resInt, b);
}

void Calc::setWord(int w)
{
    word = w;
    expr = mapLiterals(base, true, w);
    ansInt = maskInt(ansInt, w);
    m_resInt = maskInt(m_resInt, w);
    m_lastProg = maskInt(m_lastProg, w);
    if (done) result = fmtInt(m_resInt, base);
}

void Calc::setSigned(bool s)
{
    sgn = s;
    if (done) result = fmtInt(m_resInt, base);
}

void Calc::press(const char* key)
{
    error.clear();
    std::string id = keyNow(key);
    if (id == "2nd") { inv = !inv; return; }
    if (id == "hyp") { hyp = !hyp; return; }
    inv = false;

    if (id.size() == 1 && hexVal(id[0]) >= 0 && !(id[0] >= 'a' && id[0] <= 'f')) return digit(id[0]);
    if (const char* p = postfixFor(id)) return postfix(p);
    if (inList(TRIG, id)) {
        std::string name = hyp ? id + "h" : id;
        hyp = false;
        return operand(insertFor(name));
    }
    if (const char* ins = insertFor(id)) return operand(ins);
    if (inList(REAL_BINOPS, id) || inList(PROG_BINOPS, id)) return binary(id);
    if (id == ".")  return point();
    if (id == "EE") return exponent();
    if (id == ")")  return close();
    if (id == "±")  return negate();
    if (id == "=")  return equals();
    if (id == "AC") return clear();
    if (id == "⌫")  return backspace();
    if (id == "MC") { memory = 0; return; }
    if (id == "MR") return operand(formatReal(memory));
    if (id == "M+" || id == "M−") {
        double v;
        if (currentValue(v)) memory = addSnap(memory, id == "M+" ? v : -v);
    }
}

const char* Calc::keyFor(uint32_t key) const
{
    switch (key) {
    case 10: case 13: case '=': return "=";
    case 8:   return "⌫";
    case 127: return "AC";
    case '+': return "+";
    case '-': return "−";
    case '*': return "×";
    case '/': return "÷";
    case '(': return "(";
    case ')': return ")";
    }
    static const char* const DIGITS[] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
                                          "A", "B", "C", "D", "E", "F" };
    if (key >= '0' && key <= '9') return DIGITS[key - '0'];
    if (prog()) {
        if (key < 128 && hexVal((char)key) >= 0) return DIGITS[hexVal((char)key)];
        switch (key) {
        case '&': return "AND";
        case '|': return "OR";
        case '^': return "XOR";
        case '~': return "NOT";
        case '<': return "<<";
        case '>': return ">>";
        case '%': return "mod";
        }
        return nullptr;
    }
    switch (key) {
    case '.': case ',': return ".";
    case '%': return "%";
    case '^': return "^";
    case '!': return "!";
    case 'x': return "×";
    case 'p': return "pi";
    case 'e': return "e";
    case 'E': return "EE";
    case 's': return "sin";
    case 'c': return "cos";
    case 't': return "tan";
    case 'l': return "ln";
    case 'g': return "log";
    case 'r': return "sqrt";
    case 'a': return "Ans";
    }
    return nullptr;
}

void Calc::recall(size_t i)
{
    if (i >= history.size()) return;
    HistoryEntry h = history[i];
    if ((h.mode == Mode::PROG) != prog()) setMode(h.mode);
    if (prog()) {
        m_resInt = maskInt(strtoull(h.value.c_str(), nullptr, 10), word);
        result = fmtInt(m_resInt, base);
    } else {
        m_resVal = strtod(h.value.c_str(), nullptr);
        result = group(formatReal(m_resVal), false, 10);
    }
    expr = h.expr;
    done = true;
    error.clear();
    m_lastOp.clear();
}

/* -- internals -- */

std::string Calc::endsWithBinop(const std::string& s) const
{
    auto check = [&](const char* op) -> int {
        if (!endsWith(s, op)) return 0;
        if (!strcmp(op, "−")) return kindOf(s.substr(0, s.size() - 3)) == Kind::OPERAND ? 1 : -1;
        return 1;
    };
    if (prog()) {
        for (const char* op : PROG_BINOPS) { int r = check(op); if (r) return r > 0 ? op : ""; }
    } else {
        for (const char* op : REAL_BINOPS) { int r = check(op); if (r) return r > 0 ? op : ""; }
    }
    return "";
}

Calc::Kind Calc::kindOf(const std::string& raw) const
{
    std::string s = rtrim(raw);
    if (s.empty()) return Kind::EMPTY;
    char last = s.back();
    if (last == '(' || (prog() && endsWith(upper(s), "NOT"))) return Kind::OPEN;
    if (!prog()) {
        if (last == 'E') return Kind::EXP;
        size_t n = s.size();
        if (endsWith(s, "+") && n >= 3 && s[n - 2] == 'E' && isDigit(s[n - 3])) return Kind::EXP;
        if (endsWith(s, MINUS) && n >= 5 && s[n - 4] == 'E' && isDigit(s[n - 5])) return Kind::EXP;
    }
    if (endsWith(s, MINUS)) {
        Kind before = kindOf(s.substr(0, s.size() - 3));
        return before == Kind::OPERAND ? Kind::BINOP : Kind::NEG;
    }
    if (!endsWithBinop(s).empty()) return Kind::BINOP;
    return Kind::OPERAND;
}

std::string Calc::tailLiteral() const
{
    Kind k = kind();
    if (k != Kind::OPERAND && k != Kind::EXP) return "";
    const std::string& s = expr;
    size_t i = s.size();
    auto ok = [this](char c) { return prog() ? hexVal(c) >= 0 : isDigit(c) || c == '.'; };
    while (i > 0 && ok(s[i - 1])) i--;
    if (!prog()) {
        /* through an exponent back to its mantissa */
        size_t j = i;
        if (j > 0 && s[j - 1] == '+' && j > 1 && s[j - 2] == 'E') j--;
        else if (j >= 4 && s.compare(j - 3, 3, MINUS) == 0 && s[j - 4] == 'E') j -= 3;
        if (j > 0 && s[j - 1] == 'E') {
            j--;
            while (j > 0 && (isDigit(s[j - 1]) || s[j - 1] == '.')) j--;
            return s.substr(j);
        }
    }
    return s.substr(i);
}

/* A bare number previews nothing; one with an exponent previews its value. */
bool Calc::isLoneLiteral() const
{
    std::string s = expr;
    if (startsWith(s, 0, "(−")) s = s.substr(4);
    else if (startsWith(s, 0, MINUS)) s = s.substr(3);
    return !s.empty() && s.find('E') == std::string::npos && tailLiteral() == s;
}

/** The expression as evaluated: a carried answer at its head at full precision. */
std::string Calc::evalText() const
{
    if (!m_carry || !startsWith(expr, 0, m_carryText.c_str())) return expr;
    size_t n = m_carryText.size();
    if (n < expr.size()) {
        char next = expr[n];
        if (isDigit(next) || next == '.' || next == 'E') return expr;
    }
    return realLiteral(m_carryV) + expr.substr(n);
}

void Calc::startFresh()
{
    if (!done) return;
    expr.clear();
    done = false;
    result.clear();
    m_carry = false;
}

void Calc::continueFromResult()
{
    if (!done) return;
    if (prog()) {
        expr = formatInt(m_resInt, base, word, sgn);
    } else {
        expr = formatReal(m_resVal);
        m_carry = true;
        m_carryText = expr;
        m_carryV = m_resVal;
    }
    done = false;
    result.clear();
}

void Calc::append(const std::string& s)
{
    if (expr.size() + s.size() <= EXPR_MAX) expr += s;
}

void Calc::digit(char d)
{
    if (prog() && hexVal(d) >= base) return;
    if (!prog() && hexVal(d) > 9) return;
    startFresh();
    std::string lit = tailLiteral();
    if (prog()) {
        uint64_t v = 0;
        for (char c : lit + d) {
            uint64_t dv = (uint64_t)hexVal(c);
            if (v > (UINT64_MAX - dv) / (uint64_t)base) return;
            v = v * (uint64_t)base + dv;
        }
        if (v != maskInt(v, word)) return;
    } else {
        size_t n = 0;
        for (char c : lit) if (isDigit(c)) n++;
        if (n >= LITERAL_MAX) return;
    }
    if (lit == "0") { expr.back() = d; return; }
    /* after a bracket, a constant or a postfix the × is written out */
    if (lit.empty() && kind() == Kind::OPERAND) append("×");
    append(std::string(1, d));
}

void Calc::point()
{
    if (prog()) return;
    startFresh();
    if (kind() == Kind::EXP) return;
    std::string lit = tailLiteral();
    if (lit.find('.') != std::string::npos || lit.find('E') != std::string::npos) return;
    append(lit.empty() ? "0." : ".");
}

void Calc::exponent()
{
    if (prog()) return;
    continueFromResult();
    std::string lit = tailLiteral();
    if (lit.empty() || lit.find('E') != std::string::npos || kind() != Kind::OPERAND) return;
    append("E");
}

void Calc::operand(const std::string& text)
{
    startFresh();
    if ((isDigit(text[0]) || startsWith(text, 0, MINUS)) && kind() == Kind::OPERAND) append("×");
    append(text);
}

void Calc::binary(const std::string& op)
{
    if (prog() ? !inList(PROG_BINOPS, op) : !inList(REAL_BINOPS, op)) return;
    continueFromResult();
    std::string form = isWordOp(op) ? " " + op + " " : op;
    bool minus = op == "−";
    Kind k = kind();
    if (k == Kind::EMPTY) { expr = minus ? op : "0" + form; return; }
    if (k == Kind::EXP) {
        if ((minus || op == "+") && endsWith(rtrim(expr), "E")) append(op);
        return;
    }
    if (k == Kind::OPEN) { if (minus) append(op); return; }
    if (k == Kind::NEG) {
        if (minus) return;
        std::string s = rtrim(expr);
        expr = s.substr(0, s.size() - 3);
        k = kind();
        if (k != Kind::BINOP) return;
    }
    if (k == Kind::BINOP) {
        std::string s = rtrim(expr);
        std::string last = endsWithBinop(s);
        if (minus && last != "+" && last != "−") { append(op); return; }
        expr = rtrim(s.substr(0, s.size() - last.size())) + form;
        return;
    }
    append(form);
}

void Calc::postfix(const char* p)
{
    if (prog()) return;
    continueFromResult();
    if (kind() != Kind::OPERAND) return;
    append(p);
}

void Calc::close()
{
    if (done || kind() != Kind::OPERAND) return;
    if (depthOf(expr) > 0) append(")");
}

void Calc::negate()
{
    if (done) {
        if (prog()) {
            m_resInt = maskInt(0 - m_resInt, word);
            result = fmtInt(m_resInt, base);
        } else {
            m_resVal = -m_resVal;
            result = group(formatReal(m_resVal), false, 10);
        }
        return;
    }
    bool operandEnd = kind() == Kind::OPERAND;
    std::string lit = operandEnd ? tailLiteral() : "";
    size_t at = expr.size() - lit.size();
    if (lit.empty()) {
        /* a constant or Ans at the end is the operand too */
        const char* c = nullptr;
        for (const char* k : { "π", "e", "Ans" }) if (endsWith(expr, k)) c = k;
        if (c && operandEnd) at -= strlen(c);
        else if (operandEnd) return;
    }
    std::string head = expr.substr(0, at), tail = expr.substr(at);
    if (endsWith(head, "(−")) expr = head.substr(0, head.size() - 4) + tail;
    else if (head == MINUS) expr = tail;
    else expr = head + "(−" + tail;
}

void Calc::backspace()
{
    if (done) return clear();
    bool hit = false;
    for (const std::string& p : pieces()) {
        if (endsWith(expr, p)) { expr.resize(expr.size() - p.size()); hit = true; break; }
    }
    if (!hit) expr = dropLast(expr);
    if (m_carry && expr.size() < m_carryText.size()) m_carry = false;
}

void Calc::clear()
{
    expr.clear();
    done = false;
    result.clear();
    error.clear();
    m_lastOp.clear();
    m_lastProg = 0;
    m_carry = false;
}

/** The value M+ adds: the answer, else the expression if it evaluates. */
bool Calc::currentValue(double& v) const
{
    if (prog()) return false;
    if (done) { v = m_resVal; return true; }
    Result r = evaluate(evalText(), cfg());
    if (r.err != Err::NONE) return false;
    v = r.v;
    return true;
}

void Calc::equals()
{
    if (done) {
        if (m_lastOp.empty()) return;
        continueFromResult();
        expr += m_lastOp;
    }
    if (rtrim(expr).empty()) return;
    Result r = evaluate(evalText(), cfg());
    if (r.err != Err::NONE) { error = errorText(r.err); return; }
    int depth = depthOf(expr);
    if (depth > 0) expr += std::string(depth, ')');
    m_lastOp = findLastOp();
    HistoryEntry h;
    if (prog()) {
        m_resInt = r.i;
        ansInt = r.i;
        result = fmtInt(r.i, base);
        h.value = std::to_string(r.i);
    } else {
        m_resVal = r.v;
        ans = r.v;
        result = group(formatReal(r.v), false, 10);
        h.value = realLiteral(r.v);
    }
    done = true;
    h.expr = expr;
    h.result = result;
    h.mode = mode;
    h.base = base;
    history.insert(history.begin(), h);
    if (history.size() > HISTORY_MAX) history.resize(HISTORY_MAX);
}

/** The last top-level operator and its right operand: what '=' again repeats. */
std::string Calc::findLastOp() const
{
    std::vector<Tok> toks;
    s_err = Err::NONE;
    toks = lex(expr, prog(), base);
    if (s_err != Err::NONE) return "";
    int depth = 0;
    long at = -1;
    for (size_t i = 0; i < toks.size(); i++) {
        const Tok& t = toks[i];
        if (t.k == TK::LP || t.k == TK::FUNC) depth++;
        else if (t.k == TK::RP) depth--;
        else if (depth == 0 && t.k == TK::OP && i > 0) {
            TK p = toks[i - 1].k;
            if (p == TK::NUM || p == TK::CONST || p == TK::RP || p == TK::POST) at = (long)i;
        }
    }
    return at < 0 ? "" : expr.substr(toks[at - 1].end);
}

std::string Calc::mapLiterals(int toBase, bool maskTo, int toWord) const
{
    if (!prog()) return expr;
    std::vector<Tok> toks;
    s_err = Err::NONE;
    toks = lex(expr, true, base);
    if (s_err != Err::NONE) return "";
    std::string out;
    size_t p = 0;
    for (const Tok& t : toks) {
        if (t.k != TK::NUM) continue;
        uint64_t v = maskTo ? maskInt(t.i, toWord) : t.i;
        out += expr.substr(p, t.pos - p) + formatInt(v, toBase, 64, false);
        p = t.end;
    }
    return out + expr.substr(p);
}

}  // namespace calc
