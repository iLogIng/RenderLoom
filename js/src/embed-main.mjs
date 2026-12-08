// Embedded runtime bridge. The host evaluates this module inside its own
// QuickJS context, then calls `globalThis.__renderloomRequest(line)` once per
// NDJSON request and drains the pending job queue. Responses are delivered
// through the host function `globalThis.__renderloomEmit(jsonString)`.
//
// No qjs:std, no DOM, no filesystem, no timers.

import { createEnvelopeHandler } from './handle-envelope.mjs';

function emit(payload) {
  const sink = globalThis.__renderloomEmit;
  if (typeof sink !== 'function') {
    throw new Error('__renderloomEmit host hook is not installed');
  }
  sink(JSON.stringify(payload));
}

export function installBridge(renderer) {
  const handler = createEnvelopeHandler(renderer, { runtimeVersion: __RENDERLOOM_RUNTIME__ });

  globalThis.__renderloomMeta = JSON.stringify(handler.meta);

  globalThis.__renderloomRequest = function renderloomRequest(line) {
    Promise.resolve()
      .then(() => handler.handleLine(String(line)))
      .then((response) => {
        if (response !== null) {
          emit(response);
        }
      })
      .catch((error) => {
        emit(handler.internalResponse(error && error.message ? error.message : String(error)));
      });
  };
}
