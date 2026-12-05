# SEISMORA — EduKit Tsunami & Wave Telemetry System

Dashboard IoT dan firmware ESP32 untuk simulasi gelombang tsunami, pemantauan ketinggian air (`HC-SR04`), frekuensi getaran (`MPU6050`), kontrol motor katrol (`BTS7960`), aerator 5V (`Relay GPIO 33`), serta motor getar tambahan (`GPIO 23`).

## Struktur Folder
- `index.html` & `deploy-web/index.html` — Web Dashboard IoT siap deploy (Vercel / Cloudflare Pages / Netlify / GitHub Pages) menggunakan MQTT WebSocket publik (`wss://broker.emqx.io:8084/mqtt`, fallback `wss://broker.hivemq.com:8884/mqtt`).
- `SIMULASI_TSUNAMI_WEB/` — Firmware ESP32 (`SIMULASI_TSUNAMI_WEB.ino`), source UI (`web_preview.html`), dan aset terkompresi (`web_ui.h`).
- `PCB_SIMULASI_TSUNAMI/` — Desain PCB, file Gerber, dan panduan perakitan.
- `TEST_LCD_DAN_BUTTON/` — Sketsa uji awal LCD I2C & tombol fisik.

## Deploy di Vercel
1. Import repository `raihanbaskara/SEISMORA` di dashboard Vercel.
2. Biarkan pengaturan default (**Framework Preset:** `Other`, **Root Directory:** `./`, **Build Command:** kosong, **Output Directory:** `./`).
3. Klik **Deploy** — Vercel langsung menyajikan `index.html` pada domain HTTPS dan otomatis terhubung ke broker publik MQTT.
4. Untuk mengganti topik MQTT dari URL tanpa ubah kode, tambahkan parameter `?topic=nama-topik-anda` (default: `tsunami-edukit-amanda-2026`). Mode simulasi offline UI tersedia di `?preview=1`.
