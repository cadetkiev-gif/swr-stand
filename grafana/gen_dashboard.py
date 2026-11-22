#!/usr/bin/env python3
"""Генератор дашборда Grafana для стенда SWR -> swr-dashboard.json (імпорт: Dashboards -> New -> Import)."""
import json

DS = {"type": "prometheus", "uid": "${ds}"}
SEL = 'experiment=~"$experiment"'
_id = [0]
def nid():
    _id[0] += 1; return _id[0]

def target(expr, legend, ref="A", instant=False, fmt=None):
    t = {"datasource": DS, "expr": expr, "legendFormat": legend, "refId": ref}
    if instant: t.update({"instant": True, "range": False})
    if fmt: t["format"] = fmt
    return t

def ts(title, x, y, w, h, targets, unit=None, desc=None, minv=None, maxv=None, stack=False):
    d = {"defaults": {"custom": {"lineWidth": 1, "fillOpacity": 0, "spanNulls": 60000 * 2, "showPoints": "never"}}, "overrides": []}
    if unit: d["defaults"]["unit"] = unit
    if minv is not None: d["defaults"]["min"] = minv
    if maxv is not None: d["defaults"]["max"] = maxv
    if stack: d["defaults"]["custom"].update({"stacking": {"mode": "normal"}, "fillOpacity": 30})
    p = {"id": nid(), "type": "timeseries", "title": title, "datasource": DS, "gridPos": {"x": x, "y": y, "w": w, "h": h},
         "targets": targets, "fieldConfig": d,
         "options": {"legend": {"displayMode": "list", "placement": "bottom"}, "tooltip": {"mode": "multi", "sort": "none"}}}
    if desc: p["description"] = desc
    return p

def stat(title, x, y, w, h, expr, unit=None, decimals=None, desc=None, thresholds=None):
    fc = {"defaults": {}, "overrides": []}
    if unit: fc["defaults"]["unit"] = unit
    if decimals is not None: fc["defaults"]["decimals"] = decimals
    # без явних порогів — нейтральний колір (за замовчуванням Grafana фарбує в червоне вище 80)
    fc["defaults"]["thresholds"] = {"mode": "absolute", "steps": thresholds or [{"color": "text", "value": None}]}
    p = {"id": nid(), "type": "stat", "title": title, "datasource": DS, "gridPos": {"x": x, "y": y, "w": w, "h": h},
         "targets": [target(expr, "", instant=False)], "fieldConfig": fc,
         "options": {"reduceOptions": {"calcs": ["lastNotNull"], "fields": "", "values": False}, "colorMode": "value", "graphMode": "area", "textMode": "auto"}}
    if desc: p["description"] = desc
    return p

def row(title, y):
    return {"id": nid(), "type": "row", "title": title, "collapsed": False, "gridPos": {"x": 0, "y": y, "w": 24, "h": 1}, "panels": []}

def last(m): return 'last_over_time(%s{%s}[$__range])' % (m, SEL)

panels = []
y = 0
panels.append(row("Стан", y)); y += 1
panels.append(stat("Стан стенда", 0, y, 3, 4, 'max by () (swr_state{%s})' % SEL, desc="0=idle 1=run 2=cooldown 3=fault",
    thresholds=[{"color": "text", "value": None}, {"color": "green", "value": 1}, {"color": "orange", "value": 2}, {"color": "red", "value": 3}]))
panels[-1]["fieldConfig"]["defaults"]["mappings"] = [{"type": "value", "options": {
    "0": {"text": "IDLE"}, "1": {"text": "RUN"}, "2": {"text": "COOLDOWN"}, "3": {"text": "FAULT"}}}]
panels.append(stat("Код аварії", 3, y, 2, 4, 'max by () (swr_fault{%s})' % SEL, desc="0 = немає. 1 перегрів гарячої, 2 перегрів холодної, 3/4 втрата датчика, 5 рівень, 6 термопредохранитель, 7 watchdog, 8 runaway",
    thresholds=[{"color": "green", "value": None}, {"color": "red", "value": 1}]))
panels.append(stat("Час експерименту", 5, y, 4, 4, 'max by () (swr_elapsed_s{%s})' % SEL, unit="dthms",
    desc="Секундомір: час від старту експерименту (RUN + COOLDOWN), чч:мм:сс. Для кількох обраних експериментів показано найбільше значення."))
panels.append(stat("Гаряча плита (середня)", 9, y, 3, 4, 'avg({__name__=~"swr_t_hot[1-5]", %s})' % SEL, unit="celsius", decimals=1))
panels.append(stat("Холодна плита (середня)", 12, y, 3, 4, 'avg({__name__=~"swr_t_cold[1-5]", %s})' % SEL, unit="celsius", decimals=1))
panels.append(stat("Коеф. концентрування", 15, y, 3, 4, 'max by () (swr_cf{%s})' % SEL, unit="suffix:×", decimals=2))
panels.append(stat("Випарено", 18, y, 3, 4, 'max by () (swr_evap_frac{%s})' % SEL, unit="percentunit", decimals=1))
panels.append(stat("Питома енергія", 21, y, 3, 4, 'max by () (swr_spec_kwh_per_kg{%s})' % SEL, unit="suffix: кВт·год/кг", decimals=2))
y += 4

panels.append(row("Температури", y)); y += 1
panels.append(ts("Гаряча плита, 5 точок", 0, y, 12, 9, [target('swr_t_hot%d{%s}' % (i, SEL), 'гаряча %d · {{experiment}}' % i, chr(64 + i)) for i in range(1, 6)], unit="celsius"))
panels.append(ts("Холодна плита, 5 точок", 12, y, 12, 9, [target('swr_t_cold%d{%s}' % (i, SEL), 'холодна %d · {{experiment}}' % i, chr(64 + i)) for i in range(1, 6)], unit="celsius"))
y += 9
panels.append(ts("Температура подачі та повітря", 0, y, 12, 7, [target('swr_t_feed{%s}' % SEL, 'подача · {{experiment}}', "A"), target('swr_t_air{%s}' % SEL, 'повітря · {{experiment}}', "B")], unit="celsius"))
panels.append(ts("Керування: нагрів і насос подачі", 12, y, 12, 7, [target('swr_heater_duty{%s}' % SEL, 'нагрів · {{experiment}}', "A"), target('swr_feed_pct{%s} / 100' % SEL, 'насос подачі · {{experiment}}', "B")], unit="percentunit", minv=0, maxv=1))
y += 7

panels.append(row("Маси та розхід", y)); y += 1
panels.append(ts("Покази ваг", 0, y, 12, 8, [target('swr_m_feed_kg{%s}' % SEL, 'подача · {{experiment}}', "A"), target('swr_m_dist_kg{%s}' % SEL, 'дистилят · {{experiment}}', "B"), target('swr_m_conc_kg{%s}' % SEL, 'концентрат · {{experiment}}', "C")], unit="kg",
    desc="Сирі покази. Стрибки = долив/злив ємностей."))
panels.append(ts("Накопичені маси (з урахуванням доливів)", 12, y, 12, 8, [target('swr_feed_used_kg{%s}' % SEL, 'подача використано · {{experiment}}', "A"), target('swr_dist_kg{%s}' % SEL, 'дистилят · {{experiment}}', "B"), target('swr_conc_kg{%s}' % SEL, 'концентрат · {{experiment}}', "C")], unit="kg"))
y += 8
panels.append(ts("Розхід подачі, г/хв", 0, y, 8, 7, [target('deriv(swr_feed_used_kg{%s}[5m]) * 1000 * 60' % SEL, 'подача · {{experiment}}', "A")], unit="suffix: г/хв", desc="Похідна накопиченої маси подачі за 5 хв."))
panels.append(ts("Продуктивність: дистилят, г/хв", 8, y, 8, 7, [target('deriv(swr_dist_kg{%s}[5m]) * 1000 * 60' % SEL, 'дистилят · {{experiment}}', "A")], unit="suffix: г/хв"))
panels.append(ts("Коефіцієнт концентрування і частка випарювання", 16, y, 8, 7, [target('swr_cf{%s}' % SEL, 'CF · {{experiment}}', "A"), target('swr_evap_frac{%s} * 10' % SEL, 'випарено ×10 · {{experiment}}', "B")],
    desc="Випарено показано у масштабі ×10 (0,9 → 9), щоб поміститись на одній осі з CF."))
y += 7
panels.append(ts("Баланс мас (залишок у касеті)", 0, y, 12, 6, [target('swr_mass_bal_kg{%s}' % SEL, '{{experiment}}', "A")], unit="kg", desc="подача − (дистилят + концентрат). Має повільно рости і потім стабілізуватись; різкі стрибки — подивитись доливи/зливи."))
panels.append(ts("Провідність дистиляту", 12, y, 12, 6, [target('swr_cond_us_cm{%s}' % SEL, '{{experiment}}', "A")], unit="suffix: мкСм/см", desc="Скориговано до 25 °C за температурою повітря."))
y += 6

panels.append(row("Електроенергія", y)); y += 1
panels.append(ts("Потужність, Вт (стеком)", 0, y, 12, 8, [
    target('swr_p_heater_w{%s}' % SEL, 'нагрів', "A"), target('swr_p_feedpump_w{%s}' % SEL, 'насос подачі', "B"), target('swr_p_coolpump_w{%s}' % SEL, 'насос охолодж.', "C"),
    target('swr_p_fan_w{%s}' % SEL, 'вентилятор', "D"), target('swr_p_board_w{%s}' % SEL, 'плата', "E")], unit="watt", stack=True))
panels.append(ts("Енергія, кВт·год", 12, y, 12, 8, [target('swr_e_heater_kwh{%s}' % SEL, 'нагрів · {{experiment}}', "A"), target('swr_e_dc_kwh{%s}' % SEL, 'DC (насоси, вентилятор, плата) · {{experiment}}', "B"), target('swr_e_total_kwh{%s}' % SEL, 'разом · {{experiment}}', "C")], unit="kwatth"))
y += 8
panels.append(ts("Питома енергія, кВт·год/кг дистиляту", 0, y, 12, 6, [target('swr_spec_kwh_per_kg{%s}' % SEL, '{{experiment}}', "A")], unit="suffix: кВт·год/кг"))
y += 6

panels.append(row("Порівняння експериментів", y)); y += 1
cmp_defs = [("A", 'max by (experiment, cassette, water) (%s)' % last('swr_cf'), "CF"),
            ("B", 'max by (experiment) (%s)' % last('swr_evap_frac'), "Випарено"),
            ("C", 'max by (experiment) (%s)' % last('swr_feed_used_kg'), "Подача, кг"),
            ("D", 'max by (experiment) (%s)' % last('swr_dist_kg'), "Дистилят, кг"),
            ("E", 'max by (experiment) (%s)' % last('swr_conc_kg'), "Концентрат, кг"),
            ("F", 'max by (experiment) (%s)' % last('swr_e_total_kwh'), "Енергія, кВт·год"),
            ("G", 'max by (experiment) (%s)' % last('swr_spec_kwh_per_kg'), "Питома, кВт·год/кг"),
            ("H", 'max by (experiment) (%s)' % last('swr_cond_us_cm'), "Провідність, мкСм/см")]
rename = {"Value #%s" % r: n for r, _, n in cmp_defs}
exclude = {"Time %d" % i: True for i in range(1, 9)}; exclude["Time"] = True
panels.append({"id": nid(), "type": "table", "title": "Підсумки за обраний період (останні значення кожного експерименту)", "datasource": DS,
    "gridPos": {"x": 0, "y": y, "w": 24, "h": 9},
    "targets": [target(e, "", r, instant=True, fmt="table") for r, e, _ in cmp_defs],
    "transformations": [{"id": "joinByField", "options": {"byField": "experiment", "mode": "outer"}},
                        {"id": "organize", "options": {"excludeByName": exclude, "renameByName": rename}}],
    "fieldConfig": {"defaults": {"decimals": 2}, "overrides": [
        {"matcher": {"id": "byName", "options": "Випарено"}, "properties": [{"id": "unit", "value": "percentunit"}]}]},
    "options": {"showHeader": True, "sortBy": [{"displayName": "experiment", "desc": True}]}})
y += 9

dash = {
    "title": "Стенд SWR: випарна касета", "uid": "swr-stand", "schemaVersion": 39, "version": 1, "editable": True,
    "timezone": "browser", "refresh": "30s", "time": {"from": "now-6h", "to": "now"},
    "tags": ["swr", "esp32"], "graphTooltip": 1,
    "templating": {"list": [
        {"name": "ds", "label": "Джерело даних", "type": "datasource", "query": "prometheus", "current": {}, "hide": 0},
        {"name": "experiment", "label": "Експеримент", "type": "query", "datasource": DS,
         "query": {"query": "label_values(swr_state, experiment)", "refId": "q"}, "definition": "label_values(swr_state, experiment)",
         "multi": True, "includeAll": True, "allValue": ".+", "refresh": 2, "sort": 2, "current": {"selected": True, "text": "All", "value": "$__all"}}]},
    "annotations": {"list": []}, "panels": panels,
}
json.dump(dash, open("swr-dashboard.json", "w"), ensure_ascii=False, indent=1)
print("panels:", len(panels))
