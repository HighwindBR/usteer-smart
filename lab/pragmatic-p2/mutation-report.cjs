// SPDX-License-Identifier: GPL-2.0-only
// Loaded in the isolated test process. Preserve Node's native stderr and
// exit status while reporting the thrown class and the full message as JSON.
const assert = require('node:assert/strict');
const {writeSync} = require('node:fs');

process.on('uncaughtExceptionMonitor', error => {
  let type = 'other';
  let message = error?.message;
  if (error?.constructor === Error && error.name === 'Error') type = 'Error';
  if (error?.constructor === assert.AssertionError && error.code === 'ERR_ASSERTION') {
    type = 'AssertionError [ERR_ASSERTION]';
    // Some Node versions append a generated equality diff to the message.
    // Strip it only when this runtime reproduces the whole string exactly.
    if (['strictEqual', 'deepStrictEqual'].includes(error.operator) && typeof message === 'string') {
      const first = message.split('\n', 1)[0];
      try {
        assert[error.operator](error.actual, error.expected, first);
      } catch (replayed) {
        if (replayed.constructor === assert.AssertionError && replayed.message === message) message = first;
      }
    }
  }
  writeSync(2, 'P2517_EXCEPTION ' + JSON.stringify([type, message]) + '\n');
});
