// MathJax renderer: TeX source in, self-contained SVG out.
// MathJax 3 error output is a <merror> node carrying data-mjx-error; a library
// caller must not receive that as a successful render.

import { renderMath } from './mathjax-core.mjs';
import { ErrorCode, RenderError } from './errors.mjs';
import { optionalBoolean, optionalDisplay, requireSource } from './validate.mjs';
import { MATHJAX_VERSION } from './versions.mjs';

const MJX_ERROR_ATTRIBUTE = /data-mjx-error="([^"]*)"/;

const ENTITIES = Object.freeze({
  '&quot;': '"',
  '&#39;': "'",
  '&apos;': "'",
  '&lt;': '<',
  '&gt;': '>',
  '&amp;': '&',
});

function decodeEntities(text) {
  return text.replace(/&(?:quot|#39|apos|lt|gt|amp);/g, (entity) => ENTITIES[entity] ?? entity);
}

export function createMathjaxRenderer() {
  return {
    kind: 'mathjax',
    version: MATHJAX_VERSION,
    capabilities: ['render'],

    // MathJax has no lazy-loaded diagram plugins; module evaluation already
    // registered the TeX input and SVG output.
    prepare() {
      return Promise.resolve();
    },

    render(params) {
      const source = requireSource(params);
      const display = optionalDisplay(params);
      const wrapTopLevelLineBreaks = optionalBoolean(
        params, 'wrapTopLevelLineBreaks', false,
      );

      let svg;
      try {
        svg = renderMath(source, display, { wrapTopLevelLineBreaks });
      } catch (error) {
        const message = error && error.message ? error.message : String(error);
        throw new RenderError(ErrorCode.renderFailed, message, false);
      }

      const failure = MJX_ERROR_ATTRIBUTE.exec(svg);
      if (failure) {
        throw new RenderError(ErrorCode.renderFailed, decodeEntities(failure[1]), false);
      }
      if (!svg.startsWith('<svg')) {
        throw new RenderError(ErrorCode.renderFailed, 'MathJax returned no SVG root', false);
      }
      return { svg };
    },
  };
}
