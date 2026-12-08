// Embedded-runtime module for Mermaid (no qjs:std).
import { installBridge } from './embed-main.mjs';
import { createMermaidRenderer } from './mermaid-renderer.mjs';

installBridge(createMermaidRenderer());
