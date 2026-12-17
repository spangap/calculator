/**
 * calc.ts — the calculator engine: an expression evaluator and the keypad state
 * machine on top of it. The same engine exists in C++ for the device screen
 * (esp-idf/src/calc_engine.cpp); test/vectors.txt pins both to the same answers.
 *
 * Basic and Scientific evaluate in doubles, Programmer in two's-complement
 * integers of the chosen word size. An expression is the text on the display:
 * keys append display forms ("sin(", " AND ", "−") and the lexer reads them back,
 * so what is shown is exactly what is evaluated.
 */

export type Mode = 'basic' | 'sci' | 'prog'
export type Angle = 'deg' | 'rad' | 'grad'
export type Base = 2 | 8 | 10 | 16
export type Word = 8 | 16 | 32 | 64
export type ErrCode = 'syntax' | 'div0' | 'domain' | 'overflow'

export const ERROR_TEXT: Record<ErrCode, string> = {
  syntax: 'Syntax error',
  div0: "Can't divide by 0",
  domain: 'Invalid input',
  overflow: 'Overflow',
}

export interface EvalCfg {
  prog: boolean
  angle: Angle
  base: Base
  word: Word
  signed: boolean
  ans: number
  ansInt: bigint
}

export type EvalResult = { ok: true; v: number; i: bigint } | { ok: false; err: ErrCode }

class CalcError extends Error {
  code: ErrCode
  constructor(code: ErrCode) { super(code); this.code = code }
}
function fail(code: ErrCode): never { throw new CalcError(code) }

/* ---- the lexer ---- */

type TokKind = 'num' | 'const' | 'func' | 'op' | 'post' | 'pre' | 'lp' | 'rp'
/* pos..end is the token's source text; s is its canonical name. */
interface Tok { k: TokKind; s: string; pos: number; end: number; v?: number; i?: bigint }

/* Display form → canonical name. Longest forms first where one is a prefix of
 * another ("sinh⁻¹(" before "sinh(" before "sin("). */
const REAL_FUNCS: [string, string][] = [
  ['sinh⁻¹(', 'asinh'], ['cosh⁻¹(', 'acosh'], ['tanh⁻¹(', 'atanh'],
  ['sin⁻¹(', 'asin'], ['cos⁻¹(', 'acos'], ['tan⁻¹(', 'atan'],
  ['asinh(', 'asinh'], ['acosh(', 'acosh'], ['atanh(', 'atanh'],
  ['asin(', 'asin'], ['acos(', 'acos'], ['atan(', 'atan'],
  ['sinh(', 'sinh'], ['cosh(', 'cosh'], ['tanh(', 'tanh'],
  ['sin(', 'sin'], ['cos(', 'cos'], ['tan(', 'tan'],
  ['log₂(', 'log2'], ['log2(', 'log2'], ['log(', 'log'], ['ln(', 'ln'],
  ['abs(', 'abs'], ['³√(', 'cbrt'], ['cbrt(', 'cbrt'], ['√(', 'sqrt'], ['sqrt(', 'sqrt'],
]
const REAL_WORDS: [string, TokKind, string][] = [
  ['yroot', 'op', 'yroot'], ['mod', 'op', 'mod'], ['Ans', 'const', 'Ans'],
  ['pi', 'const', 'π'], ['π', 'const', 'π'], ['e', 'const', 'e'],
  ['⁻¹', 'post', '⁻¹'], ['²', 'post', '²'], ['³', 'post', '³'], ['!', 'post', '!'], ['%', 'post', '%'],
  ['+', 'op', '+'], ['−', 'op', '−'], ['-', 'op', '−'], ['×', 'op', '×'], ['*', 'op', '×'],
  ['÷', 'op', '÷'], ['/', 'op', '÷'], ['^', 'op', '^'],
]
/* Words are matched case-insensitively and before a literal, so the A and D of
 * AND are never read as hex digits. */
const PROG_WORDS: [string, TokKind, string][] = [
  ['NAND', 'op', 'NAND'], ['AND', 'op', 'AND'], ['XOR', 'op', 'XOR'], ['NOR', 'op', 'NOR'],
  ['OR', 'op', 'OR'], ['NOT', 'pre', 'NOT'], ['MOD', 'op', 'mod'], ['ROL', 'op', 'RoL'],
  ['ROR', 'op', 'RoR'], ['ANS', 'const', 'Ans'], ['<<', 'op', '<<'], ['>>', 'op', '>>'],
  ['+', 'op', '+'], ['−', 'op', '−'], ['-', 'op', '−'], ['×', 'op', '×'], ['*', 'op', '×'],
  ['÷', 'op', '÷'], ['/', 'op', '÷'],
]

const isDigit = (c: string) => c >= '0' && c <= '9'
const hexVal = (c: string) => {
  const u = c.toUpperCase()
  if (u >= '0' && u <= '9') return u.charCodeAt(0) - 48
  if (u >= 'A' && u <= 'F') return u.charCodeAt(0) - 55
  return -1
}

function lex(src: string, prog: boolean, base: Base): Tok[] {
  const out: Tok[] = []
  let p = 0
  outer: while (p < src.length) {
    const c = src[p]
    if (c === ' ') { p++; continue }
    if (c === '(') { out.push({ k: 'lp', s: '(', pos: p, end: p + 1 }); p++; continue }
    if (c === ')') { out.push({ k: 'rp', s: ')', pos: p, end: p + 1 }); p++; continue }
    if (prog) {
      const up = src.slice(p, p + 4).toUpperCase()
      for (const [w, k, s] of PROG_WORDS) {
        if (up.startsWith(w)) { out.push({ k, s, pos: p, end: p + w.length }); p += w.length; continue outer }
      }
      let i = p, v = 0n
      while (i < src.length && hexVal(src[i]) >= 0) {
        if (PROG_WORDS.some(([w]) => w.length > 1 && src.slice(i, i + w.length).toUpperCase() === w)) break
        const d = hexVal(src[i])
        if (d >= base) fail('syntax')
        v = v * BigInt(base) + BigInt(d)
        i++
      }
      if (i === p) fail('syntax')
      out.push({ k: 'num', s: src.slice(p, i), pos: p, end: i, i: v })
      p = i
      continue
    }
    for (const [form, name] of REAL_FUNCS) {
      if (src.startsWith(form, p)) { out.push({ k: 'func', s: name, pos: p, end: p + form.length }); p += form.length; continue outer }
    }
    if (isDigit(c) || c === '.') {
      let i = p
      while (i < src.length && isDigit(src[i])) i++
      if (src[i] === '.') { i++; while (i < src.length && isDigit(src[i])) i++ }
      if (i - p === 1 && c === '.') fail('syntax')
      if (src[i] === 'E') {
        i++
        if (src[i] === '+' || src[i] === '-' || src[i] === '−') i++
        const d0 = i
        while (i < src.length && isDigit(src[i])) i++
        if (i === d0) fail('syntax')
      }
      if (i < src.length && (isDigit(src[i]) || src[i] === '.')) fail('syntax')
      out.push({ k: 'num', s: src.slice(p, i), pos: p, end: i, v: parseFloat(src.slice(p, i).replace('−', '-')) })
      p = i
      continue
    }
    for (const [w, k, s] of REAL_WORDS) {
      if (src.startsWith(w, p)) { out.push({ k, s, pos: p, end: p + w.length }); p += w.length; continue outer }
    }
    fail('syntax')
  }
  return out
}

/* ---- real arithmetic ---- */

const LANCZOS = [0.99999999999980993, 676.5203681218851, -1259.1392167224028, 771.32342877765313,
  -176.61502916214059, 12.507343278686905, -0.13857109526572012, 9.9843695780195716e-6,
  1.5056327351493116e-7]

function gamma(z: number): number {
  if (z < 0.5) return Math.PI / (Math.sin(Math.PI * z) * gamma(1 - z))
  z -= 1
  let x = LANCZOS[0]
  for (let i = 1; i < 9; i++) x += LANCZOS[i] / (z + i)
  const t = z + 7.5
  return Math.sqrt(2 * Math.PI) * Math.pow(t, z + 0.5) * Math.exp(-t) * x
}

function factorial(n: number): number {
  if (Number.isInteger(n)) {
    if (n < 0) fail('domain')
    if (n > 170) fail('overflow')
    let r = 1
    for (let i = 2; i <= n; i++) r *= i
    return r
  }
  /* Γ of a half-integer from Γ(½) = √π by the recurrence, exactly to the
   * last digit, which the Lanczos sum is not */
  const z = n + 1
  if (Number.isInteger(z - 0.5) && Math.abs(z) < 200) {
    let g = Math.sqrt(Math.PI), a = 0.5
    while (a < z) { g *= a; a += 1 }
    while (a > z) { a -= 1; g /= a }
    return g
  }
  return gamma(z)
}

/* A sum that cancels to a few ulps of its operands is a zero the binary
 * fractions could not represent: 0.1+0.2−0.3. */
function addSnap(a: number, b: number): number {
  const r = a + b
  return r !== 0 && Math.abs(r) < Math.max(Math.abs(a), Math.abs(b)) * 1e-14 ? 0 : r
}

/* A sine or cosine within an ulp of zero, of an argument that is not itself
 * tiny, is a multiple of π the double could not hold exactly. */
const snapTrig = (r: number, x: number) => (Math.abs(x) > 0.1 && Math.abs(r) < 1e-15 * Math.max(1, Math.abs(x)) ? 0 : r)

/* Units in a full circle: 360 degrees, 400 gradians; 0 for radians. */
const CIRCLE: Record<Angle, number> = { deg: 360, grad: 400, rad: 0 }

function trig(name: string, x: number, circle: number): number {
  if (circle) {
    const half = circle / 2, quarter = circle / 4, eighth = circle / 8
    if (name === 'tan') {
      const r = ((x % half) + half) % half
      if (r === quarter) fail('domain')
      if (r === 0) return 0
      if (r === eighth) return 1
      if (r === quarter + eighth) return -1
      return Math.tan(r * Math.PI / half)
    }
    const r = ((x % circle) + circle) % circle
    if (r % quarter === 0) return (name === 'sin' ? [0, 1, 0, -1] : [1, 0, -1, 0])[r / quarter]
    if (r % eighth === 0) {
      const k = (r / eighth - 1) / 2   /* 45°, 135°, 225°, 315° */
      return (name === 'sin' ? [1, 1, -1, -1] : [1, -1, -1, 1])[k] * Math.SQRT1_2
    }
    return name === 'sin' ? Math.sin(r * Math.PI / half) : Math.cos(r * Math.PI / half)
  }
  if (name === 'tan') {
    if (snapTrig(Math.cos(x), x) === 0) fail('domain')
    return snapTrig(Math.tan(x), x)
  }
  return snapTrig(name === 'sin' ? Math.sin(x) : Math.cos(x), x)
}

function applyFunc(name: string, x: number, circle: number): number {
  const toAng = (r: number) => (circle ? r * (circle / 2) / Math.PI : r)
  switch (name) {
    case 'sin': case 'cos': case 'tan': return trig(name, x, circle)
    case 'asin': if (x < -1 || x > 1) fail('domain'); return toAng(Math.asin(x))
    case 'acos': if (x < -1 || x > 1) fail('domain'); return toAng(Math.acos(x))
    case 'atan': return toAng(Math.atan(x))
    case 'sinh': return Math.sinh(x)
    case 'cosh': return Math.cosh(x)
    case 'tanh': return Math.tanh(x)
    case 'asinh': return Math.asinh(x)
    case 'acosh': if (x < 1) fail('domain'); return Math.acosh(x)
    case 'atanh': if (x <= -1 || x >= 1) fail('domain'); return Math.atanh(x)
    case 'ln': if (x <= 0) fail('domain'); return Math.log(x)
    case 'log': if (x <= 0) fail('domain'); return Math.log10(x)
    case 'log2': if (x <= 0) fail('domain'); return Math.log2(x)
    case 'sqrt': if (x < 0) fail('domain'); return Math.sqrt(x)
    case 'cbrt': return Math.cbrt(x)
    case 'abs': return Math.abs(x)
  }
  return fail('syntax')
}

function power(a: number, b: number): number {
  if (a === 0 && b < 0) fail('div0')
  const r = Math.pow(a, b)
  if (Number.isNaN(r)) fail('domain')
  return r
}

function yroot(x: number, n: number): number {
  if (n === 0) fail('domain')
  if (n === 2) { if (x < 0) fail('domain'); return Math.sqrt(x) }
  if (n === 3) return Math.cbrt(x)
  if (x < 0) {
    if (!Number.isInteger(n) || n % 2 === 0) fail('domain')
    return -Math.pow(-x, 1 / n)
  }
  if (x === 0 && n < 0) fail('div0')
  return Math.pow(x, 1 / n)
}

/* ---- integer arithmetic (values held masked to the word, as unsigned) ---- */

const maskOf = (w: Word) => (1n << BigInt(w)) - 1n
export const maskInt = (v: bigint, w: Word) => v & maskOf(w)
export const toSigned = (v: bigint, w: Word) => (v >= 1n << BigInt(w - 1) ? v - (1n << BigInt(w)) : v)

/* ---- the parser ----
 *
 * Lowest to highest. Real: + −  |  × ÷ mod  |  implicit ×  |  unary − +  |  ^ yroot
 * (right-assoc)  |  postfix ! % ² ³ ⁻¹  |  primary. Implicit multiplication binds
 * tighter than ÷, so 1÷2π is 1÷(2π). Programmer: OR NOR | XOR | AND NAND |
 * << >> RoL RoR | + − | × ÷ mod | implicit × | unary − NOT | primary.
 * Unclosed parentheses close at the end.
 */

interface Val { v: number; i: bigint; pct: boolean }

class Parser {
  private p = 0
  private t: Tok[]
  private c: EvalCfg
  constructor(t: Tok[], c: EvalCfg) { this.t = t; this.c = c }

  run(): Val {
    if (this.t.length === 0) fail('syntax')
    const r = this.c.prog ? this.progOr() : this.add()
    if (this.p < this.t.length) fail('syntax')
    return r
  }

  private peek(): Tok | undefined { return this.t[this.p] }
  private isOp(...ops: string[]) { const k = this.peek(); return !!k && k.k === 'op' && ops.includes(k.s) }
  private startsOperand() {
    const k = this.peek()
    return !!k && (k.k === 'num' || k.k === 'const' || k.k === 'func' || k.k === 'lp' || k.k === 'pre')
  }

  /* real */
  private add(): Val {
    let l = this.mul()
    while (this.isOp('+', '−')) {
      const op = this.t[this.p++].s
      const r = this.mul()
      /* a ± b% is a ± (b% of a) */
      const rv = r.pct ? l.v * r.v : r.v
      l = { v: addSnap(l.v, op === '+' ? rv : -rv), i: 0n, pct: false }
    }
    return l
  }
  private mul(): Val {
    let l = this.implicit()
    while (this.isOp('×', '÷', 'mod')) {
      const op = this.t[this.p++].s
      const r = this.implicit()
      if (op === '×') l = { v: l.v * r.v, i: 0n, pct: false }
      else {
        if (r.v === 0) fail('div0')
        l = { v: op === '÷' ? l.v / r.v : l.v - r.v * Math.floor(l.v / r.v), i: 0n, pct: false }
      }
    }
    return l
  }
  private implicit(): Val {
    let l = this.unary()
    while (this.startsOperand()) l = { v: l.v * this.unary().v, i: 0n, pct: false }
    return l
  }
  private unary(): Val {
    if (this.isOp('−')) { this.p++; const r = this.unary(); return { v: -r.v, i: 0n, pct: r.pct } }
    if (this.isOp('+')) { this.p++; return this.unary() }
    return this.pow()
  }
  private pow(): Val {
    const b = this.postfix()
    if (this.isOp('^', 'yroot')) {
      const op = this.t[this.p++].s
      const e = this.unary()
      return { v: op === '^' ? power(b.v, e.v) : yroot(b.v, e.v), i: 0n, pct: false }
    }
    return b
  }
  private postfix(): Val {
    let x = this.primary()
    for (let k = this.peek(); k && k.k === 'post'; k = this.peek()) {
      this.p++
      switch (k.s) {
        case '!': x = { v: factorial(x.v), i: 0n, pct: false }; break
        case '%': x = { v: x.v / 100, i: 0n, pct: true }; break
        case '²': x = { v: x.v * x.v, i: 0n, pct: false }; break
        case '³': x = { v: x.v * x.v * x.v, i: 0n, pct: false }; break
        case '⁻¹': if (x.v === 0) fail('div0'); x = { v: 1 / x.v, i: 0n, pct: false }; break
      }
    }
    return x
  }
  private primary(): Val {
    const k = this.t[this.p++]
    if (!k) fail('syntax')
    if (k.k === 'num') return { v: k.v!, i: 0n, pct: false }
    if (k.k === 'const') {
      const v = k.s === 'π' ? Math.PI : k.s === 'e' ? Math.E : this.c.ans
      return { v, i: 0n, pct: false }
    }
    if (k.k === 'lp' || k.k === 'func') {
      const inner = this.add()
      if (this.peek()?.k === 'rp') this.p++
      else if (this.p < this.t.length) fail('syntax')
      if (k.k === 'lp') return { v: inner.v, i: 0n, pct: false }
      return { v: applyFunc(k.s, inner.v, CIRCLE[this.c.angle]), i: 0n, pct: false }
    }
    return fail('syntax')
  }

  /* programmer */
  private m(v: bigint) { return { v: 0, i: maskInt(v, this.c.word), pct: false } }
  private s(v: bigint) { return this.c.signed ? toSigned(v, this.c.word) : v }
  private binLevel(next: () => Val, ops: string[], apply: (op: string, a: bigint, b: bigint) => bigint): Val {
    let l = next()
    while (this.isOp(...ops)) {
      const op = this.t[this.p++].s
      const r = next()
      l = this.m(apply(op, l.i, r.i))
    }
    return l
  }
  private progOr = (): Val => this.binLevel(this.progXor, ['OR', 'NOR'], (op, a, b) => (op === 'OR' ? a | b : ~(a | b)))
  private progXor = (): Val => this.binLevel(this.progAnd, ['XOR'], (_, a, b) => a ^ b)
  private progAnd = (): Val => this.binLevel(this.progShift, ['AND', 'NAND'], (op, a, b) => (op === 'AND' ? a & b : ~(a & b)))
  private progShift = (): Val => this.binLevel(this.progAdd, ['<<', '>>', 'RoL', 'RoR'], (op, a, b) => {
    const w = BigInt(this.c.word)
    if (op === 'RoL' || op === 'RoR') {
      let n = b % w
      if (op === 'RoR') n = (w - n) % w
      return (a << n) | (a >> (w - n))
    }
    const n = b >= w ? w : b
    if (op === '<<') return a << n
    return this.c.signed ? toSigned(a, this.c.word) >> n : a >> n
  })
  private progAdd = (): Val => this.binLevel(this.progMul, ['+', '−'], (op, a, b) => (op === '+' ? a + b : a - b))
  private progMul = (): Val => this.binLevel(this.progImplicit, ['×', '÷', 'mod'], (op, a, b) => {
    if (op === '×') return a * b
    if (b === 0n) fail('div0')
    const x = this.s(a), y = this.s(b)
    return op === '÷' ? x / y : x % y
  })
  private progImplicit = (): Val => {
    let l = this.progUnary()
    while (this.startsOperand()) l = this.m(l.i * this.progUnary().i)
    return l
  }
  private progUnary = (): Val => {
    if (this.isOp('−')) { this.p++; return this.m(-this.progUnary().i) }
    if (this.isOp('+')) { this.p++; return this.progUnary() }
    const k = this.peek()
    if (k && k.k === 'pre') { this.p++; return this.m(~this.progUnary().i) }
    return this.progPrimary()
  }
  private progPrimary = (): Val => {
    const k = this.t[this.p++]
    if (!k) fail('syntax')
    if (k.k === 'num') return this.m(k.i!)
    if (k.k === 'const') return this.m(this.c.ansInt)
    if (k.k === 'lp') {
      const inner = this.progOr()
      if (this.peek()?.k === 'rp') this.p++
      else if (this.p < this.t.length) fail('syntax')
      return inner
    }
    return fail('syntax')
  }
}

export function evaluate(expr: string, cfg: EvalCfg): EvalResult {
  try {
    const r = new Parser(lex(expr, cfg.prog, cfg.base), cfg).run()
    if (cfg.prog) return { ok: true, v: 0, i: r.i }
    if (Number.isNaN(r.v)) return { ok: false, err: 'domain' }
    if (!Number.isFinite(r.v)) return { ok: false, err: 'overflow' }
    return { ok: true, v: r.v === 0 ? 0 : r.v, i: 0n }
  } catch (e) {
    if (e instanceof CalcError) return { ok: false, err: e.code }
    throw e
  }
}

/* ---- formatting ---- */

/* Digits and decimal exponent of |v|: `sig` significant digits, or the fewest
 * that read back as the same double when sig is 0. */
function digitsOf(v: number, sig: number): { d: string; x: number } {
  const s = sig ? Math.abs(v).toExponential(sig - 1) : Math.abs(v).toExponential()
  const [m, e] = s.split('e')
  return { d: m.replace('.', '').replace(/0+$/, '') || '0', x: parseInt(e, 10) }
}

function layoutDigits(neg: boolean, d: string, x: number): string {
  let s: string
  if (x >= -7 && x < 15) {
    if (x >= 0) {
      const int = d.slice(0, x + 1).padEnd(x + 1, '0')
      const frac = d.slice(x + 1)
      s = frac ? `${int}.${frac}` : int
    } else {
      s = `0.${'0'.repeat(-x - 1)}${d}`
    }
  } else {
    s = d[0] + (d.length > 1 ? `.${d.slice(1)}` : '') + 'E' + (x < 0 ? '−' : '') + Math.abs(x)
  }
  return (neg ? '−' : '') + s
}

/** A result as shown: 15 significant digits, positional from 1E−7 up to 1E15. */
export function formatReal(v: number): string {
  if (v === 0) return '0'
  const { d, x } = digitsOf(v, 15)
  return layoutDigits(v < 0, d, x)
}

/** A value as an expression literal: every digit the double needs to read back. */
export function realLiteral(v: number): string {
  if (v === 0) return '0'
  const { d, x } = digitsOf(v, 0)
  return layoutDigits(v < 0, d, x)
}

export function formatInt(v: bigint, base: Base, word: Word, signed: boolean): string {
  if (base === 10 && signed) {
    const s = toSigned(v, word)
    return s < 0n ? `−${(-s).toString()}` : s.toString()
  }
  return v.toString(base).toUpperCase()
}

/* Thousands separators in decimal literals; programmer literals in groups of
 * four (hex, binary) or three (octal, decimal). A literal is a digit run not
 * touching a letter, so the exponent of 1.5E20 and the A of AND stay alone. */
export function group(s: string, prog: boolean, base: Base): string {
  const isLit = prog
    ? (c: string) => hexVal(c) >= 0
    : (c: string) => isDigit(c)
  const isWordChar = (c: string | undefined) => !!c && /[A-Za-z0-9.]/.test(c)
  let out = ''
  let i = 0
  while (i < s.length) {
    if (!isLit(s[i]) || isWordChar(s[i - 1])) { out += s[i++]; continue }
    let j = i
    while (j < s.length && isLit(s[j])) j++
    if (isWordChar(s[j]) && s[j] !== '.') { out += s.slice(i, j); i = j; continue }
    const run = s.slice(i, j)
    const n = !prog || base === 10 || base === 8 ? 3 : 4
    const sep = prog && base !== 10 ? ' ' : ','
    let g = ''
    for (let k = 0; k < run.length; k++) {
      if (k > 0 && (run.length - k) % n === 0) g += sep
      g += run[k]
    }
    out += g
    i = j
    /* the fraction after a decimal point stays ungrouped */
    if (!prog && s[i] === '.') {
      out += s[i++]
      while (i < s.length && isDigit(s[i])) out += s[i++]
    }
  }
  return out
}

/* ---- the keypad state machine ---- */

export interface HistoryEntry { expr: string; result: string; value: string; mode: Mode; base: Base }

const REAL_BINOPS = ['yroot', 'mod', '+', '−', '×', '÷', '^']
const PROG_BINOPS = ['NAND', 'XOR', 'NOR', 'AND', 'OR', 'RoL', 'RoR', 'mod', '<<', '>>', '+', '−', '×', '÷']
const WORD_OPS = new Set(['yroot', 'mod', 'NAND', 'XOR', 'NOR', 'AND', 'OR', 'RoL', 'RoR', '<<', '>>'])

/* What a key appends, for the operand-starting keys. */
const INSERT: Record<string, string> = {
  sin: 'sin(', cos: 'cos(', tan: 'tan(', asin: 'sin⁻¹(', acos: 'cos⁻¹(', atan: 'tan⁻¹(',
  sinh: 'sinh(', cosh: 'cosh(', tanh: 'tanh(', asinh: 'sinh⁻¹(', acosh: 'cosh⁻¹(', atanh: 'tanh⁻¹(',
  ln: 'ln(', log: 'log(', log2: 'log₂(', exp: 'e^(', pow10: '10^(', sqrt: '√(', cbrt: '³√(',
  abs: 'abs(', pi: 'π', e: 'e', Ans: 'Ans', '(': '(', NOT: 'NOT ',
}
const POSTFIX: Record<string, string> = { '!': '!', '%': '%', sq: '²', cube: '³', recip: '⁻¹' }
const TRIG = ['sin', 'cos', 'tan', 'asin', 'acos', 'atan']
/* The scientific keys' 2nd functions. */
const SECOND: Record<string, string> = {
  sin: 'asin', cos: 'acos', tan: 'atan', pi: 'e', ln: 'exp', log: 'pow10', sqrt: 'cbrt', '^': 'yroot',
  sq: 'cube', recip: 'abs', '!': 'log2', EE: 'mod', 'M+': 'M−',
}
/* Key faces, where the id is not its own label. */
export const LABEL: Record<string, string> = {
  asin: 'sin⁻¹', acos: 'cos⁻¹', atan: 'tan⁻¹', sinh: 'sinh', cosh: 'cosh', tanh: 'tanh',
  asinh: 'sinh⁻¹', acosh: 'cosh⁻¹', atanh: 'tanh⁻¹', pi: 'π', exp: 'eˣ', pow10: '10ˣ', ln: 'ln',
  log: 'log', log2: 'log₂', sqrt: '√x', cbrt: '³√x', '^': 'xʸ', yroot: 'ʸ√x', sq: 'x²', cube: 'x³',
  recip: '1/x', abs: '|x|', '!': 'x!', EE: 'EE', mod: 'mod',
}
/* Every multi-character piece a key appends, for ⌫ to take back whole. */
const PIECES = [...Object.values(INSERT), ...WORD_OPS].map(s => (WORD_OPS.has(s) ? ` ${s} ` : s))
  .concat(['⁻¹', 'NOT']).sort((a, b) => b.length - a.length)

const HISTORY_MAX = 50
const LITERAL_MAX = 20
const EXPR_MAX = 200

type Kind = 'empty' | 'operand' | 'binop' | 'open' | 'neg' | 'exp'

export class Calc {
  mode: Mode = 'basic'
  angle: Angle = 'deg'
  base: Base = 10
  word: Word = 64
  signed = true

  /** The expression being typed, or the one just evaluated when `done`. */
  expr = ''
  /** '=' was pressed and `result` holds its answer. */
  done = false
  result = ''
  /** The error of the last '=', shown in place of a result until the next key. */
  error = ''
  /** 2nd and hyp: one-shot shifts of the scientific keys. */
  inv = false
  hyp = false
  memory = 0
  ans = 0
  ansInt = 0n
  history: HistoryEntry[] = []

  private resVal = 0
  private resInt = 0n
  private lastOp = ''
  private lastProg = 0n
  /* An answer continued into a new expression is shown as its 15 digits and
   * evaluated as the full double, so 1÷3 = × 3 = is 1. */
  private carry: { text: string; v: number } | null = null

  get prog() { return this.mode === 'prog' }

  cfg(): EvalCfg {
    return { prog: this.prog, angle: this.angle, base: this.base, word: this.word, signed: this.signed,
             ans: this.ans, ansInt: this.ansInt }
  }

  /* -- reading the display -- */

  exprText(): string { return group(this.expr, this.prog, this.base) }

  /** The answer the expression has so far, shown dim under it while typing. */
  preview(): string {
    if (this.done || !this.expr || this.kind() !== 'operand') return ''
    if (this.isLoneLiteral()) return ''
    const r = evaluate(this.evalText(), this.cfg())
    if (!r.ok) return ''
    return this.prog ? this.fmtInt(r.i, this.base) : group(formatReal(r.v), false, 10)
  }

  resultText(): string { return this.result }

  /** The integer the base rows show: the answer, else the expression so far. */
  progValue(): bigint {
    if (this.done) return this.resInt
    if (!this.expr) return 0n
    if (this.kind() === 'operand') {
      const r = evaluate(this.expr, this.cfg())
      if (r.ok) this.lastProg = r.i
    }
    return this.lastProg
  }

  fmtInt(v: bigint, base: Base): string { return group(formatInt(v, base, this.word, this.signed), true, base) }

  keyEnabled(id: string): boolean {
    if (!this.prog) return true
    const d = id.length === 1 ? hexVal(id) : -1
    if (d >= 0) return d < this.base
    return id !== '.'
  }

  /* -- settings -- */

  setMode(m: Mode) {
    if (m === this.mode) return
    const wasProg = this.prog
    this.mode = m
    this.inv = this.hyp = false
    if (wasProg !== this.prog) {
      if (this.prog) this.ansInt = Number.isFinite(this.ans) && Math.abs(this.ans) < 2 ** 63
        ? maskInt(BigInt(Math.trunc(this.ans)), this.word) : 0n
      else this.ans = Number(this.signed ? toSigned(this.ansInt, this.word) : this.ansInt)
      this.clear()
    }
  }

  setAngle(a: Angle) { this.angle = a }

  setBase(b: Base) {
    if (b === this.base) return
    this.expr = this.mapLiterals(v => v, b)
    this.base = b
    if (this.done) this.result = this.fmtInt(this.resInt, b)
  }

  setWord(w: Word) {
    this.word = w
    this.expr = this.mapLiterals(v => maskInt(v, w), this.base)
    this.ansInt = maskInt(this.ansInt, w)
    this.resInt = maskInt(this.resInt, w)
    this.lastProg = maskInt(this.lastProg, w)
    if (this.done) this.result = this.fmtInt(this.resInt, this.base)
  }

  setSigned(s: boolean) {
    this.signed = s
    if (this.done) this.result = this.fmtInt(this.resInt, this.base)
  }

  /* -- keys -- */

  /** What a key is now: its 2nd function while 2nd is latched. */
  keyNow(id: string): string { return this.inv && !this.prog ? (SECOND[id] ?? id) : id }

  /** The label a key shows now, following 2nd and hyp. */
  keyLabel(id: string): string {
    const now = this.keyNow(id)
    if (this.hyp && TRIG.includes(now)) return LABEL[`${now}h`]
    return LABEL[now] ?? now
  }

  press(key: string) {
    this.error = ''
    const id = this.keyNow(key)
    if (id === '2nd') { this.inv = !this.inv; return }
    if (id === 'hyp') { this.hyp = !this.hyp; return }
    this.inv = false

    if (/^[0-9A-F]$/.test(id)) return this.digit(id)
    if (id in POSTFIX) return this.postfix(POSTFIX[id])
    if (TRIG.includes(id)) {
      const name = this.hyp ? `${id}h` : id
      this.hyp = false
      return this.operand(INSERT[name])
    }
    if (id in INSERT) return this.operand(INSERT[id])
    if (REAL_BINOPS.includes(id) || PROG_BINOPS.includes(id)) return this.binary(id)
    switch (id) {
      case '.': return this.point()
      case 'EE': return this.exponent()
      case ')': return this.close()
      case '±': return this.negate()
      case '=': return this.equals()
      case 'AC': return this.clear()
      case '⌫': return this.backspace()
      case 'MC': this.memory = 0; return
      case 'MR': return this.operand(formatReal(this.memory))
      case 'M+': case 'M−': {
        const v = this.currentValue()
        if (v !== null) this.memory = addSnap(this.memory, id === 'M+' ? v : -v)
        return
      }
    }
  }

  /** A typed key, as the key id it stands for (null: not ours). */
  keyFor(key: string): string | null {
    const common: Record<string, string> = {
      Enter: '=', '=': '=', Backspace: '⌫', Delete: 'AC', Escape: 'AC', '+': '+', '-': '−', '−': '−',
      '*': '×', '×': '×', '/': '÷', '÷': '÷', '(': '(', ')': ')',
    }
    if (key in common) return common[key]
    if (key.length === 1 && isDigit(key)) return key
    if (this.prog) {
      if (key.length === 1 && hexVal(key) >= 0) return key.toUpperCase()
      const p: Record<string, string> = { '&': 'AND', '|': 'OR', '^': 'XOR', '~': 'NOT', '<': '<<', '>': '>>', '%': 'mod' }
      return p[key] ?? null
    }
    const r: Record<string, string> = {
      '.': '.', ',': '.', '%': '%', '^': '^', '!': '!', x: '×', p: 'pi', e: 'e', E: 'EE',
      s: 'sin', c: 'cos', t: 'tan', l: 'ln', g: 'log', r: 'sqrt', a: 'Ans',
    }
    return r[key] ?? null
  }

  recall(i: number) {
    const h = this.history[i]
    if (!h) return
    if ((h.mode === 'prog') !== this.prog) this.setMode(h.mode)
    if (this.prog) {
      this.resInt = maskInt(BigInt(h.value), this.word)
      this.result = this.fmtInt(this.resInt, this.base)
    } else {
      this.resVal = parseFloat(h.value)
      this.result = group(formatReal(this.resVal), false, 10)
    }
    this.expr = h.expr
    this.done = true
    this.error = ''
    this.lastOp = ''
  }

  clearHistory() { this.history = [] }

  /** Put an integer up as the answer: the browser's bit grid, which the device
   *  screen has no room for, flips bits of the value shown. */
  setInt(v: bigint) {
    if (!this.prog) return
    this.resInt = maskInt(v, this.word)
    this.expr = formatInt(this.resInt, this.base, this.word, this.signed)
    this.result = this.fmtInt(this.resInt, this.base)
    this.done = true
    this.error = ''
    this.lastOp = ''
  }

  /* -- internals -- */

  private trimmed() { return this.expr.trimEnd() }

  private endsWithBinop(s: string): string {
    for (const op of this.prog ? PROG_BINOPS : REAL_BINOPS) {
      if (!s.endsWith(op)) continue
      if (op === '−') return this.kindOf(s.slice(0, -1)) === 'operand' ? op : ''
      return op
    }
    return ''
  }

  private kindOf(raw: string): Kind {
    const s = raw.trimEnd()
    if (!s) return 'empty'
    const last = s[s.length - 1]
    if (last === '(' || (this.prog && s.toUpperCase().endsWith('NOT'))) return 'open'
    if (!this.prog) {
      if (last === 'E') return 'exp'
      if ((last === '−' || last === '+') && s[s.length - 2] === 'E' && isDigit(s[s.length - 3] ?? '')) return 'exp'
    }
    if (last === '−') {
      const before = this.kindOf(s.slice(0, -1))
      return before === 'operand' ? 'binop' : 'neg'
    }
    if (this.endsWithBinop(s)) return 'binop'
    return 'operand'
  }
  private kind(): Kind { return this.kindOf(this.expr) }

  /** The literal at the end of the expression ('' when it ends otherwise). */
  private tailLiteral(): string {
    if (this.kind() !== 'operand' && this.kind() !== 'exp') return ''
    const s = this.expr
    let i = s.length
    const ok = this.prog ? (c: string) => hexVal(c) >= 0 : (c: string) => isDigit(c) || c === '.'
    while (i > 0 && ok(s[i - 1])) i--
    if (!this.prog) {
      /* through an exponent back to its mantissa */
      let j = i
      if (j > 0 && (s[j - 1] === '−' || s[j - 1] === '+') && s[j - 2] === 'E') j--
      if (j > 0 && s[j - 1] === 'E') {
        j--
        while (j > 0 && (isDigit(s[j - 1]) || s[j - 1] === '.')) j--
        return s.slice(j)
      }
    }
    return s.slice(i)
  }

  /* A bare number previews nothing; one with an exponent previews its value. */
  private isLoneLiteral(): boolean {
    const s = this.expr.replace(/^\(?−/, '')
    return s.length > 0 && !s.includes('E') && this.tailLiteral() === s
  }

  private startFresh() {
    if (this.done) { this.expr = ''; this.done = false; this.result = ''; this.carry = null }
  }

  private continueFromResult() {
    if (!this.done) return
    if (this.prog) {
      this.expr = formatInt(this.resInt, this.base, this.word, this.signed)
    } else {
      this.expr = formatReal(this.resVal)
      this.carry = { text: this.expr, v: this.resVal }
    }
    this.done = false
    this.result = ''
  }

  private append(s: string) {
    if (this.expr.length + s.length <= EXPR_MAX) this.expr += s
  }

  private digit(d: string) {
    if (this.prog && hexVal(d) >= this.base) return
    if (!this.prog && hexVal(d) > 9) return
    this.startFresh()
    const lit = this.tailLiteral()
    if (this.prog) {
      let v = 0n
      for (const c of lit + d) v = v * BigInt(this.base) + BigInt(hexVal(c))
      if (v > maskOf(this.word)) return
    } else if (lit.replace(/[.E−+]/g, '').length >= LITERAL_MAX) return
    if (lit === '0') { this.expr = this.expr.slice(0, -1) + d; return }
    /* after a bracket, a constant or a postfix the × is written out */
    if (!lit && this.kind() === 'operand') this.append('×')
    this.append(d)
  }

  private point() {
    if (this.prog) return
    this.startFresh()
    const k = this.kind()
    if (k === 'exp') return
    const lit = this.tailLiteral()
    if (lit.includes('.') || lit.includes('E')) return
    this.append(lit ? '.' : '0.')
  }

  private exponent() {
    if (this.prog) return
    this.continueFromResult()
    const lit = this.tailLiteral()
    if (!lit || lit.includes('E') || this.kind() !== 'operand') return
    this.append('E')
  }

  private operand(text: string) {
    this.startFresh()
    if ((isDigit(text[0]) || text[0] === '−') && this.kind() === 'operand') this.append('×')
    this.append(text)
  }

  private binary(op: string) {
    if (this.prog ? !PROG_BINOPS.includes(op) : !REAL_BINOPS.includes(op)) return
    this.continueFromResult()
    const form = WORD_OPS.has(op) ? ` ${op} ` : op
    let k = this.kind()
    if (k === 'empty') { this.expr = op === '−' ? '−' : '0' + form; return }
    if (k === 'exp') {
      if ((op === '−' || op === '+') && this.trimmed().endsWith('E')) this.append(op)
      return
    }
    if (k === 'open') { if (op === '−') this.append('−'); return }
    if (k === 'neg') {
      if (op === '−') return
      this.expr = this.trimmed().slice(0, -1)
      k = this.kind()
      if (k !== 'binop') return
    }
    if (k === 'binop') {
      const s = this.trimmed()
      const last = this.endsWithBinop(s)
      if (op === '−' && last !== '+' && last !== '−') { this.append('−'); return }
      this.expr = s.slice(0, -last.length).trimEnd() + form
      return
    }
    this.append(form)
  }

  private postfix(p: string) {
    if (this.prog) return
    this.continueFromResult()
    if (this.kind() !== 'operand') return
    this.append(p)
  }

  private close() {
    if (this.done || this.kind() !== 'operand') return
    let depth = 0
    for (const c of this.expr) depth += c === '(' ? 1 : c === ')' ? -1 : 0
    if (depth > 0) this.append(')')
  }

  private negate() {
    if (this.done) {
      if (this.prog) {
        this.resInt = maskInt(-this.resInt, this.word)
        this.result = this.fmtInt(this.resInt, this.base)
      } else {
        this.resVal = -this.resVal
        this.result = group(formatReal(this.resVal), false, 10)
      }
      return
    }
    const lit = this.kind() === 'operand' ? this.tailLiteral() : ''
    let at = this.expr.length - lit.length
    if (!lit) {
      /* a constant or Ans at the end is the operand too */
      const m = this.expr.match(/(π|e|Ans)$/)
      if (m && this.kind() === 'operand') at -= m[1].length
      else if (this.kind() === 'operand') return
    }
    const head = this.expr.slice(0, at), tail = this.expr.slice(at)
    if (head.endsWith('(−')) this.expr = head.slice(0, -2) + tail
    else if (head === '−') this.expr = tail
    else this.expr = head + '(−' + tail
  }

  private backspace() {
    if (this.done) return this.clear()
    const piece = PIECES.find(p => this.expr.endsWith(p))
    this.expr = this.expr.slice(0, -(piece?.length ?? 1))
    if (this.carry && this.expr.length < this.carry.text.length) this.carry = null
  }

  private clear() {
    this.expr = ''
    this.done = false
    this.result = ''
    this.error = ''
    this.lastOp = ''
    this.lastProg = 0n
    this.carry = null
  }

  /** The value M+ adds: the answer, else the expression if it evaluates. */
  private currentValue(): number | null {
    if (this.prog) return null
    if (this.done) return this.resVal
    const r = evaluate(this.evalText(), this.cfg())
    return r.ok ? r.v : null
  }

  private equals() {
    if (this.done) {
      if (!this.lastOp) return
      this.continueFromResult()
      this.expr += this.lastOp
    }
    if (!this.expr.trim()) return
    const r = evaluate(this.evalText(), this.cfg())
    if (!r.ok) { this.error = ERROR_TEXT[r.err]; return }
    let depth = 0
    for (const c of this.expr) depth += c === '(' ? 1 : c === ')' ? -1 : 0
    if (depth > 0) this.expr += ')'.repeat(depth)
    this.lastOp = this.findLastOp()
    if (this.prog) {
      this.resInt = r.i
      this.ansInt = r.i
      this.result = this.fmtInt(r.i, this.base)
    } else {
      this.resVal = r.v
      this.ans = r.v
      this.result = group(formatReal(r.v), false, 10)
    }
    this.done = true
    this.history.unshift({
      expr: this.expr, result: this.result, mode: this.mode, base: this.base,
      value: this.prog ? r.i.toString() : realLiteral(r.v),
    })
    if (this.history.length > HISTORY_MAX) this.history.length = HISTORY_MAX
  }

  /** The last top-level operator and its right operand: what '=' again repeats. */
  private findLastOp(): string {
    let toks: Tok[]
    try { toks = lex(this.expr, this.prog, this.base) } catch { return '' }
    let depth = 0, at = -1
    for (let i = 0; i < toks.length; i++) {
      const t = toks[i]
      if (t.k === 'lp' || t.k === 'func') depth++
      else if (t.k === 'rp') depth--
      else if (depth === 0 && t.k === 'op' && i > 0 && ['num', 'const', 'rp', 'post'].includes(toks[i - 1].k)) at = i
    }
    return at < 0 ? '' : this.expr.slice(toks[at - 1].end)
  }

  /** The expression as evaluated: a carried answer at its head at full precision. */
  private evalText(): string {
    const c = this.carry
    if (!c || !this.expr.startsWith(c.text)) return this.expr
    const next = this.expr[c.text.length]
    if (next !== undefined && (isDigit(next) || next === '.' || next === 'E')) return this.expr
    return realLiteral(c.v) + this.expr.slice(c.text.length)
  }

  private mapLiterals(f: (v: bigint) => bigint, toBase: Base): string {
    if (!this.prog) return this.expr
    let toks: Tok[]
    try { toks = lex(this.expr, true, this.base) } catch { return '' }
    let out = '', p = 0
    for (const t of toks) {
      if (t.k !== 'num') continue
      out += this.expr.slice(p, t.pos) + f(t.i!).toString(toBase).toUpperCase()
      p = t.pos + t.s.length
    }
    return out + this.expr.slice(p)
  }
}
