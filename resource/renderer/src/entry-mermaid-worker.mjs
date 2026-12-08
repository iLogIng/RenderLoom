// qjs process worker for Mermaid: NDJSON v1 over stdin/stdout.
import { runWorker } from './worker-main.mjs';
import { createMermaidRenderer } from './mermaid-renderer.mjs';

await runWorker(createMermaidRenderer());
