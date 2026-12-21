// Render controls and render state.
//
// In the plugin: calls C++ native functions (PluginEditor.cpp) and listens for the
// "plethoraState" / "activeNotes" events it emits.
// In a plain browser: a mock backend that fakes loading and rendering, so the UI
// can be developed without the plugin.

import { useEffect, useState } from 'react';
import { inPlugin } from './params.js';
import { createMockBackend } from './mockBackend.js';

let juceModulePromise = null;
const loadJuce = () => (juceModulePromise ??= import('@juce-framework/webview'));

const mock = inPlugin ? null : createMockBackend();

/** Calls a native function by name; resolves with its result. */
export async function call(name, ...args) {
  if (!inPlugin) return mock.call(name, ...args);
  const juce = await loadJuce();
  return juce.getNativeFunction(name)(...args);
}

function subscribe(eventId, fn) {
  if (!inPlugin) return mock.subscribe(eventId, fn);
  const handle = window.__JUCE__.backend.addEventListener(eventId, fn);
  return () => window.__JUCE__.backend.removeEventListener(handle);
}

/** Current render state; re-renders on every change pushed by the backend. */
export function usePlethoraState() {
  const [state, setState] = useState(null);

  useEffect(() => {
    let alive = true;
    const unsubscribe = subscribe('plethoraState', (s) => alive && setState(s));
    call('getState').then((s) => alive && s && setState(s));
    return () => { alive = false; unsubscribe(); };
  }, []);

  return state;
}

/** MIDI notes currently held (host MIDI or on-screen keyboard). */
export function useActiveNotes() {
  const [notes, setNotes] = useState([]);
  useEffect(() => subscribe('activeNotes', (n) => setNotes(Array.isArray(n) ? n : [])), []);
  return notes;
}
