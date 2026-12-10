// Request parameter validation. The renderers only ever see trusted bundle code,
// but `source`, themes and options arrive as untrusted data, so every field is
// checked before it reaches MathJax or Mermaid.

import { ErrorCode, RenderError } from './errors.mjs';

export const DEFAULT_MAX_SOURCE_BYTES = 256 * 1024;
export const MAX_THEME_VARIABLES = 16;

// Deterministic UTF-8 byte length without TextEncoder (not guaranteed in all
// embedded runtimes).
export function utf8Length(text) {
  let bytes = 0;
  for (let i = 0; i < text.length; i += 1) {
    const code = text.codePointAt(i);
    if (code > 0xffff) {
      bytes += 4;
      i += 1;
    } else if (code > 0x7ff) {
      bytes += 3;
    } else if (code > 0x7f) {
      bytes += 2;
    } else {
      bytes += 1;
    }
  }
  return bytes;
}

export function requireSource(params, maxSourceBytes = DEFAULT_MAX_SOURCE_BYTES) {
  const source = params.source;
  if (typeof source !== 'string') {
    throw new RenderError(ErrorCode.invalidRequest, 'params.source must be a string');
  }
  if (utf8Length(source) > maxSourceBytes) {
    throw new RenderError(
      ErrorCode.sourceTooLarge,
      `params.source exceeds ${maxSourceBytes} bytes`,
    );
  }
  return source;
}

export function optionalDisplay(params, fallback = true) {
  const display = params.display;
  if (display === undefined) {
    return fallback;
  }
  if (typeof display !== 'boolean') {
    throw new RenderError(ErrorCode.invalidRequest, 'params.display must be a boolean');
  }
  return display;
}

export function allowedTheme(params, allowed, fallback) {
  const theme = params.theme;
  if (theme === undefined) {
    return fallback;
  }
  if (typeof theme !== 'string' || !allowed.has(theme)) {
    throw new RenderError(ErrorCode.invalidRequest, 'params.theme is not an allowed theme');
  }
  return theme;
}

export function allowedThemeVariables(params, allowed, maxVariables = MAX_THEME_VARIABLES) {
  const input = params.themeVariables;
  if (input === undefined) {
    return {};
  }
  if (input === null || typeof input !== 'object' || Array.isArray(input)) {
    throw new RenderError(
      ErrorCode.invalidRequest,
      'params.themeVariables must be an object',
    );
  }
  const output = {};
  let count = 0;
  for (const key of allowed) {
    const value = input[key];
    if (value === undefined) {
      continue;
    }
    if (typeof value !== 'string') {
      throw new RenderError(
        ErrorCode.invalidRequest,
        `params.themeVariables.${key} must be a string`,
      );
    }
    if (value.length > 128) {
      throw new RenderError(
        ErrorCode.invalidRequest,
        `params.themeVariables.${key} is too long`,
      );
    }
    output[key] = value;
    count += 1;
    if (count > maxVariables) {
      throw new RenderError(
        ErrorCode.invalidRequest,
        'too many theme variables',
      );
    }
  }
  return output;
}

export function optionalBoolean(params, name, fallback = false) {
  const value = params[name];
  if (value === undefined) {
    return fallback;
  }
  if (typeof value !== 'boolean') {
    throw new RenderError(ErrorCode.invalidRequest, `params.${name} must be a boolean`);
  }
  return value;
}
