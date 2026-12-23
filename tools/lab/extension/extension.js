// The lab's hidden GNOME Shell: a virtual mouse moved by the JSON steps in $STEPS,
// every step written to $STEPLOG with its time (GLib.get_real_time, microseconds).
// Steps: ["wait", ms], ["place", x, y, w, h], ["shellmax"], ["shellunmax"],
// ["edge", "br"|"r"|"b"|..., dx, dy, ms]  drag an edge of the window,
// ["title", dx, dy, ms]                   drag its title bar (150 px in),
// ["sweep", x0, y0, x1, y1, ms]           move over the window (window coordinates), button up,
// ["click", title, x, y]                 click in a window by title (negative: from the right or bottom),
// ["button", fromRight]                   click a title bar button,
// ["drag", x0, y0, x1, y1, ms]            drag inside the window (window coordinates), button down,
// ["wheel", x, y, clicks, ms]             turn the wheel over the window (positive: down), one click each ms,
// ["swipe", x, y, px, ms]                a two-finger touchpad swipe over the window (positive: content up),
//                                         px (scroll units, 10 px each) in all over ms at one speed, then the fingers lift
//                                         (the axis stops); with ms 0 they rest first, so nothing should glide
// ["shot", file]
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import Shell from 'gi://Shell'; import Gio from 'gi://Gio'; import GLib from 'gi://GLib'; import Clutter from 'gi://Clutter'; import Meta from 'gi://Meta';
const wait = ms => new Promise(r => GLib.timeout_add(0, ms, () => { r(); return false; }));
const log = t => { const f = Gio.File.new_for_path(GLib.getenv('STEPLOG')).append_to(0, null); f.write_bytes(new GLib.Bytes(new TextEncoder().encode(`${GLib.get_real_time()} ${t}\n`)), null); f.close(null); };
export default class {
  win() { return global.get_window_actors().map(a => a.meta_window).find(w => (w.get_title() ?? '').includes(GLib.getenv('TITLE') ?? 'lsw-lab') && w.get_window_type() === Meta.WindowType.NORMAL); }
  // Where the window is, or was last (a placeholder window can give way to another meanwhile).
  rect() { const w = this.win(); if (w) { const r = w.get_frame_rect(); this.last = [r.x, r.y, r.width, r.height]; } return this.last ?? [0, 0, 0, 0]; }
  to(x, y) { this.p.notify_absolute_motion(GLib.get_monotonic_time(), x, y); }
  btn(d, b) { this.p.notify_button(GLib.get_monotonic_time(), b ?? Clutter.BUTTON_PRIMARY, d ? Clutter.ButtonState.PRESSED : Clutter.ButtonState.RELEASED); }
  async path(x0, y0, x1, y1, ms, press, tag) {
    this.to(x0, y0); await wait(300); if (press) { this.btn(true); await wait(120); }
    const n = Math.max(1, Math.round(ms / 8));
    for (let i = 1; i <= n; i++) { const s = (1 - Math.cos(Math.PI * i / n)) / 2, x = x0 + (x1 - x0) * s, y = y0 + (y1 - y0) * s; this.to(x, y); if (tag) log(`${tag} ${Math.round(x)} ${Math.round(y)}`); await wait(8); }
    await wait(80); if (press) this.btn(false); }
  async run() {
    for (let i = 0; i < 600 && !this.win(); i++) await wait(200);
    if (!this.win()) { log('FAILED no window'); return; }
    await wait(4000); log('ready ' + this.rect());
    for (const s of JSON.parse(GLib.getenv('STEPS') || '[]')) {
      const [x, y, w, h] = this.rect(); log(`${s[0]} ${s.slice(1)} from ${[x, y, w, h]}`);
      if (s[0] === 'wait') { await wait(s[1]); continue; }
      if (s[0] === 'edge') { const [, side, dx, dy, ms] = s; const px = side.includes('r') ? x + w + 1 : side.includes('l') ? x - 2 : x + w / 2, py = side.includes('b') ? y + h + 1 : side.includes('t') ? y - 2 : y + h / 2; await this.path(px, py, px + dx, py + dy, ms, true); }
      else if (s[0] === 'title') await this.path(x + 150, y + 12, x + 150 + s[1], y + 12 + s[2], s[3], true);
      else if (s[0] === 'drag') await this.path(x + s[1], y + s[2], x + s[3], y + s[4], s[5], true);
      else if (s[0] === 'wheel') { this.to(x + s[1], y + s[2]); await wait(300);
        for (let i = 0; i < Math.abs(s[3]); i++) { this.p.notify_discrete_scroll(GLib.get_monotonic_time(), s[3] > 0 ? Clutter.ScrollDirection.DOWN : Clutter.ScrollDirection.UP, Clutter.ScrollSource.WHEEL); await wait(s[4]); } }
      else if (s[0] === 'swipe') { this.to(x + s[1], y + s[2]); await wait(300);
        const ms = Math.max(8, s[4]), n = Math.max(1, Math.round(ms / 8)); let done = 0;
        for (let i = 1; i <= n; i++) { const to = s[3] * i / n, d = to - done; done = to; // (steady: the fingers still moving as they lift)
          this.p.notify_scroll_continuous(GLib.get_monotonic_time(), 0, d, Clutter.ScrollSource.FINGER, Clutter.ScrollFinishFlags.NONE); log(`swipe ${Math.round(done)}`); await wait(8); }
        if (s[4] === 0) await wait(300);
        this.p.notify_scroll_continuous(GLib.get_monotonic_time(), 0, 0, Clutter.ScrollSource.FINGER, Clutter.ScrollFinishFlags.VERTICAL); log('lift'); }
      else if (s[0] === 'sweep') await this.path(x + s[1], y + s[2], x + s[3], y + s[4], s[5], false, 'at');
      else if (s[0] === 'click') { let t; for (let i = 0; i < 150 && !t; i++) { t = global.get_window_actors().map(a => a.meta_window).find(q => (q.get_title() ?? '').includes(s[1])); if (!t) await wait(200); }
        if (!t) log('no window ' + s[1]); else { await wait(1500); const r = t.get_frame_rect(); this.to(r.x + (s[2] < 0 ? r.width + s[2] : s[2]), r.y + (s[3] < 0 ? r.height + s[3] : s[3])); await wait(300); this.btn(true); await wait(60); this.btn(false); } }
      // ['rclick', x, y] / ['hover', x, y]: in the window, a right click / the pointer resting there
      else if (s[0] === 'rclick' || s[0] === 'hover') { this.to(x + s[1], y + s[2]); await wait(400); if (s[0] === 'rclick') { this.btn(true, Clutter.BUTTON_SECONDARY); await wait(60); this.btn(false, Clutter.BUTTON_SECONDARY); } }
      else if (s[0] === 'button') { this.to(x + w - s[1], y + 15); await wait(400); this.btn(true); await wait(40); this.btn(false); }
      else if (s[0] === 'restorer') { // for s[1] seconds, restore the window 1.5 s after it is minimized, as a click in the dock (an app can't un-minimize itself on Wayland)
        (async () => { for (let i = 0; i < s[1] * 2; i++) { const t = this.win(); if (t && t.minimized) { await wait(1500); t.unminimize(); t.activate(global.get_current_time()); } await wait(500); } })(); }
      else if (s[0] === 'shellmax') this.win().maximize(); else if (s[0] === 'shellunmax') this.win().unmaximize();
      else if (s[0] === 'place') this.win().move_resize_frame(true, ...s.slice(1));
      else if (s[0] === 'shot') { const f = Gio.File.new_for_path(s[1]).replace(null, false, 0, null); await new Promise(r => new Shell.Screenshot().screenshot(false, f, (o, q) => { try { o.screenshot_finish(q); } catch (e) { log('' + e); } f.close(null); r(); })); }
      await wait(s[0] === 'shot' ? 50 : 1500); log('after ' + (this.win() ? this.rect() : 'none') + ' pointer ' + global.get_pointer().slice(0, 2) + (Main.overview.visible ? ' overview' : ''));
    }
    log('end'); }
  enable() { Main.overview.hide(); Main.layoutManager.connect('startup-complete', () => Main.overview.hide());
    const backend = Clutter.get_default_backend?.() ?? global.stage.get_context().get_backend(); this.p = backend.get_default_seat().create_virtual_device(Clutter.InputDeviceType.POINTER_DEVICE); this.run().catch(e => log('FAILED ' + e + e.stack)); }
  disable() {} }
