// Builds the four renderer bundles and a hash manifest.
//
//   dist/mathjax-worker.mjs   qjs process worker (NDJSON over qjs:std)
//   dist/mermaid-worker.mjs
//   dist/mathjax-embed.mjs    embedded runtime module (no qjs:std)
//   dist/mermaid-embed.mjs
//
// Node and esbuild are build-time only; nothing here reaches the runtime.

import { createHash } from 'node:crypto';
import { readFile, writeFile, mkdir } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import esbuild from 'esbuild';

const here = dirname(fileURLToPath(import.meta.url));
const outDir = join(here, 'dist');

const QUICKJS_RUNTIME = 'quickjs-ng-0.18.0';

const RENDERERS = [
  { kind: 'mathjax', packageName: 'mathjax-full', bundlePrefix: 'mathjax' },
  { kind: 'mermaid-full', packageName: 'mermaid', bundlePrefix: 'mermaid' },
];

// Each entry imports exactly one engine, so a bundle never carries both.
const VARIANTS = [
  { mode: 'process', suffix: 'worker', external: ['qjs:std'] },
  { mode: 'embed', suffix: 'embed', external: [] },
];

async function installedVersion(packageName) {
  const manifest = JSON.parse(
    await readFile(join(here, 'node_modules', packageName, 'package.json'), 'utf8'),
  );
  return manifest.version;
}

async function buildOne(renderer, variant) {
  const outfile = join(outDir, `${renderer.bundlePrefix}-${variant.suffix}.mjs`);
  await esbuild.build({
    entryPoints: [join(here, 'src', `entry-${renderer.bundlePrefix}-${variant.suffix}.mjs`)],
    outfile,
    bundle: true,
    format: 'esm',
    platform: 'neutral',
    target: 'es2022',
    minify: true,
    legalComments: 'inline',
    charset: 'utf8',
    external: variant.external,
    define: {
      __RENDERLOOM_RUNTIME__: JSON.stringify(QUICKJS_RUNTIME),
    },
    logLevel: 'warning',
  });

  const bytes = await readFile(outfile);
  return {
    file: `${renderer.bundlePrefix}-${variant.suffix}.mjs`,
    mode: variant.mode,
    kind: renderer.kind,
    sha256: createHash('sha256').update(bytes).digest('hex'),
    size: bytes.length,
  };
}

await mkdir(outDir, { recursive: true });

const versions = {};
for (const renderer of RENDERERS) {
  versions[renderer.kind] = {
    package: renderer.packageName,
    version: await installedVersion(renderer.packageName),
  };
}

const bundles = {};
for (const renderer of RENDERERS) {
  for (const variant of VARIANTS) {
    const built = await buildOne(renderer, variant);
    bundles[built.file] = built;
  }
}

const manifest = {
  protocolVersion: 1,
  runtime: QUICKJS_RUNTIME,
  renderers: versions,
  bundles,
};

await writeFile(join(outDir, 'manifest.json'), `${JSON.stringify(manifest, null, 2)}\n`);

for (const bundle of Object.values(bundles)) {
  console.log(
    `${bundle.file.padEnd(24)} ${String(bundle.size).padStart(9)} bytes  sha256:${bundle.sha256}`,
  );
}
console.log(`manifest written to ${join(outDir, 'manifest.json')}`);
