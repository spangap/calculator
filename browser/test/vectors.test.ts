/* The browser engine against test/vectors.txt (format described there).
 *
 *   node --experimental-strip-types browser/test/vectors.test.ts
 */
import { readFileSync } from 'node:fs'
import { Calc, evaluate, formatInt, formatReal, type Base, type Word } from '../src/lib/calc.ts'

const BASES: Record<string, Base> = { hex: 16, dec: 10, oct: 8, bin: 2 }

function setup(cfg: string): Calc {
  const c = new Calc()
  const w = cfg.split(/\s+/)
  if (w[0] === 'prog') {
    c.setMode('prog')
    c.setBase(BASES[w[1]])
    c.setWord(Number(w[2]) as Word)
    c.setSigned(w[3] === 'signed')
  } else {
    c.setMode('sci')
    c.setAngle(w[0] as 'deg' | 'rad' | 'grad')
  }
  return c
}

const file = new URL('../../test/vectors.txt', import.meta.url)
let pass = 0, fail = 0
readFileSync(file, 'utf8').split('\n').forEach((line, n) => {
  if (!line.trim() || line.startsWith('#')) return
  const [head, ...rest] = line.split('|').map(s => s.trim())
  const [kind, ...cfgw] = head.split(/\s+/)
  const c = setup(cfgw.join(' '))
  let got: string, want: string
  if (kind === 'eval') {
    const [expr, ans] = rest
    const r = evaluate(expr, c.cfg())
    got = !r.ok ? `!${r.err}` : c.prog ? formatInt(r.i, 10, c.word, c.signed) : formatReal(r.v)
    want = ans
  } else {
    const [keys, shown, ans] = rest
    for (const k of keys.split(/\s+/)) c.press(k)
    const out = c.done ? c.resultText() : c.error ? `!${c.error}` : c.preview() ? `~${c.preview()}` : ''
    got = `${c.exprText()} | ${out}`
    want = `${shown} | ${ans}`
  }
  if (got === want) pass++
  else { fail++; console.log(`FAIL line ${n + 1}: ${line}\n     got: ${got}`) }
})
console.log(`${pass} passed, ${fail} failed`)
process.exit(fail ? 1 : 0)
