"""
link.py - Yer istasyonu ESP32'si ile bilgisayar arasindaki baglanti.

Iki tur baglanti var, ikisi de AYNI arayuzu sunar:
    SerialLink : gercek ESP32 (USB seri port)
    DemoLink   : sahte uydu. Donanim olmadan arayuzu test etmek icin
                 firmware'in bastigi satirlarin aynisini uretir.

Arayuz (GUI) sadece sunlari kullanir:
    link.start(), link.stop(), link.send_line("CAL"), link.lines (queue.Queue)

Neden ayri bir is parcacigi (thread)? Seri porttan okuma 'bekleyen' bir
islemdir. Arayuzle ayni thread'de yaparsak pencere donar. Okuyucu thread
satirlari bir kuyruga koyar, arayuz bir zamanlayiciyla kuyrugu bosaltir.
(Firmware'deki callback -> FreeRTOS kuyrugu -> loop yapisinin aynisi.)
"""
import math
import queue
import random
import threading
import time

import serial
import serial.tools.list_ports


def available_ports():
    """Bilgisayardaki seri portlar: [('COM5', 'Silicon Labs CP210x ...'), ...]"""
    return [(p.device, p.description) for p in serial.tools.list_ports.comports()]


class SerialLink:
    def __init__(self, port: str, baud: int):
        self.port = port
        self.baud = baud
        self.lines = queue.Queue()
        self._ser = None
        self._thread = None
        self._running = False
        self.error = None

    def start(self):
        # timeout=0.2 -> readline en fazla 0.2 s bekler, boylece stop() cabuk calisir
        self._ser = serial.Serial(self.port, self.baud, timeout=0.2)
        # Bazi ESP32 kartlari port acilinca DTR/RTS ile resetlenir; bunu engelle
        self._ser.dtr = False
        self._ser.rts = False
        self._running = True
        self._thread = threading.Thread(target=self._reader, daemon=True)
        self._thread.start()

    def _reader(self):
        while self._running:
            try:
                raw = self._ser.readline()
            except serial.SerialException as e:   # kablo cekildi vb.
                self.error = str(e)
                self.lines.put("# [HATA] Seri port koptu: " + str(e))
                self._running = False
                break
            if raw:
                self.lines.put(raw.decode("utf-8", errors="replace").rstrip("\r\n"))

    def send_line(self, text: str):
        if self._ser and self._ser.is_open:
            self._ser.write((text + "\n").encode("utf-8"))

    def stop(self):
        self._running = False
        if self._thread:
            self._thread.join(timeout=1)
        if self._ser:
            self._ser.close()

    @property
    def alive(self):
        return self._running


# ======================================================================
#  DemoLink - sahte ucus
# ======================================================================
def altitude_to_pressure(h, p0=101325.0):
    """Firmware'deki formulun tersi: irtifadan basinc."""
    return p0 * (1 - h / 44330.0) ** (1 / 0.1903)


def pressure_to_altitude(p, p0):
    return 44330.0 * (1 - (p / p0) ** 0.1903)


class _FakeDevice:
    """Firmware'deki uydu kodunun sadelestirilmis Python taklidi."""

    def __init__(self, role):
        self.role = role
        self.packet_count = 0
        self.command_count = 0
        self.last_seq = 0
        self.cmd_echo = "NONE"
        self.ref_pa = 101325.0
        self.sim_enabled = False
        self.sim_active = False
        self.sim_pa = None
        self.received = 0
        self.lost = 0
        self.last_rssi = 0
        self._true_pressure = 101325.0

    def handle(self, seq, text):
        if seq == self.last_seq:
            return
        self.last_seq = seq
        self.command_count += 1
        self.cmd_echo = text.replace(" ", "").replace(",", "")[:15]
        t = text.strip().upper()
        if t == "CAL":
            self.ref_pa = self._true_pressure
        elif t in ("SIM ENABLE", "SIMULATION ENABLE"):
            self.sim_enabled = True
        elif t in ("SIM ACTIVATE", "SIMULATION ACTIVATE"):
            if self.sim_enabled:
                self.sim_active = True
        elif t in ("SIM DISABLE", "SIMULATION DISABLE"):
            self.sim_enabled = self.sim_active = False
            self.sim_pa = None
        elif t.startswith("SIMP") and self.sim_active:
            try:
                self.sim_pa = float(t[4:])
            except ValueError:
                pass


class DemoLink:
    """Gercekci bir ucus profili uretir:
    10 s rampada bekleme -> ~8 s tirmanis (670 m) -> konteyner 10 m/s, PQ 4 m/s inis.
    %2 rastgele paket kaybi, gurultulu sensorler, komutlara ACK cevabi.
    """

    def __init__(self, team_id: int, loss=0.02):
        self.team_id = team_id
        self.loss = loss
        self.lines = queue.Queue()
        self._running = False
        self._t0 = None
        self._inbox = queue.Queue()
        self._devices = {"P": _FakeDevice("P"), "C": _FakeDevice("C")}
        self.error = None

    def start(self):
        self._running = True
        self._t0 = time.monotonic()
        threading.Thread(target=self._run, daemon=True).start()

    def stop(self):
        self._running = False

    @property
    def alive(self):
        return self._running

    def send_line(self, text: str):
        self._inbox.put(text)

    # --- yardimcilar --------------------------------------------------
    def _emit(self, s):
        self.lines.put(s)

    def _flight_altitude(self, t, role):
        pad, climb, apogee = 10.0, 8.0, 670.0
        if t < pad:
            return 0.0
        if t < pad + climb:
            x = (t - pad) / climb
            return apogee * math.sin(x * math.pi / 2)        # yavaslayarak tirmanis
        rate = 4.0 if role == "P" else 10.0
        return max(0.0, apogee - rate * (t - pad - climb))

    def _run(self):
        self._emit("# ===== DEMO MODU: sahte yer istasyonu =====")
        self._emit("# ESP-NOW hazir. Kanal=6")
        next_send = time.monotonic()
        next_lnk = time.monotonic() + 2
        seq_counter = random.randint(1, 60000)
        pending = None   # (seq, role, gonderim zamani)

        while self._running:
            now = time.monotonic()
            t = now - self._t0

            # --- PC'den gelen komutlar (firmware pollSerial taklidi) ---
            while not self._inbox.empty():
                line = self._inbox.get().strip()
                role, text = "P", line
                if len(line) > 2 and line[1] == ":":
                    role, text = line[0].upper(), line[2:].strip()
                text = text.replace(",", " ")
                if role not in self._devices:
                    self._emit(f"ACK,0,FAILED,UNKNOWN_TARGET_{role}")
                    continue
                if pending:
                    self._emit(f"ACK,{pending[0]},BUSY")
                    continue
                seq = seq_counter
                seq_counter += 1
                self._emit(f"ACK,{seq},SENT,{role},{text}")
                self._emit(f"ACK,{seq},DELIVERED,1")
                self._devices[role].handle(seq, text)
                pending = (seq, role)

            # --- 4 Hz telemetri ---
            if now >= next_send:
                next_send += 0.25
                for role, dev in self._devices.items():
                    dev.packet_count += 1
                    h_true = self._flight_altitude(t, role)
                    dev._true_pressure = altitude_to_pressure(h_true) + random.gauss(0, 2)
                    p = dev.sim_pa if (dev.sim_active and dev.sim_pa) else dev._true_pressure
                    alt = pressure_to_altitude(p, dev.ref_pa)
                    if random.random() < self.loss:
                        dev.lost += 1
                        continue
                    dev.received += 1
                    state = 0 if t < 10 else (1 if t < 18 else (2 if t < 25 else 3))
                    spin = 30 * math.sin(t * 0.7) if t > 18 else 0
                    rssi = int(-45 - h_true / 20 + random.gauss(0, 2))
                    dev.last_rssi = rssi
                    temp = 24.0 - h_true * 0.0065 + random.gauss(0, 0.05)
                    mx = 250 * math.cos(t * 0.3)
                    my = 250 * math.sin(t * 0.3)
                    self._emit(
                        f"TLM,{self.team_id}{role},{'S' if dev.sim_active else 'F'},"
                        f"{t:.3f},{dev.packet_count},{dev.command_count},"
                        f"{alt:.1f},{temp:.1f},{p:.0f},"
                        f"{random.gauss(0, 0.3):.1f},{random.gauss(0, 0.3):.1f},{spin:.1f},"
                        f"{random.gauss(0, 0.05):.3f},{random.gauss(0, 0.05):.3f},{9.81 + random.gauss(0, 0.05):.3f},"
                        f"{mx:.0f},{my:.0f},{-400 + random.gauss(0, 3):.0f},"
                        f"{dev.cmd_echo},{rssi},7,{state},{'00' if state < 3 else '03'}"
                    )
                    if pending and pending[1] == role and dev.last_seq == pending[0]:
                        self._emit(f"ACK,{pending[0]},EXECUTED")
                        pending = None

            # --- 2 sn'de bir baglanti istatistigi ---
            if now >= next_lnk:
                next_lnk += 2
                for role, dev in self._devices.items():
                    total = dev.received + dev.lost
                    pct = 100 * dev.lost / total if total else 0
                    self._emit(f"LNK,{self.team_id}{role},{dev.received},{dev.lost},"
                               f"{pct:.1f},{dev.last_rssi},{random.randint(0, 250)},0")

            time.sleep(0.01)
