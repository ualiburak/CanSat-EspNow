"""
CanSat 2027 Yer Istasyonu (GCS) - ana pencere

Calistirma:
    python main.py            # normal
    python main.py --demo     # donanim olmadan, sahte ucusla dene

Yapi:
    link.py       -> ESP32 ile seri haberlesme (veya demo)
    telemetry.py  -> satir ayristirma + CSV kaydi
    main.py       -> bu dosya: pencere, grafikler, butonlar
"""
import os
import sys
import time
from collections import deque

# Bilgisayarda hem PySide6 hem PyQt6 kuruluysa (ApigTech arayuzu PyQt6 istiyor)
# pyqtgraph kendi basina PyQt6'yi secer. Biz pencereyi PySide6 ile aciyoruz;
# iki farkli Qt karisinca grafikler "QGuiApplication yok" der ve calismaz.
# Bu yuzden pyqtgraph'a, IMPORT ETMEDEN ONCE, hangi Qt'yi kullanacagini soyluyoruz.
os.environ.setdefault("PYQTGRAPH_QT_LIB", "PySide6")
import PySide6  # noqa: E402,F401  (once PySide6 yuklensin)
import pyqtgraph as pg  # noqa: E402
from PySide6.QtCore import Qt, QTimer, QUrl
from PySide6.QtGui import QColor, QDesktopServices, QFont
from PySide6.QtWidgets import (
    QApplication, QComboBox, QFileDialog, QGridLayout, QGroupBox, QHBoxLayout,
    QLabel, QLineEdit, QListWidget, QListWidgetItem, QMainWindow, QMessageBox,
    QPushButton, QTabWidget, QVBoxLayout, QWidget,
)

import config
from link import DemoLink, SerialLink, available_ports
from telemetry import STATE_NAMES, FlightRecorder, load_pressure_profile, parse_line

HERE = os.path.dirname(os.path.abspath(__file__))

# Acik tema (GS12: gunes altinda okunur)
pg.setConfigOption("background", "w")
pg.setConfigOption("foreground", "k")
pg.setConfigOptions(antialias=True)

AXIS_COLORS = ["#d62728", "#2ca02c", "#1f77b4"]   # X kirmizi, Y yesil, Z mavi


# ======================================================================
#  Grafik paneli: bir cihazin (P veya C) tum grafikleri
# ======================================================================
class PlotPanel(pg.GraphicsLayoutWidget):
    def __init__(self, plots):
        """plots: [(baslik, birim, [alan1, alan2, ...]), ...]"""
        super().__init__()
        self.t = deque(maxlen=config.PLOT_HISTORY)
        self.data = {}
        self.curves = {}
        for i, (title, unit, fields) in enumerate(plots):
            p = self.addPlot(row=i // 2, col=i % 2, title=f"<b>{title}</b>")
            p.setLabel("left", unit)
            p.setLabel("bottom", "Gorev zamani", units="s")
            p.showGrid(x=True, y=True, alpha=0.3)
            if len(fields) > 1:
                p.addLegend(offset=(5, 5))
            for j, f in enumerate(fields):
                color = AXIS_COLORS[j] if len(fields) > 1 else "#ff6a13"
                name = f[-1] if len(fields) > 1 else None   # "ACCEL_X" -> "X"
                self.curves[f] = p.plot(pen=pg.mkPen(color, width=2), name=name)
                self.data[f] = deque(maxlen=config.PLOT_HISTORY)

    def add(self, tlm):
        self.t.append(tlm["MISSION_TIME"])
        for f in self.data:
            self.data[f].append(tlm[f])

    def refresh(self):
        if not self.t:
            return
        t = list(self.t)
        for f, c in self.curves.items():
            c.setData(t, list(self.data[f]))

    def reset_data(self):
        # NOT: adi 'clear' olamaz; pyqtgraph'in kendi clear() metodunu ezer
        self.t.clear()
        for d in self.data.values():
            d.clear()
        self.refresh()


# ======================================================================
#  Cihaz durum kutusu
# ======================================================================
class DeviceStatus(QGroupBox):
    FIELDS = [
        ("link", "Baglanti"), ("rssi", "RSSI"), ("rx", "Alinan / kayip"),
        ("pkt", "Paket no"), ("mode", "Mod"), ("state", "Durum"),
        ("alt", "Irtifa"), ("cmd", "Komut sayisi"), ("echo", "Son komut"),
        ("sens", "Sensorler"),
    ]

    def __init__(self, title):
        super().__init__(title)
        grid = QGridLayout(self)
        self.values = {}
        for i, (key, label) in enumerate(self.FIELDS):
            grid.addWidget(QLabel(label + ":"), i, 0)
            v = QLabel("-")
            v.setTextInteractionFlags(Qt.TextSelectableByMouse)
            grid.addWidget(v, i, 1)
            self.values[key] = v
        self.last_rx = None      # bilgisayar saatiyle son TLM zamani

    def set(self, key, text, color=None):
        lbl = self.values[key]
        lbl.setText(str(text))
        lbl.setStyleSheet(f"color:{color}; font-weight:bold" if color else "")

    def on_tlm(self, t):
        self.last_rx = time.monotonic()
        self.set("pkt", t["PACKET_COUNT"])
        self.set("mode", "SIMULASYON" if t["MODE"] == "S" else "UCUS",
                 "#c0392b" if t["MODE"] == "S" else None)
        self.set("state", STATE_NAMES.get(t["STATE"], t["STATE"]))
        self.set("alt", f'{t["ALTITUDE"]:.1f} m')
        self.set("cmd", t["COMMAND_COUNT"])
        self.set("echo", t["CMD_ECHO"])
        s = t["SENSOR_OK"]
        txt = " ".join(f"{n}{'✓' if s & b else '✗'}" for n, b in (("BARO", 1), ("IMU", 2), ("MAG", 4)))
        self.set("sens", txt, None if s == 7 else "#c0392b")

    def on_lnk(self, d):
        self.set("rx", f'{d["RECEIVED"]} / {d["LOST"]}  (%{d["LOSS_PCT"]:.1f})',
                 "#c0392b" if d["LOSS_PCT"] > 5 else None)
        r = d["RSSI"]
        self.set("rssi", f"{r} dBm", "#27ae60" if r > -70 else ("#e67e22" if r > -85 else "#c0392b"))

    def tick(self):
        if self.last_rx is None:
            self.set("link", "Veri yok", "#7f8c8d")
            return
        age_ms = (time.monotonic() - self.last_rx) * 1000
        if age_ms < config.LINK_TIMEOUT_MS:
            self.set("link", "VAR", "#27ae60")
        else:
            self.set("link", f"KOPUK ({age_ms / 1000:.0f} s)", "#c0392b")


# ======================================================================
#  Ana pencere
# ======================================================================
class MainWindow(QMainWindow):
    ACK_COLORS = {"SENT": "#7f8c8d", "DELIVERED": "#e67e22", "EXECUTED": "#27ae60",
                  "FAILED": "#c0392b", "BUSY": "#c0392b"}

    def __init__(self, demo=False):
        super().__init__()
        self.setWindowTitle(f"CanSat 2027 Yer Istasyonu - Takim {config.TEAM_ID}")
        self.link = None
        self.recorder = FlightRecorder(config.TEAM_ID, os.path.join(HERE, "kayitlar"))
        self.ack_items = {}           # seq -> QListWidgetItem
        self.sim_values = []
        self.sim_index = 0

        root = QWidget()
        self.setCentralWidget(root)
        outer = QVBoxLayout(root)
        outer.addLayout(self._build_top_bar())

        body = QHBoxLayout()
        outer.addLayout(body, 1)

        # Sol: durum kutulari + komutlar
        left = QVBoxLayout()
        self.status = {"P": DeviceStatus("PocketQube"), "C": DeviceStatus("Konteyner")}
        left.addWidget(self.status["P"])
        left.addWidget(self.status["C"])
        left.addWidget(self._build_command_box(), 1)
        left_w = QWidget()
        left_w.setLayout(left)
        left_w.setFixedWidth(430)
        body.addWidget(left_w)

        # Orta: grafik sekmeleri
        self.plots = {
            "P": PlotPanel([
                ("Irtifa", "m", ["ALTITUDE"]),
                ("Sicaklik", "°C", ["TEMPERATURE"]),
                ("Basinc", "Pa", ["PRESSURE"]),
                ("Donus hizi", "°/s", ["ROT_RATE_X", "ROT_RATE_Y", "ROT_RATE_Z"]),
                ("Ivme", "m/s²", ["ACCEL_X", "ACCEL_Y", "ACCEL_Z"]),
                ("Manyetometre", "mG", ["MAG_X", "MAG_Y", "MAG_Z"]),
            ]),
            "C": PlotPanel([
                ("Irtifa", "m", ["ALTITUDE"]),
                ("Sicaklik", "°C", ["TEMPERATURE"]),
                ("Basinc", "Pa", ["PRESSURE"]),
            ]),
        }
        tabs = QTabWidget()
        tabs.addTab(self.plots["P"], "PocketQube")
        tabs.addTab(self.plots["C"], "Konteyner")
        body.addWidget(tabs, 1)

        # Zamanlayicilar
        self.poll_timer = QTimer(self, interval=50, timeout=self.poll_link)
        self.poll_timer.start()
        self.ui_timer = QTimer(self, interval=250, timeout=self.refresh_ui)
        self.ui_timer.start()
        self.sim_timer = QTimer(self, interval=1000, timeout=self.sim_step)   # GS8: 1 Hz

        if demo:
            self.connect_demo()

    # ------------------------------------------------------------------
    def _build_top_bar(self):
        bar = QHBoxLayout()
        bar.addWidget(QLabel("Port:"))
        self.port_box = QComboBox()
        self.port_box.setMinimumWidth(320)
        bar.addWidget(self.port_box)
        refresh = QPushButton("Yenile")
        refresh.clicked.connect(self.refresh_ports)
        bar.addWidget(refresh)
        self.connect_btn = QPushButton("Baglan")
        self.connect_btn.clicked.connect(self.toggle_connect)
        bar.addWidget(self.connect_btn)
        demo = QPushButton("Demo")
        demo.clicked.connect(self.connect_demo)
        bar.addWidget(demo)
        self.conn_label = QLabel("Bagli degil")
        bar.addWidget(self.conn_label)
        bar.addStretch(1)

        export = QPushButton("CSV'leri USB'ye kaydet")
        export.setStyleSheet("background:#ff6a13; color:white; font-weight:bold; padding:6px 14px")
        export.clicked.connect(self.export_csv)
        bar.addWidget(export)
        open_dir = QPushButton("Kayit klasoru")
        open_dir.clicked.connect(lambda: QDesktopServices.openUrl(
            QUrl.fromLocalFile(self.recorder.session_dir)))
        bar.addWidget(open_dir)
        self.refresh_ports()
        return bar

    def _build_command_box(self):
        box = QGroupBox("Komutlar")
        v = QVBoxLayout(box)

        row = QHBoxLayout()
        row.addWidget(QLabel("Hedef:"))
        self.target_box = QComboBox()
        self.target_box.addItem("PocketQube", "P")
        self.target_box.addItem("Konteyner", "C")
        row.addWidget(self.target_box, 1)
        v.addLayout(row)

        grid = QGridLayout()
        buttons = ["CAL", "ARM", "SIM ENABLE", "SIM ACTIVATE", "SIM DISABLE", "MEC"]
        for i, cmd in enumerate(buttons):
            b = QPushButton(cmd)
            b.setMinimumHeight(40)
            b.clicked.connect(lambda _=False, c=cmd: self.send_command(c))
            grid.addWidget(b, i // 2, i % 2)
        v.addLayout(grid)

        row = QHBoxLayout()
        self.cmd_edit = QLineEdit()
        self.cmd_edit.setPlaceholderText("Serbest komut (or. SIMP 101325)")
        self.cmd_edit.returnPressed.connect(self._send_free)
        row.addWidget(self.cmd_edit, 1)
        send = QPushButton("Gonder")
        send.clicked.connect(self._send_free)
        row.addWidget(send)
        v.addLayout(row)

        # Simulasyon dosyasi
        sim = QHBoxLayout()
        load = QPushButton("Basinc dosyasi")
        load.clicked.connect(self.load_sim_file)
        sim.addWidget(load)
        self.sim_btn = QPushButton("SIMP baslat")
        self.sim_btn.setEnabled(False)
        self.sim_btn.clicked.connect(self.toggle_sim)
        sim.addWidget(self.sim_btn)
        v.addLayout(sim)
        self.sim_label = QLabel("Dosya yuklenmedi")
        v.addWidget(self.sim_label)

        v.addWidget(QLabel("Komut gecmisi:"))
        self.cmd_log = QListWidget()
        self.cmd_log.setWordWrap(True)
        v.addWidget(self.cmd_log, 1)
        return box

    # ------------------------------------------------------------------
    #  Baglanti
    # ------------------------------------------------------------------
    def refresh_ports(self):
        self.port_box.clear()
        for dev, desc in available_ports():
            self.port_box.addItem(f"{dev}  -  {desc}", dev)

    def toggle_connect(self):
        if self.link:
            self.disconnect_link()
            return
        port = self.port_box.currentData()
        if not port:
            QMessageBox.warning(self, "Port yok", "Hicbir seri port bulunamadi. Kart takili mi?")
            return
        link = SerialLink(port, config.BAUD)
        try:
            link.start()
        except Exception as e:      # port baska programda (PlatformIO monitor) acik olabilir
            QMessageBox.critical(self, "Baglanamadi",
                                 f"{port} acilamadi:\n{e}\n\nPlatformIO seri monitoru acik mi?")
            return
        self._set_link(link, f"Bagli: {port}")

    def connect_demo(self):
        if self.link:
            self.disconnect_link()
        link = DemoLink(config.TEAM_ID)
        link.start()
        self._set_link(link, "DEMO (sahte veri)")

    def _set_link(self, link, label):
        self.link = link
        self.conn_label.setText(label)
        self.connect_btn.setText("Baglantiyi kes")
        for p in self.plots.values():
            p.reset_data()

    def disconnect_link(self):
        self.sim_timer.stop()
        self.sim_btn.setText("SIMP baslat")
        if self.link:
            self.link.stop()
        self.link = None
        self.conn_label.setText("Bagli degil")
        self.connect_btn.setText("Baglan")

    # ------------------------------------------------------------------
    #  Gelen satirlar
    # ------------------------------------------------------------------
    def poll_link(self):
        if not self.link:
            return
        for _ in range(500):          # tek seferde arayuzu dondurmayalim
            try:
                line = self.link.lines.get_nowait()
            except Exception:
                break
            self.recorder.raw(line)
            parsed = parse_line(line)
            if not parsed:
                continue
            kind, data = parsed
            if kind == "TLM":
                role = data["ROLE"]
                if role in self.plots:
                    self.recorder.add(data)
                    self.plots[role].add(data)
                    self.status[role].on_tlm(data)
            elif kind == "LNK" and data["ROLE"] in self.status:
                self.status[data["ROLE"]].on_lnk(data)
            elif kind == "ACK":
                self.on_ack(data)
        if not self.link.alive and self.link.error:
            self.conn_label.setText("BAGLANTI KOPTU")
            self.conn_label.setStyleSheet("color:#c0392b; font-weight:bold")

    def on_ack(self, parts):
        seq, status = parts[0], parts[1]
        if status == "SENT":
            role, text = parts[2], ",".join(parts[3:])
            item = QListWidgetItem(f"{time.strftime('%H:%M:%S')}  {role}: {text}  -  gonderildi")
            self.cmd_log.insertItem(0, item)
            self.ack_items[seq] = (item, f"{time.strftime('%H:%M:%S')}  {role}: {text}")
            # Cok uzamasin
            while self.cmd_log.count() > 200:
                self.cmd_log.takeItem(self.cmd_log.count() - 1)
        elif seq in self.ack_items:
            item, base = self.ack_items[seq]
            extra = {"DELIVERED": "ulasti", "EXECUTED": "ISLENDI ✓",
                     "FAILED": "BASARISIZ: " + ",".join(parts[2:]), "BUSY": "MESGUL"}
            item.setText(f"{base}  -  {extra.get(status, status)}")
            item.setForeground(QColor(self.ACK_COLORS.get(status, "#000")))
            if status in ("EXECUTED", "FAILED"):
                del self.ack_items[seq]
        elif status in ("BUSY", "FAILED"):
            item = QListWidgetItem(f"{time.strftime('%H:%M:%S')}  {status} {','.join(parts[2:])}")
            item.setForeground(QColor(self.ACK_COLORS[status]))
            self.cmd_log.insertItem(0, item)

    def refresh_ui(self):
        for p in self.plots.values():
            p.refresh()
        for s in self.status.values():
            s.tick()
        self.recorder.flush()

    # ------------------------------------------------------------------
    #  Komutlar
    # ------------------------------------------------------------------
    def send_command(self, text):
        if not self.link:
            QMessageBox.information(self, "Bagli degil", "Once yer istasyonuna baglanin.")
            return
        role = self.target_box.currentData()
        self.link.send_line(f"{role}:{text}")

    def _send_free(self):
        text = self.cmd_edit.text().strip()
        if text:
            self.send_command(text)
            self.cmd_edit.clear()

    # ------------------------------------------------------------------
    #  Simulasyon (GS8): dosyadaki basinclari 1 Hz'de SIMP olarak gonder
    # ------------------------------------------------------------------
    def load_sim_file(self):
        path, _ = QFileDialog.getOpenFileName(self, "Basinc profili", HERE,
                                              "Metin/CSV (*.txt *.csv);;Tum dosyalar (*)")
        if not path:
            return
        self.sim_values = load_pressure_profile(path)
        self.sim_index = 0
        self.sim_label.setText(f"{os.path.basename(path)}: {len(self.sim_values)} deger")
        self.sim_btn.setEnabled(bool(self.sim_values))

    def toggle_sim(self):
        if self.sim_timer.isActive():
            self.sim_timer.stop()
            self.sim_btn.setText("SIMP baslat")
        else:
            self.sim_timer.start()
            self.sim_btn.setText("SIMP durdur")

    def sim_step(self):
        if self.sim_index >= len(self.sim_values):
            self.toggle_sim()
            self.sim_label.setText("Simulasyon dosyasi bitti")
            return
        value = self.sim_values[self.sim_index]
        self.sim_index += 1
        self.send_command(f"SIMP {value:.0f}")
        self.sim_label.setText(f"SIMP {self.sim_index}/{len(self.sim_values)}: {value:.0f} Pa")

    # ------------------------------------------------------------------
    def export_csv(self):
        folder = QFileDialog.getExistingDirectory(self, "USB bellegi secin")
        if not folder:
            return
        try:
            paths = self.recorder.export(folder)
        except OSError as e:
            QMessageBox.critical(self, "Kaydedilemedi", str(e))
            return
        QMessageBox.information(self, "Kaydedildi", "\n".join(paths))

    def closeEvent(self, event):
        # Once zamanlayicilari durdur: pencere silinirken grafige yazmaya calismasinlar
        self.poll_timer.stop()
        self.ui_timer.stop()
        self.disconnect_link()
        self.recorder.close()
        super().closeEvent(event)


def main():
    app = QApplication(sys.argv)
    font = QFont()
    font.setPointSize(config.FONT_PT)
    app.setFont(font)
    win = MainWindow(demo="--demo" in sys.argv)
    win.resize(1600, 950)
    win.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
