// qjs process worker for MathJax: NDJSON v1 over stdin/stdout.
import { runWorker } from './worker-main.mjs';
import { createMathjaxRenderer } from './mathjax-renderer.mjs';

await runWorker(createMathjaxRenderer());
