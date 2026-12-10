// MathJax 3.2.2 -> SVG using the lite (no-DOM) adaptor.
// This module is pure JavaScript and must stay free of qjs:std, DOM and Node APIs.

import { mathjax } from 'mathjax-full/js/mathjax.js';
import { TeX } from 'mathjax-full/js/input/tex.js';
import { SVG } from 'mathjax-full/js/output/svg.js';
import { liteAdaptor } from 'mathjax-full/js/adaptors/liteAdaptor.js';
import { RegisterHTMLHandler } from 'mathjax-full/js/handlers/html.js';
import { AllPackages } from 'mathjax-full/js/input/tex/AllPackages.js';

const adaptor = liteAdaptor();
RegisterHTMLHandler(adaptor);

const tex = new TeX({ packages: AllPackages });
const svg = new SVG({ fontCache: 'local' });
const document = mathjax.document('', { InputJax: tex, OutputJax: svg });

function startsControlWord(text, word) {
  return text.startsWith(word) && !/[A-Za-z]/.test(text.charAt(word.length) || '');
}

// MathJax only honours `\\` inside array-like environments. For tolerant
// display-math input, wrap a source whose only line breaks are top-level `\\`
// or `\newline` in a gathered (or aligned, if it uses `&`) environment.
// Inline math, sources with a top-level environment, and sources with
// unbalanced braces are left untouched.
function wrapTopLevelLineBreaks(source) {
  let depth = 0;
  let breakAtTop = false;
  let alignmentAtTop = false;
  let environmentAtTop = false;
  let taggedAtTop = false;

  for (let i = 0; i < source.length; i += 1) {
    const ch = source[i];
    if (ch === '%') {
      const newline = source.indexOf('\n', i);
      if (newline < 0) {
        break;
      }
      i = newline;
      continue;
    }
    if (ch === '\\') {
      if (source[i + 1] === '\\') {
        if (depth === 0) {
          breakAtTop = true;
        }
        i += 1;
        continue;
      }
      const rest = source.slice(i + 1);
      if (depth === 0 && startsControlWord(rest, 'newline')) {
        breakAtTop = true;
        i += 7;
        continue;
      }
      if (depth === 0 && startsControlWord(rest, 'begin')) {
        environmentAtTop = true;
        break;
      }
      if (depth === 0
          && (startsControlWord(rest, 'tag') || startsControlWord(rest, 'notag')
              || startsControlWord(rest, 'nonumber'))) {
        taggedAtTop = true;
      }
      // Skip the escaped character so \{, \}, \& and \% do not change state.
      i += 1;
      continue;
    }
    if (ch === '{') {
      depth += 1;
      continue;
    }
    if (ch === '}') {
      depth -= 1;
      if (depth < 0) {
        return source;
      }
      continue;
    }
    if (ch === '&' && depth === 0) {
      alignmentAtTop = true;
    }
  }

  if (!breakAtTop || environmentAtTop || taggedAtTop || depth !== 0) {
    return source;
  }
  const environment = alignmentAtTop ? 'aligned' : 'gathered';
  return `\\begin{${environment}}${source}\n\\end{${environment}}`;
}

export function renderMath(texString, display = true, options = {}) {
  const source =
    display === true && options.wrapTopLevelLineBreaks === true
      ? wrapTopLevelLineBreaks(texString)
      : texString;
  const node = document.convert(source, {
    display,
    em: options.em ?? 16,
    ex: options.ex ?? 8,
    containerWidth: options.containerWidth ?? 800,
    scale: options.scale ?? 1,
  });
  return adaptor.innerHTML(node);
}
