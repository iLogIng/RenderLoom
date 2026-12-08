// Error taxonomy shared by the JavaScript renderers and the host-side protocol.
// Codes are stable strings; the C++ side mirrors them in renderer/protocol.h.

export class RenderError extends Error {
  constructor(code, message, retryable = false) {
    super(message);
    this.name = 'RenderError';
    this.code = code;
    this.retryable = retryable === true;
  }
}

export const ErrorCode = Object.freeze({
  invalidJson: 'invalid_json',
  invalidRequest: 'invalid_request',
  unsupportedOp: 'unsupported_op',
  unsupportedRenderer: 'unsupported_renderer',
  sourceTooLarge: 'source_too_large',
  renderFailed: 'render_failed',
  resultTooLarge: 'result_too_large',
  internal: 'internal',
});

export function toRenderError(error) {
  if (error instanceof RenderError) {
    return error;
  }
  const message =
    error && typeof error.message === 'string' && error.message
      ? error.message
      : String(error);
  return new RenderError(ErrorCode.renderFailed, message, false);
}
