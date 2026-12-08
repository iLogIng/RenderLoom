// Test worker: reports ready, then exits before answering any request.
import * as std from 'qjs:std';

std.out.puts(JSON.stringify({
  type: 'ready',
  protocolVersion: 1,
  worker: 'mathjax',
  rendererVersion: '0.0.0-test',
  runtimeVersion: 'quickjs-ng-0.18.0',
  capabilities: ['render'],
}) + '\n');
std.out.flush();
std.in.getline();
std.exit(3);
