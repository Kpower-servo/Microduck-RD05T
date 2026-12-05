# -*- coding: utf-8 -*-
"""XL330 / RD05T (Dynamixel 2.0) adapter matching FeetechBus interface for servo-web."""
import struct
import threading
import time
import serial
import dxl2

BROADCAST = dxl2.BROADCAST
WRITE, REBOOT, SYNC_WRITE = 0x03, 0x08, 0x83
INSTR_NAMES = {0x01: "PING", 0x02: "READ", 0x03: "WRITE", 0x08: "REBOOT", 0x82: "SYNC_READ", 0x83: "SYNC_WRITE"}
STATUS_BITS = {0: "电压", 1: "磁编码", 2: "过热", 4: "电击", 5: "过载"}
REGISTERS = {
    0: ("型号", 2, "EEPROM"), 6: ("固件版本", 1, "EEPROM"), 7: ("ID", 1, "EEPROM"),
    8: ("波特率(3=1M)", 1, "EEPROM"), 9: ("返回延迟", 1, "EEPROM"), 11: ("控制模式", 1, "EEPROM"),
    20: ("HomingOffset", 4, "EEPROM"), 63: ("Shutdown", 1, "EEPROM"),
    64: ("扭矩开关", 1, "RAM"), 65: ("LED", 1, "RAM"),
    108: ("ProfileAcc", 4, "RAM"), 112: ("ProfileVel", 4, "RAM"), 116: ("目标位置", 4, "RAM"),
    126: ("当前电流mA", 2, "只读"), 132: ("当前位置", 4, "只读"),
    144: ("输入电压0.1V", 2, "只读"), 146: ("温度C", 1, "只读"),
}
DUMP_END = 147

def hexs(data):
    return " ".join(f"{b:02x}" for b in data)

def sign15(v):
    v = int(v)
    if v < 0:
        return v
    return -(v & 0x7FFF) if (v & 0x8000) else v

def sign10(v):
    v = int(v)
    return -(v & 0x3FF) if (v & 0x400) else v

def _enc_sm(v):
    v = int(v)
    return (0x8000 | (-v & 0x7FFF)) if v < 0 else (v & 0x7FFF)

class BusError(Exception):
    pass

class BusTimeout(BusError):
    pass

class FeetechBus:
    def __init__(self, port, baud=1_000_000, timeout=0.004, ser=None):
        self.ser = ser or serial.Serial(port, baud, timeout=timeout)
        self._io = threading.Lock()
        self.timeout = 0.25
        self.trace = None
        self.trace_skip = ()
        self.stats = {"tx": 0, "rx_ok": 0, "timeout": 0, "bad_checksum": 0, "bad_id": 0}
        self._vt_cache = {}
        self._goal_cache = {}
        self._vt_tick = 0

    def close(self):
        self.ser.close()

    def _txrx(self, tx, expect_ids, expect_lens, wait=True):
        parser = dxl2.StatusParser()
        replies = {}
        with self._io:
            self.ser.reset_input_buffer()
            self.stats["tx"] += 1
            if self.ser.write(tx) != len(tx):
                raise BusError("串口写入不完整")
            if not wait:
                return replies
            deadline = time.monotonic() + self.timeout
            while time.monotonic() < deadline:
                chunk = self.ser.read(min(max(getattr(self.ser, "in_waiting", 0), 1), 2048))
                if not chunk:
                    continue
                for sid, err, payload, _raw in parser.feed(chunk):
                    if sid not in expect_ids or sid in replies:
                        continue
                    if err == 0 and expect_lens.get(sid) is not None and len(payload) != expect_lens[sid]:
                        continue
                    replies[sid] = (err, payload)
                    self.stats["rx_ok"] += 1
                if len(replies) == len(expect_ids):
                    break
        if parser.bad:
            self.stats["bad_checksum"] += parser.bad
        if wait and len(replies) < len(expect_ids):
            self.stats["timeout"] += len(expect_ids) - len(replies)
        return replies

    def ping(self, sid):
        r = self._txrx(dxl2.packet(sid, dxl2.PING), {sid}, {sid: 3}).get(sid)
        return r[0] if r else None

    def _dxl_read(self, sid, addr, n):
        r = self._txrx(dxl2.packet(sid, dxl2.READ, struct.pack("<HH", addr, n)), {sid}, {sid: n}).get(sid)
        if not r:
            raise BusTimeout(f"#{sid} 读 {addr}({n}) 超时")
        if r[0] != 0:
            raise BusError(f"#{sid} status_error=0x{r[0]:02x}")
        return r

    def _dxl_write(self, sid, addr, data, wait=True):
        tx = dxl2.packet(sid, WRITE, struct.pack("<H", addr) + bytes(data))
        if not wait or sid == BROADCAST:
            self._txrx(tx, set(), {}, wait=False)
            return 0
        r = self._txrx(tx, {sid}, {sid: 0}).get(sid)
        if not r:
            raise BusTimeout(f"#{sid} 写 {addr} 超时")
        if r[0] != 0:
            raise BusError(f"#{sid} 写 {addr} 错误 0x{r[0]:02x}")
        return 0

    def _dxl_sync_read(self, ids, addr, n):
        ids = list(ids)
        if not ids:
            return {}
        tx = dxl2.packet(BROADCAST, dxl2.SYNC_READ, struct.pack("<HH", addr, n) + bytes(ids))
        return self._txrx(tx, set(ids), {sid: n for sid in ids})

    def _dxl_sync_write(self, addr, length, id_values):
        if not id_values:
            return
        params = bytearray(struct.pack("<HH", addr, length))
        for sid, val in id_values:
            params.append(sid)
            params.extend(val)
        self._txrx(dxl2.packet(BROADCAST, SYNC_WRITE, bytes(params)), set(), {}, wait=False)

    def read(self, sid, addr, n):
        if addr == 0 and n == 5:
            _, p = self._dxl_read(sid, 0, 7)
            return (0, bytes([0, p[6], p[0], p[1], 0]))
        return self._dxl_read(sid, addr, n)

    def write(self, sid, addr, data, wait=True):
        return self._dxl_write(sid, addr, data, wait=wait)

    def read_u8(self, sid, addr):
        if addr == 18:
            return 0x0C
        if addr == 55:
            return 1
        if addr == 40:
            return self._dxl_read(sid, 64, 1)[1][0]
        return self._dxl_read(sid, addr, 1)[1][0]

    def write_u8(self, sid, addr, v):
        if addr == 40:
            return self._dxl_write(sid, 64, [v & 0xFF])
        if addr == 41:
            acc = 0 if (v & 0xFF) == 0 else max(1, (v & 0xFF) * 2)
            return self._dxl_write(sid, 108, struct.pack("<I", acc))
        return self._dxl_write(sid, addr, [v & 0xFF])

    def read_u16(self, sid, addr):
        if addr == 31:
            v = struct.unpack("<i", self._dxl_read(sid, 20, 4)[1])[0]
            return _enc_sm(v)
        if addr == 42:
            v = struct.unpack("<i", self._dxl_read(sid, 116, 4)[1])[0]
            return _enc_sm(v)
        if addr == 56:
            v = struct.unpack("<i", self._dxl_read(sid, 132, 4)[1])[0]
            return _enc_sm(v)
        return struct.unpack("<H", self._dxl_read(sid, addr, 2)[1])[0]

    def write_u16(self, sid, addr, v):
        if addr == 31:
            return self._dxl_write(sid, 20, struct.pack("<i", sign15(v)))
        if addr == 42:
            g = sign15(v)
            self._goal_cache[sid] = g
            return self._dxl_write(sid, 116, struct.pack("<i", g))
        if addr == 46:
            sps = sign15(v)
            vel = 0 if sps == 0 else max(1, int(round(abs(sps) / 15.63)))
            return self._dxl_write(sid, 112, struct.pack("<I", vel))
        return self._dxl_write(sid, addr, struct.pack("<H", v & 0xFFFF))

    def sync_read(self, ids, addr, n):
        if addr == 40 and n == 1:
            return self._dxl_sync_read(ids, 64, 1)
        if addr == 42 and n == 2:
            raw = self._dxl_sync_read(ids, 116, 4)
            return {sid: ((v[0], struct.pack("<H", _enc_sm(struct.unpack("<i", v[1])[0]))) if v and v[0] == 0 else None) for sid, v in raw.items()}
        return self._dxl_sync_read(ids, addr, n)

    def sync_write(self, addr, length, id_values):
        if addr == 40 and length == 1:
            return self._dxl_sync_write(64, 1, id_values)
        if addr == 42 and length == 2:
            items = []
            for i, d in id_values:
                g = sign15(struct.unpack("<H", d)[0])
                self._goal_cache[i] = g
                items.append((i, struct.pack("<i", g)))
            return self._dxl_sync_write(116, 4, items)
        if addr == 41 and length == 1:
            return self._dxl_sync_write(108, 4, [(i, struct.pack("<I", 0 if d[0] == 0 else max(1, d[0] * 2))) for i, d in id_values])
        if addr == 46 and length == 2:
            items = []
            for i, d in id_values:
                sps = sign15(struct.unpack("<H", d)[0])
                items.append((i, struct.pack("<I", 0 if sps == 0 else max(1, int(round(abs(sps) / 15.63))))))
            return self._dxl_sync_write(112, 4, items)
        if addr == 41 and length == 7:
            pv_items, gp_items = [], []
            for i, d in id_values:
                acc_b, pos_u, _t, vel_u = struct.unpack("<BHHH", d)
                acc = 0 if acc_b == 0 else max(1, acc_b * 2)
                sps = sign15(vel_u)
                vel = 0 if sps == 0 else max(1, int(round(abs(sps) / 15.63)))
                g = sign15(pos_u)
                self._goal_cache[i] = g
                pv_items.append((i, struct.pack("<II", acc, vel)))
                gp_items.append((i, struct.pack("<i", g)))
            self._dxl_sync_write(108, 8, pv_items)
            return self._dxl_sync_write(116, 4, gp_items)
        return self._dxl_sync_write(addr, length, id_values)

    def unlock(self, sid):
        return 0

    def lock(self, sid):
        return 0

    def reboot(self, sid):
        self._txrx(dxl2.packet(sid, REBOOT), set(), {}, wait=False)

    def calibrate_to(self, sid, value=None):
        return 0

    def state(self, sid):
        return self.states([sid]).get(sid)

    def states(self, ids):
        ids = list(ids)
        raw = self._dxl_sync_read(ids, 124, 12)
        self._vt_tick += 1
        if self._vt_tick % 20 == 1:
            vt = self._dxl_sync_read(ids, 144, 3)
            for sid, res in vt.items():
                if res and res[0] == 0 and len(res[1]) == 3:
                    v10, temp = struct.unpack("<HB", res[1])
                    self._vt_cache[sid] = (v10 / 10.0, temp)
        out = {}
        for sid in ids:
            res = raw.get(sid)
            if not res or res[0] != 0 or len(res[1]) != 12:
                out[sid] = None
                continue
            pwm, cur, vel, pos = struct.unpack("<hhii", res[1])
            volt, temp = self._vt_cache.get(sid, (7.4, 35))
            out[sid] = {
                "err": res[0], "pos": pos, "speed": vel, "load": pwm,
                "volt": volt, "temp": temp, "status": 0, "moving": 1 if abs(vel) > 0 else 0,
                "goal": self._goal_cache.get(sid, pos), "current_ma": float(cur), "status_text": "",
            }
        return out

    def dump(self, sid):
        rows = []
        raw = bytearray(DUMP_END)
        for addr in sorted(REGISTERS):
            name, size, area = REGISTERS[addr]
            _, data = self._dxl_read(sid, addr, size)
            raw[addr:addr + size] = data
            fmt = {1: "<B", 2: "<H", 4: "<i"}[size]
            if addr in (0, 108, 112):
                fmt = {2: "<H", 4: "<I"}[size]
            rows.append({"addr": addr, "name": name, "area": area, "size": size, "value": struct.unpack(fmt, data)[0]})
        return {"rows": rows, "raw": list(raw)}

    def set_id(self, old, new):
        self._dxl_write(old, 64, [0])
        self._dxl_write(old, 7, [new & 0xFF], wait=False)
        time.sleep(0.05)