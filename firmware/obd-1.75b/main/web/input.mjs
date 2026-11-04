// Pure input state, shared by the browser and focused Node tests.
export class InputState {
  constructor() {
    this.pointers = new Map();
    this.connected = false;
    this.restore = false;
  }
  setConnected(value) {
    this.connected = value;
    if (!value) this.clear();
  }
  press(id, button) {
    if (this.connected && (button === 1 || button === 2)) this.pointers.set(id, button);
  }
  release(id) { this.pointers.delete(id); }
  clear() { this.pointers.clear(); }
  restoreReal() { this.clear(); this.restore = true; }
  get buttons() {
    let result = 0;
    for (const button of this.pointers.values()) result |= button;
    return result;
  }
}
