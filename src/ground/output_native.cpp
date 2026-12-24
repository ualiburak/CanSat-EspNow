// =====================================================================
//  output_native.cpp  -  Bizim GCS'imizin (gcs/main.py) bekledigi satirlar
// =====================================================================
#include "output.h"
#include "config.h"

void outBanner() {
  Serial.println("# TLM,ID,MODE,MISSION_TIME,PACKET_COUNT,COMMAND_COUNT,ALTITUDE,TEMPERATURE,PRESSURE,"
                 "ROT_RATE_X,ROT_RATE_Y,ROT_RATE_Z,ACCEL_X,ACCEL_Y,ACCEL_Z,MAG_X,MAG_Y,MAG_Z,"
                 "CMD_ECHO,RSSI,SENSOR_OK,STATE,MECH_STATE");
  Serial.println("# Komut yazip Enter'a bas (ornek: CAL veya P:CAL)");
}

void outTelemetry(char role, const TelemetryPacket &p, int rssi) {
  // NOT: Serial.printf'te %f float icin, %lu uint32_t icin.
  Serial.printf("TLM,%d%c,%c,%.3f,%lu,%u,%.1f,%.1f,%.0f,"
                "%.1f,%.1f,%.1f,%.3f,%.3f,%.3f,%.0f,%.0f,%.0f,%s,%d,%u,%u,%02X\n",
                p.hdr.team_id, role, p.mode,
                p.mission_time_ms / 1000.0, (unsigned long)p.packet_count, p.command_count,
                p.altitude_m, p.temperature_c, p.pressure_pa,
                p.gyro_dps[0], p.gyro_dps[1], p.gyro_dps[2],
                p.accel_ms2[0], p.accel_ms2[1], p.accel_ms2[2],
                p.mag_mgauss[0], p.mag_mgauss[1], p.mag_mgauss[2],
                p.cmd_echo, rssi, p.sensor_ok, p.state, p.mech_state);
}

void outLinkStats(char role, uint32_t received, uint32_t lost, float lossPct,
                  int rssi, long agoMs, uint32_t rejected) {
  // LNK,ID,alinan,kayip,kayip%,son_rssi,son_paketten_beri_ms,yabanci_paket
  Serial.printf("LNK,%d%c,%lu,%lu,%.1f,%d,%ld,%lu\n", TEAM_ID, role,
                (unsigned long)received, (unsigned long)lost, lossPct,
                rssi, agoMs, (unsigned long)rejected);
}

void outCmdSent(uint16_t seq, char role, const char *text) {
  Serial.printf("ACK,%u,SENT,%c,%s\n", seq, role, text);
}
void outCmdDelivered(uint16_t seq, const char *, uint8_t attempts) {
  Serial.printf("ACK,%u,DELIVERED,%u\n", seq, attempts);
}
void outCmdExecuted(uint16_t seq, const char *) {
  Serial.printf("ACK,%u,EXECUTED\n", seq);
}
void outCmdFailed(uint16_t seq, const char *, const char *reason) {
  Serial.printf("ACK,%u,FAILED,%s\n", seq, reason);
}
void outCmdBusy(const char *) {
  Serial.println("ACK,0,BUSY");
}
void outUnknownTarget(char role, const char *) {
  Serial.printf("ACK,0,FAILED,UNKNOWN_TARGET_%c\n", role);
}

bool outHandleLocal(const char *) { return false; }   // bizim GCS'te yerel komut yok

// Bu bicimde girdi zaten cekirdegin anladigi sekilde; periyodik is yok.
bool outPreprocessInput(String &) { return true; }
void outTick() {}
