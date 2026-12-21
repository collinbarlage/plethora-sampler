// Bridge between React and the plugin's parameters.
//
// Inside the plugin, JUCE injects window.__JUCE__ and each parameter is reachable
// through getSliderState(id) from @juce-framework/webview.
// In a normal browser (npm run dev without the plugin) a mock with the same API
// is used, so the UI can be designed and tested on its own.

import { useEffect, useState } from 'react';

export const inPlugin = typeof window !== 'undefined' && window.__JUCE__ !== undefined;

// Imported lazily: the JUCE module reads window.__JUCE__ as soon as it loads.
let juceModulePromise = null;
const loadJuce = () => (juceModulePromise ??= import('@juce-framework/webview'));

class Listeners {
  #next = 0;
  #fns = new Map();
  addListener(fn) { this.#fns.set(++this.#next, fn); return this.#next; }
  removeListener(id) { this.#fns.delete(id); }
  callListeners() { this.#fns.forEach((fn) => fn()); }
}

/** Browser-only stand-in with the same interface as JUCE's SliderState. */
class MockSliderState {
  constructor(properties, defaultValue) {
    this.properties = { skew: 1, interval: 0, numSteps: 100, parameterIndex: -1, ...properties };
    this.scaledValue = defaultValue;
    this.valueChangedEvent = new Listeners();
    this.propertiesChangedEvent = new Listeners();
  }
  getScaledValue() { return this.scaledValue; }
  getNormalisedValue() { return toNormalised(this.properties, this.scaledValue); }
  setNormalisedValue(n) {
    this.scaledValue = snap(this.properties, fromNormalised(this.properties, n));
    this.valueChangedEvent.callListeners();
  }
  sliderDragStarted() {}
  sliderDragEnded() {}
}

const mocks = new Map();

async function getSliderState(id, mock) {
  if (inPlugin) return (await loadJuce()).getSliderState(id);
  if (!mocks.has(id)) mocks.set(id, new MockSliderState(mock.properties, mock.defaultValue));
  return mocks.get(id);
}

// Same maths as JUCE's NormalisableRange with a skew factor.
export function toNormalised({ start, end, skew }, scaled) {
  const proportion = Math.min(1, Math.max(0, (scaled - start) / (end - start)));
  return Math.pow(proportion, skew);
}

export function fromNormalised({ start, end, skew }, normalised) {
  return Math.pow(Math.min(1, Math.max(0, normalised)), 1 / skew) * (end - start) + start;
}

function snap({ start, end, interval }, value) {
  if (!interval) return value;
  return Math.min(end, Math.max(start, start + interval * Math.round((value - start) / interval)));
}

/**
 * Subscribes a component to one parameter.
 * `mock` = { properties: {start, end, skew, interval, name, label}, defaultValue } is used
 * only outside the plugin.
 */
export function useSliderParam(id, mock) {
  const [slider, setSlider] = useState(null);
  const [, setRevision] = useState(0);

  useEffect(() => {
    let cancelled = false;
    let state = null;
    let valueId;
    let propsId;
    const refresh = () => setRevision((r) => r + 1);

    getSliderState(id, mock).then((s) => {
      if (cancelled) return;
      state = s;
      valueId = s.valueChangedEvent.addListener(refresh);
      propsId = s.propertiesChangedEvent.addListener(refresh);
      setSlider(s);
    });

    return () => {
      cancelled = true;
      if (state) {
        state.valueChangedEvent.removeListener(valueId);
        state.propertiesChangedEvent.removeListener(propsId);
      }
    };
    // mock is static per parameter
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [id]);

  return slider;
}

/** Browser-only stand-in with the same interface as JUCE's ToggleState. */
class MockToggleState {
  constructor(properties, defaultValue) {
    this.properties = { parameterIndex: -1, ...properties };
    this.value = defaultValue;
    this.valueChangedEvent = new Listeners();
    this.propertiesChangedEvent = new Listeners();
  }
  getValue() { return this.value; }
  setValue(v) { this.value = v; this.valueChangedEvent.callListeners(); }
}

const toggleMocks = new Map();

async function getToggleState(id, mock) {
  if (inPlugin) return (await loadJuce()).getToggleState(id);
  if (!toggleMocks.has(id)) toggleMocks.set(id, new MockToggleState(mock.properties, mock.defaultValue));
  return toggleMocks.get(id);
}

/**
 * Subscribes a component to one on/off parameter (JUCE WebToggleButtonRelay).
 * `mock` = { properties: {name}, defaultValue } is used only outside the plugin.
 */
export function useToggleParam(id, mock) {
  const [toggle, setToggle] = useState(null);
  const [, setRevision] = useState(0);

  useEffect(() => {
    let cancelled = false;
    let state = null;
    let valueId;
    const refresh = () => setRevision((r) => r + 1);

    getToggleState(id, mock).then((s) => {
      if (cancelled) return;
      state = s;
      valueId = s.valueChangedEvent.addListener(refresh);
      setToggle(s);
    });

    return () => {
      cancelled = true;
      if (state) state.valueChangedEvent.removeListener(valueId);
    };
    // mock is static per parameter
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [id]);

  return toggle;
}
