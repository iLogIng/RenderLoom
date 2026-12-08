// Mermaid renderer: diagram source in, self-contained SVG out.
//
// Mermaid 13 renders without a DOM (`renderSync`/`render` draw through the
// stream writer), but each diagram type is a lazily imported plugin. A type is
// preloaded on its first request and cached in the module registry afterwards.

import mermaid from 'mermaid';
import { ErrorCode, RenderError } from './errors.mjs';
import { allowedTheme, allowedThemeVariables, optionalDisplay, requireSource } from './validate.mjs';
import { MERMAID_VERSION } from './versions.mjs';

export const ALLOWED_THEMES = Object.freeze(['default', 'dark', 'forest', 'neutral', 'base']);

export const ALLOWED_THEME_VARIABLES = Object.freeze([
  'primaryColor',
  'lineColor',
  'textColor',
  'mainBkg',
  'nodeBorder',
  'nodeTextColor',
  'arrowheadColor',
  'edgeLabelBackground',
]);

const THEMES = new Set(ALLOWED_THEMES);
const THEME_VARIABLES = new Set(ALLOWED_THEME_VARIABLES);

function baseConfig(theme, themeVariables) {
  return {
    startOnLoad: false,
    securityLevel: 'strict',
    theme,
    themeVariables,
    deterministicIds: true,
    deterministicIDSeed: 'renderloom',
    // Literal colours instead of CSS custom properties: the SVG must be
    // self-contained for hosts and rasterizers that implement only SVG 1.1.
    output: { cssVariables: false },
  };
}

function errorMessage(error) {
  if (!error) {
    return 'mermaid render failed';
  }
  if (typeof error.message === 'string' && error.message) {
    return error.message;
  }
  return String(error);
}

export function createMermaidRenderer() {
  let initialized = false;
  const loadedTypes = new Set();
  let renderCounter = 0;

  function initialize(theme, themeVariables) {
    mermaid.initialize(baseConfig(theme, themeVariables));
    initialized = true;
  }

  initialize('default', {});

  async function ensureType(source) {
    let type;
    try {
      type = mermaid.detectType(source);
    } catch {
      // Detection failures are reported by render() with a Mermaid message;
      // there is nothing to preload in that case.
      return;
    }
    if (typeof type !== 'string' || type === '' || loadedTypes.has(type)) {
      return;
    }
    await mermaid.preload({ types: [type] });
    loadedTypes.add(type);
  }

  return {
    kind: 'mermaid-full',
    version: MERMAID_VERSION,
    capabilities: ['render'],

    async prepare() {
      // Warm the most common diagram type so the first flowchart request does
      // not also pay plugin load time.
      if (!loadedTypes.has('flowchart')) {
        await mermaid.preload({ types: ['flowchart'] });
        loadedTypes.add('flowchart');
      }
    },

    async render(params) {
      const source = requireSource(params);
      optionalDisplay(params); // mermaid diagrams are always display blocks
      const theme = allowedTheme(params, THEMES, 'default');
      const themeVariables = allowedThemeVariables(params, THEME_VARIABLES);

      await ensureType(source);

      if (initialized) {
        initialize(theme, themeVariables);
      }

      let drawn;
      try {
        drawn = await mermaid.render(`renderloom-${++renderCounter}`, source);
      } catch (error) {
        throw new RenderError(ErrorCode.renderFailed, errorMessage(error), false);
      }

      const svg = drawn && typeof drawn.svg === 'string' ? drawn.svg : '';
      if (!svg.startsWith('<svg')) {
        throw new RenderError(ErrorCode.renderFailed, 'mermaid returned no SVG root', false);
      }
      return { svg };
    },
  };
}
