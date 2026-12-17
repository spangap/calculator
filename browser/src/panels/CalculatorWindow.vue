<template>
  <FloatingWindow
    id="calculator"
    :title="title"
    :visible="visible"
    :focus-token="focusToken"
    :default-geom="defaultGeom"
    :min-size="{ w: 16, h: 30 }"
    flush
    @update:visible="v => emit('update:visible', v)"
  >
    <template #default>
      <div class="calc" :class="[`m-${c.mode}`, { wide, histOpen: showSide }]">
        <!-- the mode switch, the mode's settings, the history toggle -->
        <div class="bar">
          <div class="seg">
            <button v-for="m in MODES" :key="m.id" :class="{ on: c.mode === m.id }" @click="setMode(m.id)">
              {{ m.label }}
            </button>
          </div>
          <span class="sp" />
          <template v-if="c.mode === 'sci'">
            <div class="seg small">
              <button :class="{ on: c.angle === 'deg' }" @click="setAngle('deg')">DEG</button>
              <button :class="{ on: c.angle === 'rad' }" @click="setAngle('rad')">RAD</button>
              <button :class="{ on: c.angle === 'grad' }" @click="setAngle('grad')">GRAD</button>
            </div>
          </template>
          <template v-else-if="c.mode === 'prog'">
            <div class="seg small">
              <button v-for="w in WORDS" :key="w" :class="{ on: c.word === w }" :title="`${w}-bit word`"
                      @click="setWord(w)">{{ w }}</button>
            </div>
            <div class="seg small">
              <button :class="{ on: c.signed }" title="decimal reads the word as two's complement"
                      @click="setSigned(true)">signed</button>
              <button :class="{ on: !c.signed }" @click="setSigned(false)">unsigned</button>
            </div>
          </template>
          <button class="icon" :class="{ on: histVisible }" title="History" @click="histVisible = !histVisible">
            <svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="2"
                 stroke-linecap="round" stroke-linejoin="round">
              <path d="M3 12a9 9 0 1 0 3-6.7L3 8" /><path d="M3 3v5h5" /><path d="M12 7v5l3 3" />
            </svg>
          </button>
        </div>

        <div class="main">
          <div class="work">
            <!-- the display -->
            <div ref="dispRef" class="disp" :class="{ done: c.done }" title="Click the answer to copy it">
              <span v-if="c.memory !== 0 && c.mode !== 'prog'" class="mem">M</span>
              <div class="line expr" :style="{ fontSize: `${exprPx}px` }">
                <span>{{ exprLine }}</span>
              </div>
              <div v-if="c.mode !== 'prog'" class="line ans" :class="{ err: !!c.error, preview: !c.done }"
                   :style="{ fontSize: `${ansPx}px` }" @click="copyAnswer">
                <span>{{ ansLine }}</span>
              </div>
              <div v-else class="bases">
                <div v-for="b in BASE_ROWS" :key="b.base" class="brow" :class="{ on: c.base === b.base }"
                     @click="setBase(b.base)">
                  <span class="btag">{{ b.tag }}</span>
                  <span class="bval">{{ c.fmtInt(pv, b.base) }}</span>
                </div>
              </div>
              <div v-if="copied" class="toast">Copied</div>
            </div>

            <!-- the bits of the value, each a switch -->
            <div v-if="c.mode === 'prog' && showBits" class="bits">
              <div v-for="(nib, n) in nibbles" :key="n" class="nib">
                <span v-for="bit in nib" :key="bit" class="bit" :class="{ one: bitOn(bit) }"
                      :title="`bit ${bit}`" @click="flipBit(bit)">{{ bitOn(bit) ? 1 : 0 }}</span>
                <span class="bidx">{{ nib[nib.length - 1] }}</span>
              </div>
            </div>

            <!-- the keys -->
            <div class="keys">
              <div v-if="c.mode !== 'basic'" class="block fn">
                <button v-for="k in block" :key="k.id" class="key" :class="[k.kind, keyClass(k)]"
                        :disabled="!enabled(k.id)" @click="press(k.id)">{{ c.keyLabel(k.id) }}</button>
              </div>
              <div class="block num">
                <button v-for="k in NUMPAD" :key="k.id" class="key" :class="[k.kind, keyClass(k)]"
                        :disabled="!enabled(k.id)" :title="k.id === '⌫' ? 'Backspace — hold to clear' : undefined"
                        @click="press(k.id)" @pointerdown="k.id === '⌫' && holdStart()" @pointerup="holdEnd"
                        @pointerleave="holdEnd">{{ k.label ?? c.keyLabel(k.id) }}</button>
              </div>
            </div>
          </div>

          <!-- the history: beside the keys when there is room, over them when not -->
          <div v-if="histVisible" class="hist" :class="{ side: showSide }">
            <div class="hhead">
              <span>History</span>
              <span class="sp" />
              <button class="link" :disabled="!c.history.length" @click="clearHistory">Clear</button>
              <button v-if="!showSide" class="link" @click="histVisible = false">Close</button>
            </div>
            <div class="hlist">
              <div v-if="!c.history.length" class="hempty">No calculations yet</div>
              <div v-for="(h, i) in c.history" :key="i" class="hrow" @click="recall(i)">
                <div class="hexpr">{{ group(h.expr, h.mode === 'prog', h.base) }}</div>
                <div class="hres">= {{ h.result }}<span v-if="h.mode === 'prog' && h.base !== 10"
                     class="hbase">{{ BASE_NAME[h.base] }}</span></div>
              </div>
            </div>
          </div>
        </div>
      </div>
    </template>
  </FloatingWindow>
</template>

<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, reactive, ref, toRaw, watch } from 'vue'
import FloatingWindow from 'spangap-browser/components/FloatingWindow.vue'
import { focusedWindowId } from 'spangap-browser/lib/windows'
import { Calc, group, type Angle, type Base, type HistoryEntry, type Mode, type Word } from '../lib/calc'

const props = defineProps<{ visible: boolean; title: string; focusToken?: number }>()
const emit = defineEmits<{ 'update:visible': [value: boolean] }>()

const isPhone = window.matchMedia?.('(max-width: 599px)').matches ?? false
const defaultGeom = isPhone ? { x: 0, y: 0, w: 100, h: 92 } : { x: 64, y: 8, w: 24, h: 74 }

type Kind = 'digit' | 'fn' | 'op' | 'eq' | 'clr'
interface KeyDef { id: string; kind: Kind; label?: string }

const MODES: { id: Mode; label: string }[] = [
  { id: 'basic', label: 'Basic' }, { id: 'sci', label: 'Scientific' }, { id: 'prog', label: 'Programmer' },
]
const WORDS: Word[] = [8, 16, 32, 64]
const BASE_ROWS: { base: Base; tag: string }[] = [
  { base: 16, tag: 'HEX' }, { base: 10, tag: 'DEC' }, { base: 8, tag: 'OCT' }, { base: 2, tag: 'BIN' },
]
const BASE_NAME: Record<number, string> = { 16: 'hex', 8: 'oct', 2: 'bin' }

const k = (id: string, kind: Kind, label?: string): KeyDef => ({ id, kind, label })
/* The same keys, in the same places, as the device screen. */
const NUMPAD: KeyDef[] = [
  k('AC', 'clr'), k('⌫', 'clr', '⌫'), k('%', 'fn'), k('÷', 'op'),
  k('7', 'digit'), k('8', 'digit'), k('9', 'digit'), k('×', 'op'),
  k('4', 'digit'), k('5', 'digit'), k('6', 'digit'), k('−', 'op'),
  k('1', 'digit'), k('2', 'digit'), k('3', 'digit'), k('+', 'op'),
  k('±', 'digit'), k('0', 'digit'), k('.', 'digit'), k('=', 'eq'),
]
const SCI: KeyDef[] = [
  k('2nd', 'fn'), k('(', 'fn'), k(')', 'fn'), k('Ans', 'fn'),
  k('sin', 'fn'), k('cos', 'fn'), k('tan', 'fn'), k('pi', 'fn'),
  k('ln', 'fn'), k('log', 'fn'), k('sqrt', 'fn'), k('^', 'fn'),
  k('sq', 'fn'), k('recip', 'fn'), k('!', 'fn'), k('EE', 'fn'),
  k('hyp', 'fn'), k('MC', 'fn'), k('MR', 'fn'), k('M+', 'fn'),
]
const PROG: KeyDef[] = [
  k('A', 'digit'), k('B', 'digit'), k('C', 'digit'), k('AND', 'fn'),
  k('D', 'digit'), k('E', 'digit'), k('F', 'digit'), k('OR', 'fn'),
  k('<<', 'fn'), k('>>', 'fn'), k('NOT', 'fn'), k('XOR', 'fn'),
  k('RoL', 'fn'), k('RoR', 'fn'), k('NAND', 'fn'), k('NOR', 'fn'),
  k('(', 'fn'), k(')', 'fn'), k('mod', 'fn'), k('Ans', 'fn'),
]

/* ---- the engine, and what of it is kept across sessions ---- */

const PREFS_KEY = 'calculator.prefs'
const HIST_KEY = 'calculator.history'

function readJson<T>(key: string, fallback: T): T {
  try { return JSON.parse(localStorage.getItem(key) || 'null') ?? fallback } catch { return fallback }
}

const c = reactive(new Calc()) as Calc
const prefs = readJson<Record<string, unknown>>(PREFS_KEY, {})
if (['basic', 'sci', 'prog'].includes(prefs.mode as string)) c.setMode(prefs.mode as Mode)
if (prefs.angle === 'deg' || prefs.angle === 'rad' || prefs.angle === 'grad') c.setAngle(prefs.angle)
if (WORDS.includes(prefs.word as Word)) c.setWord(prefs.word as Word)
if ([2, 8, 10, 16].includes(prefs.base as number)) c.setBase(prefs.base as Base)
if (typeof prefs.signed === 'boolean') c.setSigned(prefs.signed)
if (typeof prefs.memory === 'number') c.memory = prefs.memory
const savedHistory = readJson<HistoryEntry[]>(HIST_KEY, [])
if (Array.isArray(savedHistory)) c.history = savedHistory
const histVisible = ref(prefs.hist === true)

function savePrefs() {
  try {
    localStorage.setItem(PREFS_KEY, JSON.stringify({
      mode: c.mode, angle: c.angle, base: c.base, word: c.word, signed: c.signed, memory: c.memory,
      hist: histVisible.value,
    }))
  } catch { /* storage full or denied */ }
}
watch(() => [c.mode, c.angle, c.base, c.word, c.signed, c.memory, histVisible.value], savePrefs)
watch(() => c.history.length && c.history[0], () => {
  try { localStorage.setItem(HIST_KEY, JSON.stringify(c.history)) } catch { /* */ }
})

const setMode = (m: Mode) => c.setMode(m)
const setAngle = (a: Angle) => c.setAngle(a)
const setWord = (w: Word) => c.setWord(w)
const setSigned = (s: boolean) => c.setSigned(s)
const setBase = (b: Base) => c.setBase(b)
const recall = (i: number) => { c.recall(i); if (!showSide.value) histVisible.value = false }
const clearHistory = () => c.clearHistory()

/* ---- layout: the window's own size decides it ---- */

const dispRef = ref<HTMLElement | null>(null)
const size = reactive({ w: 0, h: 0, dw: 0 })
let ro: ResizeObserver | null = null
let raf = 0
const rootEl = computed(() => dispRef.value?.closest('.calc') as HTMLElement | null)
watch(rootEl, (el, old) => {
  if (old) ro?.unobserve(old)
  if (!el) return
  /* The sizes feed the layout (the history beside the keys narrows the
   * display), so they are taken in the next frame: changing an observed box
   * from inside its own notification is a ResizeObserver loop. */
  ro ??= new ResizeObserver(() => {
    if (raf) return
    raf = requestAnimationFrame(() => {
      raf = 0
      const r = rootEl.value
      if (r && (size.w !== r.clientWidth || size.h !== r.clientHeight)) {
        size.w = r.clientWidth
        size.h = r.clientHeight
      }
      if (dispRef.value && size.dw !== dispRef.value.clientWidth) size.dw = dispRef.value.clientWidth
    })
  })
  ro.observe(el)
  if (dispRef.value) ro.observe(dispRef.value)
})

/* Side by side once the window is about as wide as it is tall; the history goes
 * beside the keys when there is width to spare. */
const wide = computed(() => size.w >= size.h * 0.9 && size.w > 420)
const showSide = computed(() => histVisible.value && size.w > (c.mode === 'basic' ? 520 : 760))
const showBits = computed(() => size.h > 560)
const block = computed(() => (c.mode === 'prog' ? PROG : SCI))

/* ---- the display text ---- */

const exprLine = computed(() => {
  const e = c.exprText()
  if (c.mode === 'prog' && c.error) return c.error
  if (c.done) return `${e} =`
  return e || '0'
})
const ansLine = computed(() => (c.done ? c.result : c.error || c.preview()))

/* A font size that fits the text across the display: as large as the line
 * allows, then smaller as the text grows. */
function fitPx(text: string, max: number, min: number): number {
  const w = Math.max(100, size.dw - 24)
  const per = 0.56     /* a digit's advance, in ems */
  return Math.round(Math.max(min, Math.min(max, w / Math.max(1, text.length * per))))
}
const big = computed(() => Math.max(26, Math.min(56, size.h * 0.075)))
const small = computed(() => Math.max(14, big.value * 0.45))
const exprPx = computed(() => {
  if (c.mode === 'prog') return fitPx(exprLine.value, big.value * 0.7, 13)
  return c.done ? fitPx(exprLine.value, small.value, 11) : fitPx(exprLine.value, big.value, 14)
})
const ansPx = computed(() => (c.done ? fitPx(ansLine.value, big.value, 14) : fitPx(ansLine.value, small.value, 11)))

/* progValue() caches the last value that evaluated, so it runs on the raw
 * object, off the record, with what it reads named here instead. */
const pv = computed(() => {
  void [c.expr, c.done, c.result, c.word, c.signed, c.base, c.ansInt]
  return toRaw(c).progValue()
})

/* ---- bits ---- */

const nibbles = computed(() => {
  const out: number[][] = []
  for (let n = c.word / 4 - 1; n >= 0; n--) out.push([n * 4 + 3, n * 4 + 2, n * 4 + 1, n * 4])
  return out
})
const bitOn = (bit: number) => ((pv.value >> BigInt(bit)) & 1n) === 1n
const flipBit = (bit: number) => c.setInt(pv.value ^ (1n << BigInt(bit)))

/* ---- keys ---- */

const flash = ref('')
let flashTimer: ReturnType<typeof setTimeout> | undefined
function keyClass(key: KeyDef) {
  return {
    latched: (key.id === '2nd' && c.inv) || (key.id === 'hyp' && c.hyp),
    flash: flash.value === key.id,
  }
}
const enabled = (id: string) => c.keyEnabled(id) && !(c.mode === 'prog' && id === '%')

function press(id: string) {
  if (!enabled(id)) return
  c.press(id)
}

/* Holding ⌫ clears the lot; the click that ends the hold then has nothing to
 * take back. */
let holdTimer: ReturnType<typeof setTimeout> | undefined
function holdStart() {
  holdTimer = setTimeout(() => c.press('AC'), 600)
}
function holdEnd() { if (holdTimer) clearTimeout(holdTimer) }

/* ---- the keyboard, while this window is the focused one ---- */

function typing(t: EventTarget | null): boolean {
  const el = t as HTMLElement | null
  if (!el || !el.tagName) return false
  return el.isContentEditable || ['INPUT', 'TEXTAREA', 'SELECT'].includes(el.tagName)
}
const ours = () => props.visible && focusedWindowId.value === 'calculator'

function onKeyDown(e: KeyboardEvent) {
  if (!ours() || typing(e.target) || e.ctrlKey || e.metaKey || e.altKey) return
  const id = c.keyFor(e.key)
  if (!id) return
  e.preventDefault()
  if (!enabled(id)) return
  c.press(id)
  flash.value = id
  if (flashTimer) clearTimeout(flashTimer)
  flashTimer = setTimeout(() => { flash.value = '' }, 140)
}

/* A pasted expression is typed in, character by character. */
function onPaste(e: ClipboardEvent) {
  if (!ours() || typing(e.target)) return
  const text = e.clipboardData?.getData('text') ?? ''
  if (!text) return
  e.preventDefault()
  for (const ch of text.replace(/\s+/g, '')) {
    const id = c.keyFor(ch)
    if (id && enabled(id)) c.press(id)
  }
}

const copied = ref(false)
let copiedTimer: ReturnType<typeof setTimeout> | undefined
async function copyAnswer() {
  const text = (c.done ? c.result : c.preview()).replace(/,/g, '').replace(/−/g, '-')
  if (!text) return
  try {
    await navigator.clipboard.writeText(text)
    copied.value = true
    if (copiedTimer) clearTimeout(copiedTimer)
    copiedTimer = setTimeout(() => { copied.value = false }, 1200)
  } catch { /* no clipboard in an insecure context */ }
}

onMounted(() => {
  document.addEventListener('keydown', onKeyDown)
  document.addEventListener('paste', onPaste)
})
onBeforeUnmount(() => {
  document.removeEventListener('keydown', onKeyDown)
  document.removeEventListener('paste', onPaste)
  ro?.disconnect()
  if (raf) cancelAnimationFrame(raf)
  if (flashTimer) clearTimeout(flashTimer)
  if (copiedTimer) clearTimeout(copiedTimer)
  if (holdTimer) clearTimeout(holdTimer)
})
</script>

<style scoped>
.calc {
  --bg: #101418; --disp: #0b0f13; --rule: #232b33; --text: #f2f5f8; --sub: #9098a0;
  --accent: #2563a0; --accent-dn: #1d4f80; --amber: #e8a33a;
  --digit: #262e38; --digit-hi: #303a46; --digit-dn: #3a4654;
  --fn: #1a2129; --fn-hi: #222b35; --fn-dn: #2a3440; --fn-txt: #b8c7d6;
  --op: #1c3047; --op-hi: #233b57; --op-dn: #284366; --op-txt: #8cc4ff; --clr-txt: #ff8a80;
  position: relative; height: 100%; display: flex; flex-direction: column; background: var(--bg);
  color: var(--text); overflow: hidden; user-select: none;
  font-family: system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
}

/* -- top bar -- */
.bar { display: flex; align-items: center; gap: 6px; padding: 6px 8px; flex-wrap: wrap; row-gap: 4px; }
.sp { flex: 1; }
.seg { display: inline-flex; background: var(--fn); border-radius: 999px; padding: 2px; gap: 2px; }
.seg button {
  border: none; background: none; color: var(--sub); font: inherit; font-size: 12.5px; padding: 3px 11px;
  border-radius: 999px; cursor: pointer; white-space: nowrap;
}
.seg.small button { font-size: 11.5px; padding: 2px 8px; }
.seg button:hover { color: var(--text); }
.seg button.on { background: var(--accent); color: #fff; }
.icon {
  border: none; background: none; color: var(--sub); cursor: pointer; padding: 4px; border-radius: 6px;
  display: inline-flex;
}
.icon:hover { color: var(--text); background: var(--fn); }
.icon.on { color: var(--op-txt); }

.main { flex: 1; min-height: 0; display: flex; position: relative; }
.work { flex: 1; min-width: 0; display: flex; flex-direction: column; }

/* -- display -- */
.disp {
  position: relative; background: var(--disp); border-top: 1px solid var(--rule); border-bottom: 1px solid var(--rule);
  padding: 10px 14px 8px; display: flex; flex-direction: column; justify-content: flex-end; gap: 2px;
  min-height: 22%;
}
.m-prog .disp { min-height: 0; }
.line { display: flex; justify-content: flex-end; overflow: hidden; white-space: nowrap; line-height: 1.2;
        font-variant-numeric: tabular-nums; transition: font-size 0.12s ease, color 0.12s ease; }
.line span { flex: none; }
.expr { color: var(--text); }
.disp.done .expr { color: var(--sub); }
.m-prog .expr { color: var(--text); }
.ans { color: var(--text); cursor: copy; min-height: 1.2em; }
.ans.preview { color: var(--sub); }
.ans.err { color: var(--amber); }
.mem { position: absolute; left: 12px; top: 8px; font-size: 11px; color: var(--amber); font-weight: 600; }
.toast {
  position: absolute; left: 50%; top: 8px; transform: translateX(-50%); background: var(--fn-dn);
  color: var(--text); font-size: 11.5px; padding: 2px 10px; border-radius: 999px;
}

.bases { display: flex; flex-direction: column; gap: 1px; margin-top: 4px; }
.brow {
  display: flex; align-items: baseline; gap: 10px; padding: 3px 8px; border-radius: 6px; cursor: pointer;
  color: var(--sub); font-variant-numeric: tabular-nums;
}
.brow:hover { background: var(--fn); }
.brow.on { background: #16202b; color: var(--text); }
.btag { flex: none; width: 3em; font-size: 11px; letter-spacing: 0.6px; }
.brow.on .btag { color: var(--op-txt); }
.bval { flex: 1; text-align: right; font-family: "DejaVu Sans Mono", Menlo, Consolas, monospace; font-size: 13.5px;
        overflow-wrap: anywhere; }
.brow.on .bval { font-size: 15px; }

/* -- bits -- */
.bits {
  display: flex; flex-wrap: wrap; justify-content: flex-end; gap: 4px 10px; padding: 8px 14px;
  background: var(--disp); border-bottom: 1px solid var(--rule);
  font-family: "DejaVu Sans Mono", Menlo, Consolas, monospace; font-size: 12px;
}
.nib { display: inline-flex; align-items: baseline; gap: 1px; position: relative; padding-bottom: 9px; }
.bit { width: 0.95em; text-align: center; color: #4a5866; cursor: pointer; border-radius: 3px; }
.bit:hover { background: var(--fn-hi); }
.bit.one { color: var(--op-txt); }
.bidx { position: absolute; right: 1px; bottom: 0; font-size: 8.5px; color: #4a5866; }

/* -- keys -- */
.keys { flex: 1; min-height: 0; display: flex; flex-direction: column; gap: 6px; padding: 6px; }
.wide .keys { flex-direction: row; }
.block { flex: 1; min-height: 0; min-width: 0; display: grid; grid-template-columns: repeat(4, 1fr);
         grid-template-rows: repeat(5, 1fr); gap: 6px; }
.key {
  border: none; border-radius: 10px; font: inherit; cursor: pointer; min-height: 0; min-width: 0; padding: 0;
  font-size: clamp(14px, 3.2cqmin, 24px); display: flex; align-items: center; justify-content: center;
  transition: background-color 0.08s ease, transform 0.05s ease;
}
.calc { container-type: size; }
.key:active:not(:disabled), .key.flash { transform: scale(0.96); }
.key.digit { background: var(--digit); color: var(--text); font-size: clamp(16px, 4cqmin, 28px); }
.key.digit:hover:not(:disabled) { background: var(--digit-hi); }
.key.digit:active:not(:disabled), .key.digit.flash { background: var(--digit-dn); }
.key.fn { background: var(--fn); color: var(--fn-txt); font-size: clamp(12px, 2.8cqmin, 19px); }
.key.fn:hover:not(:disabled) { background: var(--fn-hi); }
.key.fn:active:not(:disabled), .key.fn.flash { background: var(--fn-dn); }
.key.op { background: var(--op); color: var(--op-txt); font-size: clamp(18px, 4.4cqmin, 30px); }
.key.op:hover:not(:disabled) { background: var(--op-hi); }
.key.op:active:not(:disabled), .key.op.flash { background: var(--op-dn); }
.key.eq { background: var(--accent); color: #fff; font-size: clamp(18px, 4.4cqmin, 30px); }
.key.eq:hover { background: #2b6fb3; }
.key.eq:active, .key.eq.flash { background: var(--accent-dn); }
.key.clr { background: var(--fn); color: var(--clr-txt); }
.key.clr:hover { background: var(--fn-hi); }
.key.clr:active, .key.clr.flash { background: var(--fn-dn); }
.key.latched { background: var(--accent) !important; color: #fff !important; }
.key:disabled { color: #3a4652; cursor: default; }

/* -- history -- */
.hist {
  position: absolute; inset: 0; z-index: 2; background: var(--bg); display: flex; flex-direction: column;
}
.hist.side { position: static; flex: none; width: 38%; max-width: 360px; border-left: 1px solid var(--rule); }
.hhead { display: flex; align-items: center; gap: 10px; padding: 8px 12px; border-bottom: 1px solid var(--rule);
         font-size: 13px; color: var(--sub); }
.link { border: none; background: none; color: var(--op-txt); font: inherit; font-size: 12.5px; cursor: pointer; padding: 0; }
.link:disabled { color: #3a4652; cursor: default; }
.hlist { flex: 1; overflow-y: auto; }
.hempty { padding: 16px 12px; color: var(--sub); font-size: 13px; }
.hrow { padding: 8px 12px; border-bottom: 1px solid var(--rule); text-align: right; cursor: pointer; }
.hrow:hover { background: var(--fn); }
.hexpr { color: var(--sub); font-size: 12.5px; overflow-wrap: anywhere; }
.hres { color: var(--text); font-size: 16px; margin-top: 2px; overflow-wrap: anywhere; font-variant-numeric: tabular-nums; }
.hbase { color: var(--sub); font-size: 11px; margin-left: 6px; }
</style>
