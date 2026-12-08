// Embedded-runtime module for MathJax (no qjs:std).
import { installBridge } from './embed-main.mjs';
import { createMathjaxRenderer } from './mathjax-renderer.mjs';

installBridge(createMathjaxRenderer());
