import { ref } from 'vue'
import { registerApp } from 'spangap-browser/lib/apps'
import { registerWindowMount } from 'spangap-browser/lib/windowMounts'
import CalculatorWindow from '../panels/CalculatorWindow.vue'

/* FloatingWindow restores its own saved visibility on mount and emits it back. */
export const calculatorVisible = ref(false)
export const calculatorFocus = ref(0)
export function showCalculator() {
  calculatorVisible.value = true
  calculatorFocus.value++
}

export function registerCalculator() {
  /* Dock app; self-mounts its window, so no buildable MainLayout edit. */
  registerApp({ id: 'calculator', label: 'Calculator', icon: 'calculator', placement: 7,
                open: showCalculator, isOpen: () => calculatorVisible.value })
  registerWindowMount({ id: 'calculator', title: 'Calculator', component: CalculatorWindow,
                        visible: calculatorVisible, focusToken: calculatorFocus })
}
