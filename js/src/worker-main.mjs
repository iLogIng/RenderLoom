// Shared qjs process worker loop: NDJSON v1 over stdin/stdout using qjs:std.
// A renderer instance is supplied by the concrete entry bundle so that each
// bundle only carries the engine it needs.

import * as std from 'qjs:std';
import { createEnvelopeHandler } from './handle-envelope.mjs';

function send(payload) {
  std.out.puts(JSON.stringify(payload) + '\n');
  std.out.flush();
}

export async function runWorker(renderer) {
  const handler = createEnvelopeHandler(renderer, { runtimeVersion: __RENDERLOOM_RUNTIME__ });
  send({ type: 'ready', ...handler.meta });

  while (true) {
    const line = std.in.getline();
    if (line === null) {
      break;
    }
    if (!line.trim()) {
      continue;
    }

    let response;
    try {
      response = await handler.handleLine(line);
    } catch (error) {
      response = handler.internalResponse(error && error.message ? error.message : String(error));
    }

    if (response === null) {
      break;
    }
    send(response);
  }
}
