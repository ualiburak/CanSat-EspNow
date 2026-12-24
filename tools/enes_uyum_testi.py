"""
enes_uyum_testi.py - Yer istasyonu ESP32'sinin (ground_station_enes) cikisini,
Enes'in kendi protokol tanimiyla (YerIstasyonu_Simulasyon/cansat_gs/protocol.py)
satir satir denetler.

Enes'in klasorunde HICBIR SEYI degistirmez; sadece protocol.py'yi okur/import eder.

Kullanim (PlatformIO monitoru ve gs_gui.py KAPALI olmali, port tek programa acilir):

    python tools/enes_uyum_testi.py COM7                # 10 sn dinle, raporla
    python tools/enes_uyum_testi.py COM7 --sure 20
    python tools/enes_uyum_testi.py COM7 --komut "MEC,BOOM,ON"   # bir komut da dene

Cikti: her satir turu icin sayi, gecersiz satirlarin nedeni, ilk gecerli
TLM-P paketinin alan alan tablosu ve komutun TXR / CMD_ECHO sonucu.
"""
import argparse
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ENES_DIR = os.path.normpath(os.path.join(
    HERE, "..", "..", "ApigTech-Uydu-Yazilim", "YerIstasyonu_Simulasyon"))


def load_protocol():
    if not os.path.isdir(os.path.join(ENES_DIR, "cansat_gs")):
        sys.exit(f"Enes'in klasoru bulunamadi: {ENES_DIR}")
    sys.path.insert(0, ENES_DIR)
    from cansat_gs import protocol  # noqa: E402  (salt okunur kullanim)
    return protocol


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port", help="yer istasyonu ESP32'sinin portu (or. COM7)")
    ap.add_argument("--sure", type=float, default=10.0, help="dinleme suresi (s)")
    ap.add_argument("--komut", help="P'ye gonderilecek komut, or. 'MEC,BOOM,ON' ya da 'SIM,ENABLE'")
    a = ap.parse_args()

    proto = load_protocol()
    import serial

    ser = serial.Serial()
    ser.port, ser.baudrate, ser.timeout = a.port, 115200, 0.2
    ser.dtr = ser.rts = False          # Enes'in SerialLink'i gibi: portu acmak karti resetlemesin
    ser.open()

    counts = {"RX": 0, "TXR": 0, "BR": 0, "GECERSIZ": 0}
    errors = []
    first_tlm = None
    last_tlm = None
    txr = None
    sent_seq = 4242
    sent_at = None
    expected_echo = None

    t0 = time.time()
    buf = b""
    while time.time() - t0 < a.sure:
        buf += ser.read(4096)
        # 2. saniyede komutu gonder (kopru BR yollamaya baslamis olsun)
        if a.komut and sent_at is None and time.time() - t0 > 2:
            parts = [x.strip() for x in a.komut.split(",") if x.strip()]
            line = proto.build_command("P", parts[0], parts[1:])
            name, args = proto.normalize_command("P", parts[0], parts[1:])
            expected_echo = proto.echo_of(name, args)
            ser.write((proto.format_tx(sent_seq, "P", line) + "\n").encode("ascii"))
            sent_at = time.time()
            print(f">> TX,{sent_seq},P,{line}   (beklenen CMD_ECHO: {expected_echo})")
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            text = raw.decode("ascii", "replace").strip()
            if not text:
                continue
            try:
                msg = proto.parse_bridge_line(text)
                if msg.kind == "RX":
                    tlm = proto.parse_telemetry(msg.payload)
                    first_tlm = first_tlm or tlm
                    last_tlm = tlm
                elif msg.kind == "TXR" and msg.seq == sent_seq:
                    txr = msg.ok
                counts[msg.kind] += 1
            except proto.ProtocolError as e:
                counts["GECERSIZ"] += 1
                if len(errors) < 5:
                    errors.append(f"{e}  <-  {text[:90]}")
    ser.close()

    print(f"\n{a.sure:.0f} sn'de: RX={counts['RX']}  TXR={counts['TXR']}  BR={counts['BR']}  "
          f"GECERSIZ={counts['GECERSIZ']}")
    print(f"  Beklenen: RX ~{4 * a.sure:.0f} (4 Hz), BR ~{a.sure:.0f} (1 Hz), GECERSIZ 0 "
          f"(acilista ESP32'nin kendi mesajlari 1-2 tane olabilir)")
    for e in errors:
        print("  GECERSIZ:", e)
    if first_tlm:
        print(f"\nIlk gecerli {proto.SOURCE_NAMES[first_tlm.source]} paketi (Enes'in decode_table'i ile):")
        for name, value, unit, _ in proto.decode_table(first_tlm):
            print(f"  {name:28s} {value:>14s} {unit}")
    if a.komut:
        print(f"\nKomut: TXR = {'OK' if txr else ('FAIL' if txr is False else 'GELMEDI')}", end="")
        if last_tlm:
            echo = last_tlm.values["CMD_ECHO"]
            print(f", son CMD_ECHO = {echo} -> {'ONAYLANDI' if echo == expected_echo else 'eslesmedi'}")
        else:
            print()


if __name__ == "__main__":
    main()
