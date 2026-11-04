import test from 'node:test';
import assert from 'node:assert/strict';
import { InputState } from '../firmware/obd-1.75b/main/web/input.mjs';

test('multitouch, cancel, disconnect and restore release held inputs', () => {
  const input = new InputState();
  input.press(1, 1); assert.equal(input.buttons, 0);
  input.setConnected(true);
  input.press(1, 1); input.press(2, 2); assert.equal(input.buttons, 3);
  input.release(1); assert.equal(input.buttons, 2);
  input.release(2); assert.equal(input.buttons, 0);
  input.press(1, 1); input.press(3, 1);
  input.release(1); assert.equal(input.buttons, 1);
  input.setConnected(false); assert.equal(input.buttons, 0);
  input.setConnected(true); assert.equal(input.buttons, 0);
  input.press(4, 1); input.restoreReal();
  assert.equal(input.buttons, 0); assert.equal(input.restore, true);
});
