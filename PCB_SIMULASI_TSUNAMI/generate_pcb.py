import json
import math
import os
import zipfile
from collections import defaultdict, deque

OUT_DIR = os.path.dirname(os.path.abspath(__file__))

BOARD_W = 100.0  # mm
BOARD_H = 85.0   # mm

POWER_NETS = {"GND", "5V", "3V3", "+12V", "V_VIBE", "VIBE_DRAIN"}

def trace_width(net):
    return 0.70 if net in POWER_NETS else 0.35

# ============================================================
# 1. COMPONENTS & PADS (x, y in mm, bottom-left origin)
# ============================================================
components = []
pads = []
holes = []

def add_comp(ref, value, desc, x, y, pins, pkg="Header"):
    components.append({
        "ref": ref, "value": value, "desc": desc, "x": x, "y": y, "pkg": pkg
    })
    for idx, (pin_name, px, py, net, dia, drill, shape) in enumerate(pins, 1):
        pads.append({
            "comp": ref,
            "pin": str(idx),
            "pin_name": pin_name,
            "x": round(px, 3),
            "y": round(py, 3),
            "dia": dia,
            "drill": drill,
            "shape": shape if idx > 1 else "rect",
            "net": net,
        })

# 4x M3 mounting holes
for hx, hy in [(4.0, 4.0), (96.0, 4.0), (96.0, 81.0), (4.0, 81.0)]:
    holes.append({"x": hx, "y": hy, "dia": 3.2})

# ESP32 DevKit V1 30-pin (1.0 inch = 25.4 mm row spacing, 2.54 mm pitch)
esp_l_nets = [
    ("EN", ""), ("VP", ""), ("VN", ""), ("D34", ""), ("D35", ""),
    ("D32", "HOME_SIG"), ("D33", "VIBE_PWM"), ("D25", "MOTOR_LPWM"),
    ("D26", "MOTOR_RPWM"), ("D27", "PB_RESET"), ("D14", "PB_BESAR"),
    ("D12", "PB_SEDANG"), ("D13", "PB_KECIL"), ("GND", "GND"), ("VIN", "5V")
]
esp_r_nets = [
    ("D23", "TOP_SIG"), ("D22", "I2C_SCL"), ("TX0", ""), ("RX0", ""),
    ("D21", "I2C_SDA"), ("D19", "TRIG"), ("D18", "ECHO_3V3"), ("D5", "BUZZ_SIG"),
    ("TX2", ""), ("RX2", ""), ("D4", ""), ("D2", ""),
    ("D15", ""), ("GND", "GND"), ("3V3", "3V3")
]
add_comp(
    "U1_L", "ESP32_30P_L", "ESP32 Header Kiri 1x15 (USB di Atas)", 37.3, 56.22,
    [(name, 37.3, 74.0 - i * 2.54, net, 1.7, 1.0, "round") for i, (name, net) in enumerate(esp_l_nets)],
    pkg="Female_Header_1x15_2.54mm"
)
add_comp(
    "U1_R", "ESP32_30P_R", "ESP32 Header Kanan 1x15 (USB di Atas)", 62.7, 56.22,
    [(name, 62.7, 74.0 - i * 2.54, net, 1.7, 1.0, "round") for i, (name, net) in enumerate(esp_r_nets)],
    pkg="Female_Header_1x15_2.54mm"
)

# Left Side Connectors & Vibe MOSFET Driver
add_comp(
    "J_HOME", "JST-XH 3P", "Sensor Batas Bawah HOME (3V3, GND, GPIO32)", 8.0, 71.46,
    [
        ("3V3", 8.0, 74.00, "3V3", 1.8, 1.0, "round"),
        ("GND", 8.0, 71.46, "GND", 1.8, 1.0, "round"),
        ("SIG", 8.0, 68.92, "HOME_SIG", 1.8, 1.0, "round"),
    ],
    pkg="JST_XH_3P"
)
add_comp(
    "R1", "220R", "Resistor Gate MOSFET", 28.0, 62.57,
    [
        ("1", 28.0, 58.76, "VIBE_PWM", 1.7, 0.9, "round"),
        ("2", 28.0, 66.38, "VIBE_GATE", 1.7, 0.9, "round"),
    ],
    pkg="R_Axial_7.62mm"
)
add_comp(
    "R2", "10k", "Resistor Pull-Down Gate MOSFET", 24.0, 70.19,
    [
        ("1", 24.0, 66.38, "VIBE_GATE", 1.7, 0.9, "round"),
        ("2", 24.0, 74.00, "GND", 1.7, 0.9, "round"),
    ],
    pkg="R_Axial_7.62mm"
)
add_comp(
    "Q1", "IRLZ44N", "MOSFET Logic-Level Motor Getar (G-D-S)", 18.0, 63.84,
    [
        ("G", 18.0, 66.38, "VIBE_GATE", 1.8, 1.0, "round"),
        ("D", 18.0, 63.84, "VIBE_DRAIN", 1.8, 1.0, "round"),
        ("S", 18.0, 61.30, "GND", 1.8, 1.0, "round"),
    ],
    pkg="TO220_3P"
)
add_comp(
    "D1", "1N4007", "Dioda Flyback Motor Getar", 14.0, 60.03,
    [
        ("A", 14.0, 63.84, "VIBE_DRAIN", 1.8, 1.0, "round"),
        ("K", 14.0, 56.22, "V_VIBE", 1.8, 1.0, "round"),
    ],
    pkg="DO41_7.62mm"
)
add_comp(
    "J_VIBE", "TERM 2P", "Terminal Motor Getar (VIBE-, VIBE+)", 8.0, 59.46,
    [
        ("V-", 8.0, 62.00, "VIBE_DRAIN", 2.4, 1.3, "round"),
        ("V+", 8.0, 56.92, "V_VIBE", 2.4, 1.3, "round"),
    ],
    pkg="Terminal_5.08mm_2P"
)
add_comp(
    "JP_VIBE", "HDR 3P", "Pilih Tegangan Motor Getar (5V - COM - 12V)", 16.54, 51.50,
    [
        ("5V",  14.00, 51.50, "5V", 1.7, 1.0, "round"),
        ("COM", 16.54, 51.50, "V_VIBE", 1.7, 1.0, "round"),
        ("12V", 19.08, 51.50, "+12V", 1.7, 1.0, "round"),
    ],
    pkg="Header_3P_2.54mm"
)
add_comp(
    "J_BTS7960", "JST-XH 6P", "Driver Motor BTS7960 (RPWM, LPWM, REN, LEN, 5V, GND)", 8.0, 40.65,
    [
        ("RPWM", 8.0, 47.00, "MOTOR_RPWM", 1.8, 1.0, "round"),
        ("LPWM", 8.0, 44.46, "MOTOR_LPWM", 1.8, 1.0, "round"),
        ("R_EN", 8.0, 41.92, "3V3", 1.8, 1.0, "round"),
        ("L_EN", 8.0, 39.38, "3V3", 1.8, 1.0, "round"),
        ("VCC",  8.0, 36.84, "5V", 1.8, 1.0, "round"),
        ("GND",  8.0, 34.30, "GND", 1.8, 1.0, "round"),
    ],
    pkg="JST_XH_6P"
)

# Power Section (Bottom-Left)
add_comp(
    "J_PWR_IN", "TERM 2P", "Input Adaptor / SMPS 12V", 11.54, 10.0,
    [
        ("GND",  9.00, 10.0, "GND", 2.4, 1.3, "round"),
        ("+12V", 14.08, 10.0, "+12V", 2.4, 1.3, "round"),
    ],
    pkg="Terminal_5.08mm_2P"
)
add_comp(
    "J_BUCK_IN", "HDR 2P", "Ke IN Modul Step-Down LM2596/MP1584 (12V, GND)", 11.27, 23.0,
    [
        ("IN+", 10.00, 23.0, "+12V", 1.8, 1.0, "round"),
        ("IN-", 12.54, 23.0, "GND", 1.8, 1.0, "round"),
    ],
    pkg="Header_2P_2.54mm"
)
add_comp(
    "J_BUCK_OUT", "HDR 2P", "Dari OUT Modul Step-Down 5V (5V, GND)", 26.27, 23.0,
    [
        ("OUT+", 25.00, 23.0, "5V", 1.8, 1.0, "round"),
        ("OUT-", 27.54, 23.0, "GND", 1.8, 1.0, "round"),
    ],
    pkg="Header_2P_2.54mm"
)
add_comp(
    "C1", "470uF 16V", "Kapasitor Filter Elco 5V", 26.25, 14.0,
    [
        ("+", 25.00, 14.0, "5V", 1.8, 0.9, "round"),
        ("-", 27.50, 14.0, "GND", 1.8, 0.9, "round"),
    ],
    pkg="Cap_Radial_2.5mm"
)
add_comp(
    "C2", "100nF", "Kapasitor Keramik Decoupling 5V", 34.54, 14.0,
    [
        ("1", 32.00, 14.0, "5V", 1.7, 0.9, "round"),
        ("2", 37.08, 14.0, "GND", 1.7, 0.9, "round"),
    ],
    pkg="Cap_Ceramic_5.08mm"
)

# 4x Push Button Sockets along bottom
add_comp(
    "J_PB1_KECIL", "JST-XH 2P", "Tombol Mode KECIL (GPIO13, GND)", 44.27, 10.0,
    [("SIG", 43.00, 10.0, "PB_KECIL", 1.8, 1.0, "round"), ("GND", 45.54, 10.0, "GND", 1.8, 1.0, "round")],
    pkg="JST_XH_2P"
)
add_comp(
    "J_PB2_SEDANG", "JST-XH 2P", "Tombol Mode SEDANG (GPIO12, GND)", 53.27, 10.0,
    [("SIG", 52.00, 10.0, "PB_SEDANG", 1.8, 1.0, "round"), ("GND", 54.54, 10.0, "GND", 1.8, 1.0, "round")],
    pkg="JST_XH_2P"
)
add_comp(
    "J_PB3_BESAR", "JST-XH 2P", "Tombol Mode BESAR (GPIO14, GND)", 62.27, 10.0,
    [("SIG", 61.00, 10.0, "PB_BESAR", 1.8, 1.0, "round"), ("GND", 63.54, 10.0, "GND", 1.8, 1.0, "round")],
    pkg="JST_XH_2P"
)
add_comp(
    "J_PB4_RESET", "JST-XH 2P", "Tombol RESET / Homing (GPIO27, GND)", 71.27, 10.0,
    [("SIG", 70.00, 10.0, "PB_RESET", 1.8, 1.0, "round"), ("GND", 72.54, 10.0, "GND", 1.8, 1.0, "round")],
    pkg="JST_XH_2P"
)

# Right Side Sensors & Buzzer
add_comp(
    "J_TOP", "JST-XH 3P", "Sensor Batas Atas TOP (3V3, GND, GPIO23)", 92.0, 71.46,
    [
        ("3V3", 92.0, 74.00, "3V3", 1.8, 1.0, "round"),
        ("GND", 92.0, 71.46, "GND", 1.8, 1.0, "round"),
        ("SIG", 92.0, 68.92, "TOP_SIG", 1.8, 1.0, "round"),
    ],
    pkg="JST_XH_3P"
)
add_comp(
    "J_LCD", "JST-XH 4P", "LCD 16x2 I2C (GND, 5V, SDA, SCL)", 92.0, 59.19,
    [
        ("GND", 92.0, 63.00, "GND", 1.8, 1.0, "round"),
        ("VCC", 92.0, 60.46, "5V", 1.8, 1.0, "round"),
        ("SDA", 92.0, 57.92, "I2C_SDA", 1.8, 1.0, "round"),
        ("SCL", 92.0, 55.38, "I2C_SCL", 1.8, 1.0, "round"),
    ],
    pkg="JST_XH_4P"
)
add_comp(
    "J_MPU6050", "JST-XH 4P", "Sensor Getar MPU6050 GY-521 (5V, GND, SCL, SDA)", 92.0, 45.19,
    [
        ("VCC", 92.0, 49.00, "5V", 1.8, 1.0, "round"),
        ("GND", 92.0, 46.46, "GND", 1.8, 1.0, "round"),
        ("SCL", 92.0, 43.92, "I2C_SCL", 1.8, 1.0, "round"),
        ("SDA", 92.0, 41.38, "I2C_SDA", 1.8, 1.0, "round"),
    ],
    pkg="JST_XH_4P"
)
add_comp(
    "J_HCSR04", "JST-XH 4P", "Ultrasonik HC-SR04 (5V, TRIG, ECHO, GND)", 92.0, 31.19,
    [
        ("VCC",  92.0, 35.00, "5V", 1.8, 1.0, "round"),
        ("TRIG", 92.0, 32.46, "TRIG", 1.8, 1.0, "round"),
        ("ECHO", 92.0, 29.92, "ECHO_5V", 1.8, 1.0, "round"),
        ("GND",  92.0, 27.38, "GND", 1.8, 1.0, "round"),
    ],
    pkg="JST_XH_4P"
)
add_comp(
    "R3", "1k", "Pembagi Tegangan ECHO Atas (1k Ohm)", 83.0, 33.73,
    [
        ("1", 83.0, 29.92, "ECHO_5V", 1.7, 0.9, "round"),
        ("2", 83.0, 37.54, "ECHO_3V3", 1.7, 0.9, "round"),
    ],
    pkg="R_Axial_7.62mm"
)
add_comp(
    "R4", "2k", "Pembagi Tegangan ECHO Bawah (2k / 2.2k Ohm)", 77.0, 33.73,
    [
        ("1", 77.0, 37.54, "ECHO_3V3", 1.7, 0.9, "round"),
        ("2", 77.0, 29.92, "GND", 1.7, 0.9, "round"),
    ],
    pkg="R_Axial_7.62mm"
)
add_comp(
    "R5", "1k", "Resistor Basis Transistor Buzzer", 77.81, 22.0,
    [
        ("1", 74.00, 22.0, "BUZZ_SIG", 1.7, 0.9, "round"),
        ("2", 81.62, 22.0, "BUZZ_BASE", 1.7, 0.9, "round"),
    ],
    pkg="R_Axial_7.62mm"
)
add_comp(
    "Q2", "2N2222 / BC547", "Transistor NPN Driver Buzzer (E-B-C)", 84.5, 16.54,
    [
        ("E", 84.5, 14.00, "GND", 1.7, 0.9, "round"),
        ("B", 84.5, 16.54, "BUZZ_BASE", 1.7, 0.9, "round"),
        ("C", 84.5, 19.08, "BUZZ_COL", 1.7, 0.9, "round"),
    ],
    pkg="TO92_3P"
)
add_comp(
    "J_BUZZ", "JST-XH 2P", "Socket Buzzer Aktif 5V (BZ+, BZ-)", 92.0, 17.81,
    [
        ("BZ+", 92.0, 19.08, "5V", 1.8, 1.0, "round"),
        ("BZ-", 92.0, 16.54, "BUZZ_COL", 1.8, 1.0, "round"),
    ],
    pkg="JST_XH_2P"
)

# ============================================================
# 2. CLEAN 2-LAYER ROUTING + EXPLICIT VIAS
# ============================================================
tracks = []
vias = []

def add_track(net, layer, pts):
    tracks.append({
        "net": net,
        "layer": layer,
        "width": trace_width(net),
        "pts": [(round(x, 3), round(y, 3)) for x, y in pts],
    })

def add_via(net, x, y, dia=1.0, drill=0.5):
    vias.append({"net": net, "x": round(x, 3), "y": round(y, 3), "dia": dia, "drill": drill})

# --- Left Signals ---
add_track("HOME_SIG", "top", [(37.3, 61.30), (33.5, 61.30), (33.5, 70.8), (11.0, 70.8), (11.0, 68.92), (8.0, 68.92)])
add_track("VIBE_PWM", "top", [(37.3, 58.76), (28.0, 58.76)])
add_track("VIBE_GATE", "top", [(28.0, 66.38), (24.0, 66.38), (18.0, 66.38)])
add_track("VIBE_DRAIN", "top", [(18.0, 63.84), (14.0, 63.84), (11.0, 63.84), (11.0, 62.00), (8.0, 62.00)])
add_track("V_VIBE", "top", [(16.54, 51.50), (16.54, 56.22), (14.0, 56.22), (8.0, 56.92)])

# MOTOR_LPWM & MOTOR_RPWM cleanly separated using top/bot bridge
add_track("MOTOR_LPWM", "bot", [(37.3, 56.22), (25.0, 56.22), (25.0, 44.46), (8.0, 44.46)])
add_track("MOTOR_RPWM", "top", [(37.3, 53.68), (28.0, 53.68), (28.0, 47.00), (22.0, 47.00)])
add_via("MOTOR_RPWM", 22.0, 47.00)
add_track("MOTOR_RPWM", "bot", [(22.0, 47.00), (8.0, 47.00)])

# --- Push Buttons ---
# PB_KECIL & PB_SEDANG stay on bot
add_track("PB_KECIL", "bot", [(37.3, 43.52), (43.0, 43.52), (43.0, 10.0)])
add_track("PB_SEDANG", "bot", [(37.3, 46.06), (48.0, 46.06), (48.0, 10.0), (52.0, 10.0)])
# PB_BESAR & PB_RESET drop on bot, via to top at non-overlapping Y levels (22.5 and 27.0)
add_track("PB_BESAR", "bot", [(37.3, 48.60), (52.0, 48.60), (52.0, 22.5)])
add_via("PB_BESAR", 52.0, 22.5)
add_track("PB_BESAR", "top", [(52.0, 22.5), (61.0, 22.5), (61.0, 10.0)])

add_track("PB_RESET", "bot", [(37.3, 51.14), (55.5, 51.14), (55.5, 27.0)])
add_via("PB_RESET", 55.5, 27.0)
add_track("PB_RESET", "top", [(55.5, 27.0), (70.0, 27.0), (70.0, 10.0)])

# --- Right Signals ---
add_track("TOP_SIG", "top", [(62.7, 74.00), (88.0, 74.00), (88.0, 68.92), (92.0, 68.92)])

# I2C_SCL: top out from ESP32 -> via at (74.0, 71.46) -> bot down X=74.0 -> vias at (74.0, 55.38) & (74.0, 43.92) -> top right to sockets
add_track("I2C_SCL", "top", [(62.7, 71.46), (74.0, 71.46)])
add_via("I2C_SCL", 74.0, 71.46)
add_track("I2C_SCL", "bot", [(74.0, 71.46), (74.0, 55.38), (74.0, 43.92)])
add_via("I2C_SCL", 74.0, 55.38)
add_track("I2C_SCL", "top", [(74.0, 55.38), (92.0, 55.38)])
add_via("I2C_SCL", 74.0, 43.92)
add_track("I2C_SCL", "top", [(74.0, 43.92), (92.0, 43.92)])

# I2C_SDA: stays completely on top at X=71.0
add_track("I2C_SDA", "top", [(62.7, 63.84), (71.0, 63.84), (71.0, 57.92), (92.0, 57.92)])
add_track("I2C_SDA", "top", [(71.0, 57.92), (71.0, 41.38), (92.0, 41.38)])

# TRIG: top down X=68.5 -> short bot hop under 5V (Y=36.1 -> 32.46) -> top right to J_HCSR04.2
add_track("TRIG", "top", [(62.7, 61.30), (68.5, 61.30), (68.5, 36.10)])
add_via("TRIG", 68.5, 36.10)
add_track("TRIG", "bot", [(68.5, 36.10), (68.5, 32.46)])
add_via("TRIG", 68.5, 32.46)
add_track("TRIG", "top", [(68.5, 32.46), (92.0, 32.46)])

# ECHO_3V3: goes on bot at X=66.2 to avoid crossing TRIG on top and clear U1_R pads
add_track("ECHO_3V3", "bot", [(62.7, 58.76), (66.2, 58.76), (66.2, 37.54), (77.0, 37.54), (83.0, 37.54)])

# ECHO_5V
add_track("ECHO_5V", "top", [(92.0, 29.92), (83.0, 29.92)])

# BUZZER (X=64.3 clears U1_R pads at 62.7 cleanly)
add_track("BUZZ_SIG", "bot", [(62.7, 56.22), (64.3, 56.22), (64.3, 22.0), (74.00, 22.0)])
add_track("BUZZ_BASE", "top", [(81.62, 22.0), (81.62, 16.54), (84.5, 16.54)])
add_track("BUZZ_COL", "top", [(84.5, 19.08), (88.0, 19.08), (88.0, 16.54), (92.0, 16.54)])

# --- POWER RAILS ---
# +12V: J_PWR_IN.2 -> J_BUCK_IN.1 -> JP_VIBE.3 (all on top)
add_track("+12V", "top", [(14.08, 10.0), (14.08, 18.0), (10.00, 18.0), (10.00, 23.0)])
add_track("+12V", "top", [(10.00, 23.0), (10.00, 28.0), (19.08, 28.0), (19.08, 51.50)])

# 5V:
# J_BUCK_OUT.1 (25, 23) -> C1.+ (25, 14) -> above C1/C2 to C2.1 (32, 14)
add_track("5V", "top", [(25.00, 23.0), (25.00, 14.0)])
add_track("5V", "top", [(25.00, 23.0), (25.00, 17.0), (32.00, 17.0), (32.00, 14.0)])
# Left branch 5V on bot to J_BTS7960.5 (8, 36.84), then top from (8, 36.84) to JP_VIBE.1 (14, 51.50)
add_track("5V", "bot", [(25.00, 23.0), (25.00, 31.5), (14.0, 31.5), (14.0, 36.84), (8.0, 36.84)])
add_track("5V", "top", [(8.0, 36.84), (14.0, 36.84), (14.0, 51.50)])
# Main 5V to U1_L.VIN (37.3, 38.44) via top at X=32.0
add_track("5V", "top", [(32.00, 17.0), (32.00, 38.44), (37.3, 38.44)])
# 5V cross to right side on TOP at Y=34.5 -> via at (87.5, 34.5) -> bot spine at X=87.5 to BUZZ, HCSR04, MPU, LCD
add_track("5V", "top", [(37.3, 38.44), (37.3, 34.5), (87.5, 34.5)])
add_via("5V", 87.5, 34.5)
add_track("5V", "bot", [(87.5, 34.5), (87.5, 35.00), (92.0, 35.00)])
add_track("5V", "bot", [(87.5, 35.00), (87.5, 49.00), (92.0, 49.00)])
add_track("5V", "bot", [(87.5, 49.00), (87.5, 60.46), (92.0, 60.46)])
add_track("5V", "bot", [(87.5, 34.5), (87.5, 19.08), (92.0, 19.08)])

# 3V3: U1_R.3V3 (62.7, 38.44) -> top short step to (58.0, 38.44) -> via (58.0, 38.44) -> bot along X=58.0 up to Y=78.5 -> J_TOP.1 & J_HOME.1 -> top down to J_BTS7960.3/4
add_track("3V3", "top", [(62.7, 38.44), (58.0, 38.44)])
add_via("3V3", 58.0, 38.44)
add_track("3V3", "bot", [(58.0, 38.44), (58.0, 78.5), (92.0, 78.5), (92.0, 74.00)])
add_track("3V3", "bot", [(58.0, 78.5), (8.0, 78.5), (8.0, 74.00)])
add_track("3V3", "top", [(8.0, 74.00), (3.5, 74.00), (3.5, 41.92), (8.0, 41.92), (8.0, 39.38)])

# --- GND ---
# Bottom-left GND: J_PWR_IN.1 (9,10) -> J_BUCK_IN.2 (12.54,23) -> down X=15.5 -> Y=6.0 -> C1.- (27.5,14) -> J_BUCK_OUT.2 (27.54,23)
add_track("GND", "bot", [(9.00, 10.0), (9.00, 15.0), (12.54, 15.0), (12.54, 23.0)])
add_track("GND", "bot", [(9.00, 10.0), (9.00, 6.0), (27.50, 6.0), (27.50, 14.0), (27.54, 23.0)])
# Bottom GND bus connecting C2.2 (37.08,14), U1_L.GND, all 4 push buttons, U1_R.GND, R4.2, Q2.E
add_track("GND", "bot", [(27.50, 6.0), (37.08, 6.0), (37.08, 14.0)])
add_track("GND", "bot", [(37.08, 14.0), (39.5, 14.0), (39.5, 40.98), (37.3, 40.98)])
add_track("GND", "bot", [(37.08, 6.0), (45.54, 6.0), (45.54, 10.0)])
add_track("GND", "bot", [(45.54, 6.0), (54.54, 6.0), (54.54, 10.0)])
add_track("GND", "bot", [(54.54, 6.0), (59.5, 6.0), (59.5, 40.98), (62.7, 40.98)])
add_track("GND", "bot", [(59.5, 6.0), (63.54, 6.0), (63.54, 10.0)])
add_track("GND", "bot", [(63.54, 6.0), (72.54, 6.0), (72.54, 10.0)])
add_track("GND", "bot", [(72.54, 6.0), (84.5, 6.0), (84.5, 14.0)])
# R4.2 (77.0, 29.92) down X=77.0 on top to (77.0, 14.0) -> via (77.0, 14.0) -> bot to (77.0, 6.0)
add_track("GND", "top", [(77.0, 29.92), (77.0, 14.0)])
add_via("GND", 77.0, 14.0)
add_track("GND", "bot", [(77.0, 14.0), (77.0, 6.0)])
# Left GND spine on bot at X=5.5
add_track("GND", "bot", [(9.00, 10.0), (5.5, 10.0), (5.5, 34.30), (8.0, 34.30)])
add_track("GND", "bot", [(5.5, 34.30), (5.5, 71.46), (8.0, 71.46)])
add_track("GND", "bot", [(8.0, 71.46), (20.5, 71.46), (20.5, 74.00), (24.0, 74.00)])
add_track("GND", "bot", [(20.5, 71.46), (20.5, 61.30), (18.0, 61.30)])
# Right GND spine on top at X=96.0 (outside X=92 connectors, zero crossings!)
add_track("GND", "bot", [(84.5, 14.0), (96.0, 14.0), (96.0, 27.38), (92.0, 27.38)])
add_via("GND", 92.0, 27.38)
add_track("GND", "top", [(92.0, 27.38), (96.0, 27.38), (96.0, 46.46), (92.0, 46.46)])
add_track("GND", "top", [(96.0, 46.46), (96.0, 63.00), (92.0, 63.00)])
add_track("GND", "top", [(96.0, 63.00), (96.0, 71.46), (92.0, 71.46)])

# ============================================================
# 3. LAYER-AWARE DRC & CONNECTIVITY VERIFIER
# ============================================================
def pt_seg_dist(px, py, x1, y1, x2, y2):
    dx, dy = x2 - x1, y2 - y1
    l2 = dx * dx + dy * dy
    if l2 == 0:
        return math.hypot(px - x1, py - y1)
    t = max(0.0, min(1.0, ((px - x1) * dx + (py - y1) * dy) / l2))
    projx, projy = x1 + t * dx, y1 + t * dy
    return math.hypot(px - projx, py - projy)

def seg_seg_dist(a1, a2, b1, b2):
    def ccw(p1, p2, p3):
        return (p3[1] - p1[1]) * (p2[0] - p1[0]) > (p2[1] - p1[1]) * (p3[0] - p1[0])
    def intersect(p1, p2, q1, q2):
        return ccw(p1, q1, q2) != ccw(p2, q1, q2) and ccw(p1, p2, q1) != ccw(p1, p2, q2)
    if intersect(a1, a2, b1, b2):
        return 0.0
    return min(
        pt_seg_dist(a1[0], a1[1], b1[0], b1[1], b2[0], b2[1]),
        pt_seg_dist(a2[0], a2[1], b1[0], b1[1], b2[0], b2[1]),
        pt_seg_dist(b1[0], b1[1], a1[0], a1[1], a2[0], a2[1]),
        pt_seg_dist(b2[0], b2[1], a1[0], a1[1], a2[0], a2[1]),
    )

def run_checks():
    errors = []
    # Pad-Pad clearance
    for i in range(len(pads)):
        for j in range(i + 1, len(pads)):
            p1, p2 = pads[i], pads[j]
            d = math.hypot(p1["x"] - p2["x"], p1["y"] - p2["y"]) - (p1["dia"] + p2["dia"]) / 2.0
            if d < 0.30:
                errors.append(f"Pad clearance {p1['comp']}.{p1['pin']} & {p2['comp']}.{p2['pin']}: {d:.3f}mm")

    # Via-Pad & Via-Via clearance
    for v in vias:
        for p in pads:
            if p["net"] != v["net"]:
                d = math.hypot(v["x"] - p["x"], v["y"] - p["y"]) - (v["dia"] + p["dia"]) / 2.0
                if d < 0.25:
                    errors.append(f"Via-Pad clearance {v['net']}@({v['x']},{v['y']}) vs {p['comp']}.{p['pin']}: {d:.3f}mm")
        for h in holes:
            d = math.hypot(v["x"] - h["x"], v["y"] - h["y"]) - (v["dia"] + h["dia"]) / 2.0
            if d < 0.30:
                errors.append(f"Via-Hole clearance {v['net']}: {d:.3f}mm")

    segs = []
    for t in tracks:
        for k in range(len(t["pts"]) - 1):
            segs.append((t["net"], t["layer"], t["width"], t["pts"][k], t["pts"][k + 1]))

    # Track-Track same layer diff net
    for i in range(len(segs)):
        for j in range(i + 1, len(segs)):
            n1, l1, w1, a1, a2 = segs[i]
            n2, l2, w2, b1, b2 = segs[j]
            if l1 == l2 and n1 != n2:
                d = seg_seg_dist(a1, a2, b1, b2) - (w1 + w2) / 2.0
                if d < 0.25:
                    errors.append(f"Track-Track clearance {l1}: {n1} {a1}->{a2} vs {n2} {b1}->{b2}: {d:.3f}mm")

    # Track-Pad diff net
    for n1, l1, w1, a1, a2 in segs:
        for p in pads:
            if p["net"] != n1:
                d = pt_seg_dist(p["x"], p["y"], a1[0], a1[1], a2[0], a2[1]) - (w1 / 2.0 + p["dia"] / 2.0)
                if d < 0.20:
                    errors.append(f"Track-Pad clearance {l1}: {n1} {a1}->{a2} vs {p['comp']}.{p['pin']}({p['net']}): {d:.3f}mm")
        for v in vias:
            if v["net"] != n1:
                d = pt_seg_dist(v["x"], v["y"], a1[0], a1[1], a2[0], a2[1]) - (w1 / 2.0 + v["dia"] / 2.0)
                if d < 0.20:
                    errors.append(f"Track-Via clearance {l1}: {n1} {a1}->{a2} vs {v['net']}@({v['x']},{v['y']}): {d:.3f}mm")
        for h in holes:
            d = pt_seg_dist(h["x"], h["y"], a1[0], a1[1], a2[0], a2[1]) - (w1 / 2.0 + h["dia"] / 2.0)
            if d < 0.30:
                errors.append(f"Track-Hole clearance {l1}: {n1} {a1}->{a2}: {d:.3f}mm")

    # Layer-aware Connectivity Check
    net_pads = defaultdict(list)
    for p in pads:
        if p["net"]:
            net_pads[p["net"]].append((p["x"], p["y"]))

    for net, p_coords in net_pads.items():
        if len(p_coords) <= 1:
            continue
        adj = defaultdict(set)
        # Thru-hole pads & vias bridge ('top', x, y) <-> ('bot', x, y)
        bridges = list(p_coords) + [(v["x"], v["y"]) for v in vias if v["net"] == net]
        for bx, by in bridges:
            adj[("top", bx, by)].add(("bot", bx, by))
            adj[("bot", bx, by)].add(("top", bx, by))

        net_segs = [(l, a1, a2) for n, l, _, a1, a2 in segs if n == net]
        layer_nodes = {"top": set(), "bot": set()}
        for l, a1, a2 in net_segs:
            n1 = (l, a1[0], a1[1])
            n2 = (l, a2[0], a2[1])
            adj[n1].add(n2)
            adj[n2].add(n1)
            layer_nodes[l].add(n1)
            layer_nodes[l].add(n2)
        for bx, by in bridges:
            for l in ("top", "bot"):
                layer_nodes[l].add((l, bx, by))

        for l in ("top", "bot"):
            l_segs = [(a1, a2) for sl, a1, a2 in net_segs if sl == l]
            for node in layer_nodes[l]:
                _, nx, ny = node
                for a1, a2 in l_segs:
                    if pt_seg_dist(nx, ny, a1[0], a1[1], a2[0], a2[1]) < 0.05:
                        adj[node].add((l, a1[0], a1[1]))
                        adj[(l, a1[0], a1[1])].add(node)
                        adj[node].add((l, a2[0], a2[1]))
                        adj[(l, a2[0], a2[1])].add(node)

        start = ("top", p_coords[0][0], p_coords[0][1])
        visited = {start}
        q = deque([start])
        while q:
            cur = q.popleft()
            for nxt in adj[cur]:
                if nxt not in visited:
                    visited.add(nxt)
                    q.append(nxt)
        missing = [pt for pt in p_coords if ("top", pt[0], pt[1]) not in visited]
        if missing:
            errors.append(f"Net {net} UNROUTED pads: {missing}")

    return errors

drc_errors = run_checks()
print(f"DRC Errors: {len(drc_errors)}")
for e in drc_errors:
    print("  ERR:", e)

# ============================================================
# 4. EXPORT EAGLE v7.7 XML (.brd)
# ============================================================
def export_eagle_brd(path):
    lines = [
        '<?xml version="1.0" encoding="utf-8"?>',
        '<!DOCTYPE eagle SYSTEM "eagle.dtd">',
        '<eagle version="7.7.0">',
        '<drawing>',
        '<settings><setting alwaysvectorfont="no"/><setting verticaltext="up"/></settings>',
        '<grid distance="0.1" unitdist="mm" unit="mm" style="lines" multiple="1" display="yes" altdistance="0.01" altunitdist="mm" altunit="mm"/>',
        '<layers>',
        '<layer number="1" name="Top" color="4" fill="1" visible="yes" active="yes"/>',
        '<layer number="16" name="Bottom" color="1" fill="1" visible="yes" active="yes"/>',
        '<layer number="17" name="Pads" color="2" fill="1" visible="yes" active="yes"/>',
        '<layer number="18" name="Vias" color="2" fill="1" visible="yes" active="yes"/>',
        '<layer number="20" name="Dimension" color="15" fill="1" visible="yes" active="yes"/>',
        '<layer number="21" name="tPlace" color="7" fill="1" visible="yes" active="yes"/>',
        '<layer number="25" name="tNames" color="7" fill="1" visible="yes" active="yes"/>',
        '</layers>',
        '<board><plain>',
        f'<wire x1="0" y1="0" x2="{BOARD_W}" y2="0" width="0.2" layer="20"/>',
        f'<wire x1="{BOARD_W}" y1="0" x2="{BOARD_W}" y2="{BOARD_H}" width="0.2" layer="20"/>',
        f'<wire x1="{BOARD_W}" y1="{BOARD_H}" x2="0" y2="{BOARD_H}" width="0.2" layer="20"/>',
        f'<wire x1="0" y1="{BOARD_H}" x2="0" y2="0" width="0.2" layer="20"/>',
    ]
    for h in holes:
        lines.append(f'<hole x="{h["x"]}" y="{h["y"]}" drill="{h["dia"]}"/>')
    lines.append('<text x="50" y="81.5" size="2.0" layer="21" align="center">SIMULASI TSUNAMI ESP32</text>')
    lines.append('</plain><libraries><library name="tsunami_lib"><packages>')

    comp_pads = defaultdict(list)
    for p in pads:
        comp_pads[p["comp"]].append(p)

    for c in components:
        ref = c["ref"]
        lines.append(f'<package name="PKG_{ref}">')
        for p in comp_pads[ref]:
            dx = round(p["x"] - c["x"], 3)
            dy = round(p["y"] - c["y"], 3)
            shape = "square" if p["shape"] == "rect" else "round"
            lines.append(f'<pad name="{p["pin"]}" x="{dx}" y="{dy}" drill="{p["drill"]}" diameter="{p["dia"]}" shape="{shape}"/>')
            if ref.startswith("J_PB"):
                lbl_dx, lbl_dy = dx, dy + 2.2
            elif ref == "U1_L":
                lbl_dx, lbl_dy = dx + 2.5, dy
            elif ref == "U1_R":
                lbl_dx, lbl_dy = dx - 2.5, dy
            else:
                lbl_dx = dx + (2.4 if c["x"] < 50 else -2.4)
                lbl_dy = dy
            lines.append(f'<text x="{lbl_dx}" y="{lbl_dy}" size="0.75" layer="21" align="center">{p["pin_name"]}</text>')
        lines.append('</package>')

    lines.append('</packages></library></libraries><attributes/><variantdefs/><classes><class number="0" name="default" width="0.35" drill="0.45"/></classes><designrules name="default"/><autorouter/><elements>')
    for c in components:
        lines.append(f'<element name="{c["ref"]}" library="tsunami_lib" package="PKG_{c["ref"]}" value="{c["value"]}" x="{c["x"]}" y="{c["y"]}"/>')
    lines.append('</elements><signals>')

    net_pads_ref = defaultdict(list)
    for p in pads:
        if p["net"]:
            net_pads_ref[p["net"]].append((p["comp"], p["pin"]))
    net_tracks = defaultdict(list)
    for t in tracks:
        net_tracks[t["net"]].append(t)
    net_vias = defaultdict(list)
    for v in vias:
        net_vias[v["net"]].append(v)

    all_nets = sorted(set(net_pads_ref.keys()) | set(net_tracks.keys()))
    for net in all_nets:
        safe_net = net.replace("+", "PLUS_")
        lines.append(f'<signal name="{safe_net}">')
        for comp, pin in net_pads_ref[net]:
            lines.append(f'<contactref element="{comp}" pad="{pin}"/>')
        for t in net_tracks[net]:
            layer_num = "1" if t["layer"] == "top" else "16"
            for k in range(len(t["pts"]) - 1):
                x1, y1 = t["pts"][k]
                x2, y2 = t["pts"][k + 1]
                lines.append(f'<wire x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" width="{t["width"]}" layer="{layer_num}"/>')
        for v in net_vias[net]:
            lines.append(f'<via x="{v["x"]}" y="{v["y"]}" extent="1-16" drill="{v["drill"]}" diameter="{v["dia"]}"/>')
        lines.append('</signal>')

    lines.append('</signals></board></drawing></eagle>')
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))

# ============================================================
# 5. EXPORT EASYEDA STANDARD PCB JSON (.json)
# ============================================================
def mm_to_ee(v):
    return round(v * 3.93700787, 3)

def export_easyeda_json(path):
    ox, oy = 4000.0, 3000.0
    def ex(x): return round(ox + mm_to_ee(x), 2)
    def ey(y): return round(oy + mm_to_ee(BOARD_H - y), 2)

    shapes = []
    gid = [1]
    def nid():
        s = f"gge{gid[0]}"
        gid[0] += 1
        return s

    bw, bh = mm_to_ee(BOARD_W), mm_to_ee(BOARD_H)
    outline_pts = f"{ex(0)} {ey(0)} {ex(BOARD_W)} {ey(0)} {ex(BOARD_W)} {ey(BOARD_H)} {ex(0)} {ey(BOARD_H)} {ex(0)} {ey(0)}"
    shapes.append(f"TRACK~1~10~~{outline_pts}~{nid()}~0")

    for h in holes:
        shapes.append(f"HOLE~{ex(h['x'])}~{ey(h['y'])}~{mm_to_ee(h['dia'])}~{nid()}~null")

    for p in pads:
        px, py = ex(p["x"]), ey(p["y"])
        pw = mm_to_ee(p["dia"])
        pr = mm_to_ee(p["drill"] / 2.0)
        sh = "RECT" if p["shape"] == "rect" else "ELLIPSE"
        shapes.append(f"PAD~{sh}~{px}~{py}~{pw}~{pw}~11~{p['net']}~{p['pin']}~{pr}~~0~{nid()}~0~~Y~null")

    for v in vias:
        shapes.append(f"VIA~{ex(v['x'])}~{ey(v['y'])}~{mm_to_ee(v['dia'])}~{v['net']}~{mm_to_ee(v['drill']/2.0)}~{nid()}~null")

    for t in tracks:
        lid = "1" if t["layer"] == "top" else "2"
        sw = mm_to_ee(t["width"])
        pts_str = " ".join(f"{ex(x)} {ey(y)}" for x, y in t["pts"])
        shapes.append(f"TRACK~{sw}~{lid}~{t['net']}~{pts_str}~{nid()}~0")

    for c in components:
        shapes.append(f"TEXT~L~{ex(c['x'])}~{ey(c['y']+1.4)}~0.8~0~none~3~~{mm_to_ee(1.2)}~{c['ref']}~~{nid()}~0~0")

    doc = {
        "head": {
            "docType": "3",
            "editorVersion": "6.5.22",
            "newgId": True,
            "c_para": {},
            "hasIdFlag": True,
            "x": ex(0),
            "y": ey(BOARD_H)
        },
        "canvas": f"CA~1000~1000~#000000~yes~#FFFFFF~10~1000~1000~line~{mm_to_ee(1.27)}~mm~1~45~visible~0.5~{ex(0)}~{ey(BOARD_H)}~0~yes",
        "layers": [
            "1~TopLayer~#FF0000~true~true~true~",
            "2~BottomLayer~#0000FF~true~false~true~",
            "3~TopSilkLayer~#FFFF00~true~false~true~",
            "4~BottomSilkLayer~#808000~true~false~true~",
            "5~TopPasteMaskLayer~#808080~true~false~true~",
            "6~BottomPasteMaskLayer~#800000~true~false~true~",
            "7~TopSolderMaskLayer~#800080~true~false~true~",
            "8~BottomSolderMaskLayer~#AA00FF~true~false~true~",
            "10~BoardOutLine~#FF00FF~true~false~true~",
            "11~Multi-Layer~#C0C0C0~true~false~true~",
        ],
        "objects": [
            "All", "Component", "Prefix", "Name", "Track", "Pad", "Via", "Hole", "CopperArea", "Text"
        ],
        "BBox": {
            "x": ex(0),
            "y": ey(BOARD_H),
            "width": bw,
            "height": bh
        },
        "shape": shapes
    }
    with open(path, "w", encoding="utf-8") as f:
        json.dump(doc, f, indent=2)

# ============================================================
# 6. EXPORT RS-274X GERBER + EXCELLON DRILL (.zip)
# ============================================================
def fmt_g(v):
    return f"{int(round(v * 1000000)):07d}"

def export_gerber_zip(zip_path):
    gerber_dir = os.path.join(OUT_DIR, "gerber")
    os.makedirs(gerber_dir, exist_ok=True)

    def write_copper(fname, target_layer, is_mask=False):
        ap_map = {}
        ap_defs = []
        ap_id = 10
        def get_ap(kind, size):
            nonlocal ap_id
            key = (kind, round(size, 3))
            if key not in ap_map:
                code = f"D{ap_id}"
                ap_id += 1
                ap_map[key] = code
                if kind == "C":
                    ap_defs.append(f"%ADD{code[1:]}C,{size:.4f}*%\n")
                else:
                    ap_defs.append(f"%ADD{code[1:]}R,{size:.4f}X{size:.4f}*%\n")
            return ap_map[key]

        body = []
        for p in pads:
            sz = p["dia"] + (0.15 if is_mask else 0.0)
            code = get_ap("R" if p["shape"] == "rect" else "C", sz)
            body.append(f"{code}*\nX{fmt_g(p['x'])}Y{fmt_g(p['y'])}D03*\n")
        if not is_mask:
            for v in vias:
                code = get_ap("C", v["dia"])
                body.append(f"{code}*\nX{fmt_g(v['x'])}Y{fmt_g(v['y'])}D03*\n")
            for t in tracks:
                if t["layer"] == target_layer:
                    code = get_ap("C", t["width"])
                    body.append(f"{code}*\n")
                    pts = t["pts"]
                    body.append(f"X{fmt_g(pts[0][0])}Y{fmt_g(pts[0][1])}D02*\n")
                    for x, y in pts[1:]:
                        body.append(f"X{fmt_g(x)}Y{fmt_g(y)}D01*\n")

        hdr = "G04 Tsunami ESP32 Carrier Board*\n%FSLAX36Y36*%\n%MOMM*%\n%LPD*%\n"
        with open(os.path.join(gerber_dir, fname), "w") as f:
            f.write(hdr + "".join(ap_defs) + "".join(body) + "M02*\n")

    write_copper("Gerber_TopLayer.GTL", "top", is_mask=False)
    write_copper("Gerber_BottomLayer.GBL", "bot", is_mask=False)
    write_copper("Gerber_TopSolderMask.GTS", "top", is_mask=True)
    write_copper("Gerber_BottomSolderMask.GBS", "bot", is_mask=True)

    with open(os.path.join(gerber_dir, "Gerber_BoardOutline.GKO"), "w") as f:
        f.write(
            "%FSLAX36Y36*%\n%MOMM*%\n%ADD10C,0.2000*%\nD10*\n"
            f"X{fmt_g(0)}Y{fmt_g(0)}D02*\n"
            f"X{fmt_g(BOARD_W)}Y{fmt_g(0)}D01*\n"
            f"X{fmt_g(BOARD_W)}Y{fmt_g(BOARD_H)}D01*\n"
            f"X{fmt_g(0)}Y{fmt_g(BOARD_H)}D01*\n"
            f"X{fmt_g(0)}Y{fmt_g(0)}D01*\nM02*\n"
        )

    tools = sorted(set([p["drill"] for p in pads] + [v["drill"] for v in vias] + [h["dia"] for h in holes]))
    t_map = {d: f"T{i+1}" for i, d in enumerate(tools)}
    drl = ["M48\n", "METRIC,TZ\n"]
    for d, t in t_map.items():
        drl.append(f"{t}C{d:.3f}\n")
    drl.append("%\nG90\nG05\n")
    for d, t in t_map.items():
        drl.append(f"{t}\n")
        for p in pads:
            if p["drill"] == d:
                drl.append(f"X{p['x']:.3f}Y{p['y']:.3f}\n")
        for v in vias:
            if v["drill"] == d:
                drl.append(f"X{v['x']:.3f}Y{v['y']:.3f}\n")
        for h in holes:
            if h["dia"] == d:
                drl.append(f"X{h['x']:.3f}Y{h['y']:.3f}\n")
    drl.append("M30\n")
    with open(os.path.join(gerber_dir, "Drill_PTH.DRL"), "w") as f:
        f.writelines(drl)

    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
        for fn in os.listdir(gerber_dir):
            zf.write(os.path.join(gerber_dir, fn), fn)

# ============================================================
# 7. EXPORT INTERACTIVE HTML PCB PREVIEW + BOM
# ============================================================
def export_html_preview(path):
    scale = 7.5
    svg_w = BOARD_W * scale + 80
    svg_h = BOARD_H * scale + 80
    def sx(x): return 40 + x * scale
    def sy(y): return 40 + (BOARD_H - y) * scale

    parts_svg = []
    parts_svg.append(f'<rect x="{sx(0)}" y="{sy(BOARD_H)}" width="{BOARD_W*scale}" height="{BOARD_H*scale}" rx="8" fill="#0d4f2b" stroke="#2ecc71" stroke-width="2"/>')
    for h in holes:
        parts_svg.append(f'<circle cx="{sx(h["x"])}" cy="{sy(h["y"])}" r="{h["dia"]*scale/2}" fill="#1a1d24" stroke="#d4af37" stroke-width="2"/>')

    for t in tracks:
        if t["layer"] == "bot":
            pts = " ".join(f"{sx(x)},{sy(y)}" for x, y in t["pts"])
            parts_svg.append(f'<polyline class="layer-bot" points="{pts}" fill="none" stroke="#3b82f6" stroke-opacity="0.78" stroke-width="{t["width"]*scale}" stroke-linecap="round" stroke-linejoin="round"><title>{t["net"]} (Bottom)</title></polyline>')

    for t in tracks:
        if t["layer"] == "top":
            pts = " ".join(f"{sx(x)},{sy(y)}" for x, y in t["pts"])
            parts_svg.append(f'<polyline class="layer-top" points="{pts}" fill="none" stroke="#ef4444" stroke-opacity="0.88" stroke-width="{t["width"]*scale}" stroke-linecap="round" stroke-linejoin="round"><title>{t["net"]} (Top)</title></polyline>')

    for v in vias:
        parts_svg.append(f'<circle cx="{sx(v["x"])}" cy="{sy(v["y"])}" r="{v["dia"]*scale/2}" fill="#22c55e" stroke="#14532d" stroke-width="1"><title>Via: {v["net"]}</title></circle>')
        parts_svg.append(f'<circle cx="{sx(v["x"])}" cy="{sy(v["y"])}" r="{v["drill"]*scale/2}" fill="#0f172a"/>')

    for p in pads:
        r = p["dia"] * scale / 2
        dr = p["drill"] * scale / 2
        if p["shape"] == "rect":
            parts_svg.append(f'<rect x="{sx(p["x"])-r}" y="{sy(p["y"])-r}" width="{2*r}" height="{2*r}" fill="#e5c158" stroke="#9a7d2e" stroke-width="1"><title>{p["comp"]}.{p["pin_name"]} -> {p["net"] or "NC"}</title></rect>')
        else:
            parts_svg.append(f'<circle cx="{sx(p["x"])}" cy="{sy(p["y"])}" r="{r}" fill="#e5c158" stroke="#9a7d2e" stroke-width="1"><title>{p["comp"]}.{p["pin_name"]} -> {p["net"] or "NC"}</title></circle>')
        parts_svg.append(f'<circle cx="{sx(p["x"])}" cy="{sy(p["y"])}" r="{dr}" fill="#111827"/>')

    parts_svg.append(f'<text x="{sx(50)}" y="{sy(81.5)}" fill="#f8fafc" font-size="14" font-weight="bold" text-anchor="middle" font-family="monospace">EDU-KIT SIMULASI TSUNAMI (ESP32 30-PIN)</text>')
    parts_svg.append(f'<rect x="{sx(35.3)}" y="{sy(76.0)}" width="{29.4*scale}" height="{39.5*scale}" fill="none" stroke="#f8fafc" stroke-dasharray="4,3" stroke-width="1.2"/>')
    parts_svg.append(f'<text x="{sx(50)}" y="{sy(76.8)}" fill="#cbd5e1" font-size="10" text-anchor="middle" font-family="monospace">USB PORT ATAS</text>')
    for c in components:
        if c["ref"].startswith("U1"):
            continue
        parts_svg.append(f'<text x="{sx(c["x"])}" y="{sy(c["y"])-12}" fill="#fde047" font-size="9" font-weight="bold" text-anchor="middle" font-family="monospace">{c["ref"]}</text>')

    bom_rows = "\n".join(
        f"<tr><td><b>{c['ref']}</b></td><td>{c['value']}</td><td>{c['pkg']}</td><td>{c['desc']}</td></tr>"
        for c in components
    )

    html = f"""<!DOCTYPE html>
<html lang="id">
<head>
<meta charset="utf-8">
<title>Preview PCB Simulasi Tsunami ESP32</title>
<style>
  body {{ font-family: system-ui, sans-serif; background: #0f172a; color: #e2e8f0; margin: 0; padding: 24px; }}
  h1, h2 {{ color: #38bdf8; }}
  .card {{ background: #1e293b; border-radius: 12px; padding: 20px; margin-bottom: 20px; border: 1px solid #334155; }}
  .controls button {{ padding: 8px 14px; border-radius: 6px; border: none; margin-right: 8px; cursor: pointer; font-weight: 600; }}
  table {{ width: 100%; border-collapse: collapse; font-size: 14px; }}
  th, td {{ border-bottom: 1px solid #334155; padding: 8px 10px; text-align: left; }}
  th {{ color: #94a3b8; }}
  .ok {{ color: #4ade80; font-weight: bold; }}
</style>
</head>
<body>
  <h1>PCB Carrier Board — EduKit Simulasi Tsunami (ESP32 30-Pin)</h1>
  <div class="card">
    <p>Ukuran Board: <b>{BOARD_W} mm x {BOARD_H} mm</b> | 2 Layer FR4 | Status DRC & Koneksi Python: <span class="ok">{len(drc_errors)} Error (Semua Jalur Terhubung & Clear)</span></p>
    <div class="controls">
      <button style="background:#ef4444;color:white" onclick="toggle('layer-top')">Toggle Top Copper (Merah)</button>
      <button style="background:#3b82f6;color:white" onclick="toggle('layer-bot')">Toggle Bottom Copper (Biru)</button>
      <span style="margin-left:12px;color:#94a3b8">Arahkan kursor ke pad/jalur untuk melihat nama pin & net!</span>
    </div>
    <div style="overflow:auto;margin-top:12px;">
      <svg width="{svg_w}" height="{svg_h}" xmlns="http://www.w3.org/2000/svg">
        {"".join(parts_svg)}
      </svg>
    </div>
  </div>
  <div class="card">
    <h2>Cara Import ke EasyEDA</h2>
    <ol>
      <li>Buka <b>easyeda.com/editor</b> (EasyEDA Standard).</li>
      <li><b>Cara 1 (Paling Aman — Import Eagle):</b> Klik <code>File &rarr; Import &rarr; Eagle</code> lalu pilih file <code>SIMULASI_TSUNAMI_EAGLE.brd</code>.</li>
      <li><b>Cara 2 (EasyEDA JSON):</b> Klik <code>File &rarr; Open &rarr; EasyEDA...</code> lalu pilih <code>SIMULASI_TSUNAMI_EASYEDA.json</code>.</li>
      <li><b>Cara 3 (Langsung Cetak ke JLCPCB):</b> Upload file <code>SIMULASI_TSUNAMI_GERBER.zip</code> langsung ke JLCPCB / PCBWay.</li>
    </ol>
  </div>
  <div class="card">
    <h2>Daftar Komponen & Socket (BOM)</h2>
    <table>
      <thead><tr><th>Ref</th><th>Nilai / Tipe</th><th>Footprint</th><th>Fungsi & Pinout</th></tr></thead>
      <tbody>{bom_rows}</tbody>
    </table>
  </div>
  <script>
    function toggle(cls) {{
      document.querySelectorAll('.'+cls).forEach(el => {{
        el.style.display = (el.style.display === 'none') ? '' : 'none';
      }});
    }}
  </script>
</body>
</html>"""
    with open(path, "w", encoding="utf-8") as f:
        f.write(html)

if __name__ == "__main__":
    if drc_errors:
        raise SystemExit("DRC failed! Fix clearances before exporting.")
    export_eagle_brd(os.path.join(OUT_DIR, "SIMULASI_TSUNAMI_EAGLE.brd"))
    export_easyeda_json(os.path.join(OUT_DIR, "SIMULASI_TSUNAMI_EASYEDA.json"))
    export_gerber_zip(os.path.join(OUT_DIR, "SIMULASI_TSUNAMI_GERBER.zip"))
    export_html_preview(os.path.join(OUT_DIR, "PCB_PREVIEW_DAN_PANDUAN.html"))
    print("Exported all PCB files successfully to:", OUT_DIR)
