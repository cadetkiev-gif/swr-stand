#!/usr/bin/env python3
"""Симулятор експерименту: відправляє демо-дані в Grafana Cloud з тими ж іменами метрик, що й прошивка.
Призначення: перевірити дашборд без заліза. Дані йдуть з тегом experiment=demo_sim.
Токен береться з include/secrets.h (на вашому комп'ютері), у чат його надсилати не треба.

Запуск (Windows, Python від PlatformIO):
  C:\\Users\\<ім'я>\\.platformio\\penv\\Scripts\\python.exe tools\\send_demo.py
Параметри: --backfill 30 (хвилин історії одразу), --live 15 (хвилин відправки в реальному часі), --exp demo_sim
"""
import argparse, base64, math, os, random, re, sys, time, urllib.request, urllib.error

def load_secrets(path):
    txt = open(path, encoding="utf-8").read()
    out = {}
    for k in ("GC_URL", "GC_USER", "GC_TOKEN"):
        m = re.search(r'#define\s+%s\s+"([^"]*)"' % k, txt)
        out[k] = m.group(1) if m else ""
    return out

def esc(s):
    return s.replace("\\", "\\\\").replace(",", "\\,").replace("=", "\\=").replace(" ", "\\ ")

class Sim:
    """Спрощена модель стенда (не прошивка!): прогрів, подача, дистилят, концентрат, потужності."""
    def __init__(self):
        self.t = 0.0                   # с
        self.hot = 25.0; self.cold = 25.0; self.heater_u = 0.0
        self.feed_mass = 20.0; self.dist_mass = 0.5; self.conc_mass = 0.1
        self.feed_used = 0.0; self.dist = 0.0; self.conc = 0.0
        self.e_heater = 0.0; self.e_dc = 0.0
        self.rng = random.Random(42)

    def step(self, dt=15.0):
        r = self.rng
        # нагрів: ПІ-подібне наближення до 98 °C
        err = 98.0 - self.hot
        self.heater_u = max(0.0, min(1.0, 0.1 * err + (0.35 if self.hot > 90 else 0)))
        p_heater = self.heater_u * 1000.0 * (1 + r.uniform(-0.01, 0.01))
        loss = 12.0 * (self.hot - 25.0)
        self.hot += dt * (p_heater - loss) / 6000.0
        self.cold += dt * ((6.0 + 0.1 * max(0, self.hot - 60)) * 6 - (8.0 + 0.5 * 75) * (self.cold - 25.0)) / 5000.0 * 0.5 + r.uniform(-0.02, 0.02)
        self.cold = max(25.0, min(self.cold, 36.0)) if self.hot > 60 else self.cold
        feeding = self.hot >= 90
        feed_gpm = 55.0 if feeding else 0.0
        used = feed_gpm * dt / 60.0 / 1000.0                     # кг
        evap = 0.82
        self.feed_used += used
        self.feed_mass -= used
        dist_inc = used * evap * (0.95 if self.t < 900 else 1.0)  # дистилят з невеликою затримкою
        self.dist += dist_inc; self.dist_mass += dist_inc
        conc_inc = used * (1 - evap) * 0.97
        self.conc += conc_inc; self.conc_mass += conc_inc
        p_feed = 3.0 if feeding else 0.0; p_cool = 4.0 + 2.5 * min(1, max(0, (self.hot - 60) / 40)); p_fan = 1.5 + 1.2 * min(1, max(0, (self.hot - 60) / 40)); p_board = 1.1
        self.e_heater += p_heater * dt / 3.6e6
        self.e_dc += (p_feed + p_cool + p_fan + p_board) * dt / 3.6e6
        self.t += dt
        spread = [-0.6, -0.2, 0.0, 0.3, 0.7]
        f = {}
        for i in range(5):
            f["t_hot%d" % (i + 1)] = self.hot + spread[i] + r.uniform(-0.15, 0.15)
            f["t_cold%d" % (i + 1)] = self.cold + spread[i] * 0.3 + r.uniform(-0.1, 0.1)
        f.update({"t_feed": 22.0 + r.uniform(-0.2, 0.2), "t_air": 24.0 + r.uniform(-0.1, 0.1),
                  "m_feed_kg": self.feed_mass, "m_dist_kg": self.dist_mass, "m_conc_kg": self.conc_mass,
                  "p_heater_w": p_heater, "p_feedpump_w": p_feed, "p_coolpump_w": p_cool, "p_fan_w": p_fan, "p_board_w": p_board,
                  "cond_us_cm": 8.0 + 4 * math.sin(self.t / 600) + r.uniform(-0.5, 0.5),
                  "heater_duty": self.heater_u, "feed_pct": 60.0 if feeding else 0.0})
        e_tot = self.e_heater + self.e_dc
        f.update({"feed_used_kg": self.feed_used, "dist_kg": self.dist, "conc_kg": self.conc})
        if self.feed_used > 1e-6:
            f["evap_frac"] = self.dist / self.feed_used
        if self.conc > 1e-6:
            f["cf"] = self.feed_used / self.conc
        f["mass_bal_kg"] = self.feed_used - (self.dist + self.conc)
        f.update({"e_heater_kwh": self.e_heater, "e_dc_kwh": self.e_dc, "e_total_kwh": e_tot})
        if self.dist > 1e-6:
            f["spec_kwh_per_kg"] = e_tot / self.dist
        f.update({"refill_events": 0.0, "elapsed_s": self.t, "state": 1.0, "fault": 0.0})
        return f

def line(exp, cassette, water, fields, ts_s):
    fs = ",".join("%s=%.6g" % (k, v) for k, v in fields.items())
    return "swr,experiment=%s,cassette=%s,water=%s %s %d000000000" % (esc(exp), esc(cassette), esc(water), fs, ts_s)

def post(url, user, token, body):
    req = urllib.request.Request(url, data=body.encode("utf-8"), method="POST")
    req.add_header("Content-Type", "text/plain")
    req.add_header("Authorization", "Basic " + base64.b64encode(("%s:%s" % (user, token)).encode()).decode())
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            return r.status
    except urllib.error.HTTPError as e:
        return e.code
    except Exception as e:
        print("помилка мережі:", e); return -1

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--secrets", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "include", "secrets.h"))
    ap.add_argument("--url"); ap.add_argument("--exp", default="demo_sim")
    ap.add_argument("--backfill", type=float, default=30.0, help="хвилин історії, відправляється одразу")
    ap.add_argument("--live", type=float, default=15.0, help="хвилин відправки в реальному часі (0 = без)")
    a = ap.parse_args()
    s = load_secrets(a.secrets)
    url = a.url or s["GC_URL"]
    if not url or not s["GC_USER"] or not s["GC_TOKEN"]:
        sys.exit("У secrets.h порожні GC_URL/GC_USER/GC_TOKEN")
    cass, water = "5 камер demo", "NaCl 3 г/л demo"
    sim = Sim()
    now = int(time.time())
    n_back = int(a.backfill * 60 / 15)
    lines = []
    for i in range(n_back):
        ts = now - (n_back - i) * 15
        lines.append(line(a.exp, cass, water, sim.step(), ts))
    ok = 0
    for i in range(0, len(lines), 100):                          # хронологічно, пакетами по 100
        code = post(url, s["GC_USER"], s["GC_TOKEN"], "\n".join(lines[i:i + 100]) + "\n")
        print("backfill %d-%d: HTTP %s" % (i, min(i + 100, len(lines)), code))
        ok += code in (200, 204)
    if a.live > 0:
        print("live: кожні 15 с, %.0f хв (Ctrl+C щоб зупинити)" % a.live)
        end = time.time() + a.live * 60
        while time.time() < end:
            time.sleep(15)
            code = post(url, s["GC_USER"], s["GC_TOKEN"], line(a.exp, cass, water, sim.step(), int(time.time())) + "\n")
            print(time.strftime("%H:%M:%S"), "HTTP", code)
    print("готово")

if __name__ == "__main__":
    main()
