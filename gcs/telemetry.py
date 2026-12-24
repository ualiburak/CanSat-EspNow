"""
telemetry.py - Yer istasyonu ESP32'sinden gelen satirlari ayristirir ve
yarismanin istedigi CSV dosyalarini uretir.

ESP32 -> PC satir turleri (bkz. src/ground/main.cpp):
    TLM,...   telemetri
    LNK,...   baglanti istatistigi
    ACK,...   komut durumu
    # ...     bilgi satiri
"""
import csv
import os
import time
from dataclasses import dataclass, field

# Firmware'in TLM satirindaki sutun sirasi ("TLM" kelimesinden sonrasi).
# Firmware'de printTelemetry() degisirse BURASI da degismeli.
TLM_FIELDS = [
    "ID", "MODE", "MISSION_TIME", "PACKET_COUNT", "COMMAND_COUNT",
    "ALTITUDE", "TEMPERATURE", "PRESSURE",
    "ROT_RATE_X", "ROT_RATE_Y", "ROT_RATE_Z",
    "ACCEL_X", "ACCEL_Y", "ACCEL_Z",
    "MAG_X", "MAG_Y", "MAG_Z",
    "CMD_ECHO", "RSSI", "SENSOR_OK", "STATE", "MECH_STATE",
]

# Sayiya cevrilecek alanlar (geri kalanlar metin kalir)
_FLOAT_FIELDS = {
    "MISSION_TIME", "ALTITUDE", "TEMPERATURE", "PRESSURE",
    "ROT_RATE_X", "ROT_RATE_Y", "ROT_RATE_Z",
    "ACCEL_X", "ACCEL_Y", "ACCEL_Z", "MAG_X", "MAG_Y", "MAG_Z",
}
_INT_FIELDS = {"PACKET_COUNT", "COMMAND_COUNT", "RSSI", "SENSOR_OK", "STATE"}

LNK_FIELDS = ["ID", "RECEIVED", "LOST", "LOSS_PCT", "RSSI", "AGO_MS", "REJECTED"]

STATE_NAMES = {0: "LAUNCH_PAD", 1: "ASCENT", 2: "APOGEE", 3: "PQ_RELEASE"}

# ---------------------------------------------------------------------
# Kilavuzdaki RESMI CSV sutunlari (Mission Guide 2027, Telemetry Format)
# Henuz olcmedigimiz alanlar (GNSS, gerilim...) bos birakilir; sutun yine
# de dosyada bulunur ki "dogru sutun basliklari" puani kaybedilmesin.
# ---------------------------------------------------------------------
CONTAINER_CSV = [
    "ID", "MISSION_TIME", "PACKET_COUNT", "COMMAND_COUNT", "MODE", "ALTITUDE",
    "PRESSURE", "TEMPERATURE", "BATT_V", "BATT_I", "MECH_STATE", "STATE",
    "CMD_ECHO",
]
POCKETQUBE_CSV = [
    "ID", "MODE", "MISSION_TIME", "PACKET_COUNT", "COMMAND_COUNT", "ALTITUDE",
    "TEMPERATURE", "PRESSURE", "VOLTAGE", "CURRENT", "GNSS_TIME",
    "GNSS_ALTITUDE", "GNSS_LATITUDE", "GNSS_LONGITUDE", "GNSS_SATS",
    "ROT_RATE_X", "ROT_RATE_Y", "ROT_RATE_Z", "ACCEL_X", "ACCEL_Y", "ACCEL_Z",
    "MAG_X", "MAG_Y", "MAG_Z", "SOLAR_1", "SOLAR_2", "MECH_STATE", "CMD_ECHO",
    "IMAGE_STABILIZATION", "SCIENCE_EXP",
]


def parse_line(line: str):
    """Bir satiri (tur, veri) ikilisine cevirir. Bozuk satirda None doner.

    ('TLM', dict) | ('LNK', dict) | ('ACK', list[str]) | ('INFO', str)
    """
    line = line.strip()
    if not line:
        return None
    if line.startswith("#"):
        return ("INFO", line[1:].strip())

    parts = line.split(",")
    kind = parts[0]

    if kind == "TLM":
        values = parts[1:]
        if len(values) != len(TLM_FIELDS):
            return None          # eksik/fazla sutun: seri hatta bozulma olmus
        d = dict(zip(TLM_FIELDS, values))
        try:
            for k in _FLOAT_FIELDS:
                d[k] = float(d[k])
            for k in _INT_FIELDS:
                d[k] = int(d[k])
        except ValueError:
            return None
        d["ROLE"] = d["ID"][-1:]          # "1000P" -> "P"
        return ("TLM", d)

    if kind == "LNK" and len(parts) - 1 == len(LNK_FIELDS):
        d = dict(zip(LNK_FIELDS, parts[1:]))
        try:
            d["RECEIVED"] = int(d["RECEIVED"])
            d["LOST"] = int(d["LOST"])
            d["LOSS_PCT"] = float(d["LOSS_PCT"])
            d["RSSI"] = int(d["RSSI"])
            d["AGO_MS"] = int(d["AGO_MS"])
            d["REJECTED"] = int(d["REJECTED"])
        except ValueError:
            return None
        d["ROLE"] = d["ID"][-1:]
        return ("LNK", d)

    if kind == "ACK" and len(parts) >= 3:
        return ("ACK", parts[1:])

    return ("INFO", line)


def to_csv_row(t: dict, role: str) -> list:
    """Bir telemetri sozlugunu resmi CSV satirina cevirir."""
    state = STATE_NAMES.get(t["STATE"], str(t["STATE"]))
    common = {
        "ID": t["ID"],
        "MODE": t["MODE"],
        "MISSION_TIME": f'{t["MISSION_TIME"]:.3f}',
        "PACKET_COUNT": t["PACKET_COUNT"],
        "COMMAND_COUNT": t["COMMAND_COUNT"],
        "ALTITUDE": f'{t["ALTITUDE"]:.1f}',
        "PRESSURE": f'{t["PRESSURE"]:.0f}',
        "TEMPERATURE": f'{t["TEMPERATURE"]:.1f}',
        "MECH_STATE": "0x" + t["MECH_STATE"],
        "STATE": state,
        "CMD_ECHO": t["CMD_ECHO"].replace(",", ""),
    }
    for k in ("ROT_RATE_X", "ROT_RATE_Y", "ROT_RATE_Z"):
        common[k] = f"{t[k]:.1f}"
    for k in ("ACCEL_X", "ACCEL_Y", "ACCEL_Z"):
        common[k] = f"{t[k]:.3f}"
    for k in ("MAG_X", "MAG_Y", "MAG_Z"):
        common[k] = f"{t[k]:.0f}"

    columns = CONTAINER_CSV if role == "C" else POCKETQUBE_CSV
    return [common.get(c, "") for c in columns]


@dataclass
class FlightRecorder:
    """Gelen her telemetriyi hem bellekte tutar hem de aninda diske yazar.

    Program cokse bile o ana kadarki veri 'kayitlar/<tarih>/' klasorunde kalir.
    """
    team_id: int
    base_dir: str
    rows: dict = field(default_factory=lambda: {"P": [], "C": []})

    def __post_init__(self):
        stamp = time.strftime("%Y%m%d_%H%M%S")
        self.session_dir = os.path.join(self.base_dir, stamp)
        os.makedirs(self.session_dir, exist_ok=True)
        self._raw = open(os.path.join(self.session_dir, "ham_seri_kayit.txt"),
                         "a", encoding="utf-8")
        self._live = {}

    def _live_writer(self, role):
        if role not in self._live:
            path = os.path.join(self.session_dir, self.file_name(role))
            f = open(path, "w", newline="", encoding="utf-8")
            w = csv.writer(f)
            w.writerow(CONTAINER_CSV if role == "C" else POCKETQUBE_CSV)
            self._live[role] = (f, w)
        return self._live[role]

    def file_name(self, role):
        return f"Flight_{self.team_id}{role}.csv"

    def raw(self, line: str):
        """Seri porttan gelen HER satiri zaman damgasiyla sakla (kara kutu)."""
        self._raw.write(f"{time.time():.3f} {line}\n")

    def add(self, t: dict):
        role = t["ROLE"]
        if role not in self.rows:
            return
        row = to_csv_row(t, role)
        self.rows[role].append(row)
        f, w = self._live_writer(role)
        w.writerow(row)

    def flush(self):
        self._raw.flush()
        for f, _ in self._live.values():
            f.flush()

    def export(self, folder: str) -> list:
        """Hakeme verilecek CSV'leri (USB bellege) yazar. Yazilan yollari doner."""
        written = []
        for role, columns in (("C", CONTAINER_CSV), ("P", POCKETQUBE_CSV)):
            path = os.path.join(folder, self.file_name(role))
            with open(path, "w", newline="", encoding="utf-8") as f:
                w = csv.writer(f)
                w.writerow(columns)
                w.writerows(self.rows[role])
            written.append(path)
        return written

    def close(self):
        self.flush()
        self._raw.close()
        for f, _ in self._live.values():
            f.close()


def load_pressure_profile(path: str) -> list:
    """Simulasyon basinc dosyasini okur.

    Yarisma dosyayi verecek; bicimi kesin bilinmedigi icin esnek okuyoruz:
    '#' ile baslayan satirlar yorum, diger her satirin SON sayisal alani basinc (Pa).
    Ornek satirlar:  101325   |   CMD,1000,SIMP,101325   |   0.0,101325
    """
    values = []
    with open(path, encoding="utf-8", errors="ignore") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            for token in reversed(line.replace(";", ",").split(",")):
                try:
                    values.append(float(token))
                    break
                except ValueError:
                    continue
    return values
