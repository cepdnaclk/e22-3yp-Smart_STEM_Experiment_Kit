/* Real-kit layer. Adds, without changing the old pages:
   - a role screen (Teacher or Student) when no page is chosen
   - sensor check (green or red) and a mode badge
   - warnings when an experiment needs a sensor that is not connected
   - Start, Stop and Tare sent to the kit
   - a clear message and a Reconnect button if the kit goes offline during a run
   Plain words only. Nothing is stored in the browser. */
(function () {
  "use strict";
  const $ = (id) => document.getElementById(id);
  const KIT = (new URLSearchParams(location.search).get("kit") || "K01").trim();

  // Sensors each experiment needs (same ids as student.js).
  const NEEDS = {
    "Friction": ["HX711", "HC-SR04"], "Pendulum": ["MPU6050"], "Spring": ["HC-SR04", "HX711"],
    "Ohm's law": ["INA219"], "Heat change": ["DHT22"], "Light": ["BH1750", "INA219"],
  };
  const EXP_ID = { "Friction": "friction", "Pendulum": "pendulum", "Spring": "spring",
                   "Ohm's law": "ohm", "Heat change": "heat", "Light": "light" };
  const NAMES = { "DHT22": "Temperature sensor", "BH1750": "Light sensor", "HC-SR04": "Distance sensor",
                  "MPU6050": "Motion sensor", "HX711": "Force sensor", "INA219": "Voltage and current sensor" };

  async function get(path) {
    try { const r = await fetch(path); return r.ok ? await r.json() : null; } catch (e) { return null; }
  }
  async function send(kit, cmd, args) {
    try {
      const r = await fetch("/api/kits/" + encodeURIComponent(kit) + "/commands", {
        method: "POST", headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ cmd: cmd, args: args || {} }) });
      return r.ok;
    } catch (e) { return false; }
  }
  function el(tag, cls, text) {
    const e = document.createElement(tag); if (cls) e.className = cls; if (text) e.textContent = text; return e;
  }

  // ---------------------------------------------------------- role screen
  function roleScreen() {
    if (location.hash) return;
    const box = el("div", "role-screen");
    box.setAttribute("role", "dialog"); box.setAttribute("aria-label", "Choose your role");
    const card = el("div", "role-card");
    card.appendChild(el("h1", "", "Smart STEM Kit"));
    card.appendChild(el("p", "", "Who are you?"));
    const label = el("label", "", "Your kit number"); label.htmlFor = "role-kit";
    const input = el("input"); input.id = "role-kit"; input.value = "K01"; input.maxLength = 32;
    const stu = el("button", "btn btn-primary role-btn", "I am a student");
    const tea = el("button", "btn role-btn", "I am a teacher");
    stu.type = tea.type = "button";
    stu.onclick = () => { location.href = "/?kit=" + encodeURIComponent(input.value.trim() || "K01") + "#student"; };
    tea.onclick = () => { location.hash = "#teacher"; box.remove(); };
    [label, input, stu, tea].forEach((n) => card.appendChild(n));
    box.appendChild(card); document.body.appendChild(box); stu.focus();
  }

  // ---------------------------------------------------------- sensor chips
  function chips(sensors, needed) {
    const row = el("div", "kit-chips");
    const names = needed || Object.keys(sensors);
    names.forEach((n) => {
      const s = sensors[n]; const ok = s && s.state === "ok";
      const c = el("span", "kit-chip " + (ok ? "kit-ok" : "kit-bad"),
        (ok ? "\u2714 " : "\u2716 ") + (NAMES[n] || n));
      c.title = s ? s.text : "Not connected. Check the cable.";
      row.appendChild(c);
    });
    return row;
  }

  // ------------------------------------------------------------- student
  let sensors = {}, kitOnline = null, currentTitle = "";

  function studentBar() {
    const home = $("s-home"); if (!home) return null;
    const bar = el("div", "kit-bar"); bar.id = "kit-student-bar"; bar.setAttribute("aria-live", "polite");
    home.insertBefore(bar, $("s-grid"));
    return bar;
  }

  function paintStudent() {
    const bar = $("kit-student-bar"); if (!bar) return;
    bar.innerHTML = "";
    const names = Object.keys(sensors);
    if (!names.length) { bar.appendChild(el("p", "kit-note", "Waiting for the kit to say hello...")); }
    else bar.appendChild(chips(sensors));
    document.querySelectorAll(".s-exp-btn").forEach((b) => {
      const title = (b.querySelector(".s-exp-name") || {}).textContent;
      const old = b.querySelector(".kit-warn"); if (old) old.remove();
      const missing = (NEEDS[title] || []).filter((n) => names.length && !(sensors[n] && sensors[n].state === "ok"));
      if (missing.length) b.appendChild(el("span", "kit-warn",
        "\u26A0 " + (NAMES[missing[0]] || missing[0]) + " not connected. Check the cable."));
    });
  }

  function lostBanner(show) {
    let b = $("kit-lost");
    if (!show) { if (b) b.remove(); return; }
    if (b) return;
    b = el("div", "kit-lost"); b.id = "kit-lost"; b.setAttribute("role", "alert");
    b.appendChild(el("span", "", "The kit lost connection. The data you collected is kept."));
    const r = el("button", "btn btn-small", "Reconnect"); r.type = "button";
    r.onclick = async () => { r.disabled = true; await send(KIT, "ping"); setTimeout(() => (r.disabled = false), 3000); };
    b.appendChild(r);
    const host = $("s-exp") || document.body; host.insertBefore(b, host.firstChild);
  }

  function studentButtons() {
    const start = $("s-start"), stop = $("s-stop"); if (!start) return;
    const title = $("s-title");
    start.addEventListener("click", () => {
      currentTitle = title ? title.textContent : "";
      send(KIT, "start", { experiment: EXP_ID[currentTitle] || "", sensors: NEEDS[currentTitle] || [] });
    });
    stop.addEventListener("click", () => send(KIT, "stop"));
    const tare = el("button", "btn", "Tare (set force to zero)"); tare.type = "button"; tare.id = "kit-tare";
    tare.onclick = async () => { tare.disabled = true; await send(KIT, "tare"); setTimeout(() => (tare.disabled = false), 1500); };
    start.parentNode.insertBefore(tare, start.nextSibling);
    new MutationObserver(() => {
      const t = title ? title.textContent : "";
      tare.hidden = !(NEEDS[t] || []).includes("HX711");
    }).observe(title, { childList: true, characterData: true, subtree: true });
    tare.hidden = true;
  }

  async function pollStudent() {
    const s = await get("/api/kits/" + encodeURIComponent(KIT) + "/sensors"); if (s) sensors = s;
    const kits = await get("/api/kits");
    if (kits) {
      const me = kits.find((k) => k.kit_id === KIT);
      kitOnline = !!me && me.status !== "offline";
      const running = $("s-stop") && !$("s-stop").disabled;
      lostBanner(running && !kitOnline);
    }
    paintStudent();
  }

  // ------------------------------------------------------------- teacher
  async function pollTeacher(panel) {
    const [cfg, st] = await Promise.all([get("/api/config"), get("/api/kit-status")]);
    panel.innerHTML = "";
    const head = el("h2", "", "Kit check");
    if (cfg) head.appendChild(el("span", "kit-mode", cfg.mode === "real" ? "Real kits" : "Practice kits (simulator)"));
    panel.appendChild(head);
    const ids = st ? Object.keys(st) : [];
    if (!ids.length) { panel.appendChild(el("p", "muted", "No kit has said hello yet. Switch the kit on and wait a few seconds.")); return; }
    ids.forEach((id) => {
      const row = el("div", "kit-row");
      const b = st[id].battery;
      row.appendChild(el("strong", "", id + (b ? "  (battery " + Number(b).toFixed(2) + " V)" : "")));
      row.appendChild(chips(st[id].sensors));
      const tare = el("button", "btn btn-small", "Tare"); tare.type = "button";
      tare.onclick = () => send(id, "tare");
      const mass = el("input"); mass.type = "number"; mass.min = "1"; mass.placeholder = "Known mass (g)";
      mass.setAttribute("aria-label", "Known mass in grams for " + id);
      const cal = el("button", "btn btn-small", "Calibrate force sensor"); cal.type = "button";
      cal.onclick = () => { const g = parseFloat(mass.value); if (g > 0) send(id, "calibrate", { mass_g: g }); };
      [tare, mass, cal].forEach((n) => row.appendChild(n));
      panel.appendChild(row);
    });
  }

  function teacherPanel() {
    const wrap = document.querySelector("#teacher-view .t-wrap"); if (!wrap) return;
    const panel = el("section", "panel kit-panel"); panel.setAttribute("aria-label", "Kit check");
    wrap.insertBefore(panel, wrap.firstChild);
    // Do not redraw while the teacher is typing a mass.
    const tick = () => { if (!panel.contains(document.activeElement)) pollTeacher(panel); };
    tick(); setInterval(tick, 3000);
  }

  // ---------------------------------------------------------------- start
  roleScreen();
  studentBar(); studentButtons(); teacherPanel();
  pollStudent(); setInterval(pollStudent, 3000);
})();
