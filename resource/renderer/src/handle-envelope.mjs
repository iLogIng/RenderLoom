// NDJSON v1 envelope handling shared by the qjs process worker and the embedded
// runtime bridge. Parsing and validation never throw: every failure becomes an
// error response so the host can keep the channel alive.

import { ErrorCode, RenderError, toRenderError } from './errors.mjs';
import { PROTOCOL_VERSION } from './versions.mjs';
import { utf8Length } from './validate.mjs';

const MAX_REQUEST_ID_BYTES = 128;
const MAX_RESULT_BYTES = 16 * 1024 * 1024;

function isObject(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function elapsedSince(started) {
  const elapsed = Date.now() - started;
  return elapsed > 0 ? elapsed : 0;
}

function errorResponse(id, code, message, started, retryable = false) {
  return {
    type: 'response',
    id: typeof id === 'string' ? id : '',
    ok: false,
    error: {
      code,
      message: String(message).slice(0, 4096),
      retryable: retryable === true,
    },
    elapsedMs: elapsedSince(started),
  };
}

function okResponse(id, svg, started) {
  return {
    type: 'response',
    id,
    ok: true,
    result: { svg },
    elapsedMs: elapsedSince(started),
  };
}

export function createEnvelopeHandler(renderer, options = {}) {
  const runtimeVersion = options.runtimeVersion ?? 'unknown';
  let readyPromise = null;

  const ensureReady = () => {
    if (!readyPromise) {
      readyPromise = Promise.resolve()
        .then(() => renderer.prepare())
        .catch((error) => {
          readyPromise = null;
          throw error;
        });
    }
    return readyPromise;
  };

  const meta = {
    protocolVersion: PROTOCOL_VERSION,
    worker: renderer.kind,
    rendererVersion: renderer.version,
    runtimeVersion,
    capabilities: renderer.capabilities.slice(),
  };

  async function dispatch(message, started) {
    if (!isObject(message)) {
      return errorResponse('', ErrorCode.invalidRequest, 'message must be an object', started);
    }

    const type = message.type;
    if (type === 'shutdown') {
      return null;
    }
    if (type !== 'request') {
      return errorResponse(
        message.id,
        ErrorCode.invalidRequest,
        `unsupported message type: ${String(type)}`,
        started,
      );
    }

    if (typeof message.id !== 'string' || message.id === '') {
      return errorResponse('', ErrorCode.invalidRequest, 'request.id must be a non-empty string', started);
    }
    if (utf8Length(message.id) > MAX_REQUEST_ID_BYTES) {
      return errorResponse(message.id, ErrorCode.invalidRequest, 'request.id is too long', started);
    }
    if (message.op !== 'render') {
      return errorResponse(
        message.id,
        ErrorCode.unsupportedOp,
        `unsupported operation: ${String(message.op)}`,
        started,
      );
    }
    if (!isObject(message.params)) {
      return errorResponse(message.id, ErrorCode.invalidRequest, 'request.params must be an object', started);
    }

    try {
      await ensureReady();
      const result = await renderer.render(message.params);
      const svg = result && typeof result.svg === 'string' ? result.svg : '';
      if (svg === '') {
        return errorResponse(message.id, ErrorCode.renderFailed, 'renderer returned an empty SVG', started);
      }
      if (utf8Length(svg) > MAX_RESULT_BYTES) {
        return errorResponse(message.id, ErrorCode.resultTooLarge, 'renderer result exceeds 16 MiB', started);
      }
      return okResponse(message.id, svg, started);
    } catch (error) {
      const failure = error instanceof RenderError ? error : toRenderError(error);
      return errorResponse(message.id, failure.code, failure.message, started, failure.retryable);
    }
  }

  return {
    meta,

    // Raw NDJSON line in, response object out. Returns null for shutdown.
    async handleLine(line) {
      const started = Date.now();
      let message;
      try {
        message = JSON.parse(line);
      } catch (error) {
        const messageText = error && error.message ? error.message : String(error);
        return errorResponse('', ErrorCode.invalidJson, messageText, started);
      }
      return dispatch(message, started);
    },

    // Pre-parsed message in, response object out. Returns null for shutdown.
    async handleMessage(message) {
      return dispatch(message, Date.now());
    },

    // For host-side exceptions that happen outside dispatch.
    internalResponse(message) {
      return errorResponse('', ErrorCode.internal, message, Date.now());
    },
  };
}
