#!/usr/bin/env python3
"""A stand-in for a WH-CH720N, on a local port instead of Bluetooth.

    headset.py PORT LOG             serve; every command received goes to LOG as hex
    headset.py PORT -c EVENT      make something happen: button, battery 15,
                                    track TITLE|ALBUM|ARTIST, volume 9, drop,
                                    mute (stop answering), alert 08, send HEX

Table 1 below is what a real CH720N (firmware 1.0.8) reports, as published in
github.com/skaka/sony-headphones-linux. Table 2 and the general setting have
not been published for this model: those are what its sibling models report.
"""
import select, socket, sys, time

T1, T2, ACK = 0x0C, 0x0E, 0x01
FUNCTIONS1 = [0x10, 0x12, 0x13, 0x14, 0x20, 0x23, 0x24, 0x27, 0x32, 0x50, 0x69, 0x6B,
              0x70, 0x90, 0x93, 0xA1, 0xC1, 0xC2, 0xD1, 0xE1, 0xE2, 0xF4, 0xF9]
FUNCTIONS2 = [0x32, 0x42]
PRESETS = {0x00: [10, 10, 10, 10, 10, 10], 0x10: [10, 9, 12, 13, 15, 17],
           0x11: [18, 13, 9, 11, 13, 14], 0x12: [8, 8, 9, 10, 7, 5],
           0x13: [6, 9, 10, 8, 6, 4], 0x14: [10, 13, 15, 12, 11, 8],
           0x15: [10, 10, 10, 12, 15, 18], 0x16: [17, 10, 10, 10, 10, 10],
           0x17: [0, 14, 13, 12, 10, 0], 0xA0: [14, 11, 10, 9, 12, 13],
           0xA1: [10] * 6, 0xA2: [10] * 6}


def pstr(s):
    b = s.encode()[:127]
    return bytes([len(b)]) + b


def pack(kind, seq, payload):
    raw = bytes([kind, seq]) + len(payload).to_bytes(4, "big") + payload
    raw += bytes([sum(raw) & 255])
    out = bytearray(b"\x3e")
    for b in raw:
        out += bytes([0x3D, b & 0xEF]) if b in (0x3C, 0x3D, 0x3E) else bytes([b])
    return bytes(out + b"\x3c")


def unpack(frame):
    raw, it = bytearray(), iter(frame)
    for b in it:
        raw.append(next(it) | 0x10 if b == 0x3D else b)
    n = int.from_bytes(raw[2:6], "big")
    assert len(raw) == n + 7, "bad length"
    assert sum(raw[:-1]) & 255 == raw[-1], "bad checksum"
    return raw[0], raw[1], bytes(raw[6:-1])


class Headset:
    def __init__(self):
        self.battery, self.charging, self.codec = 82, 0, 0x10
        self.nc = [1, 0, 0, 14]             # on, mode, voice, level
        self.button, self.eq, self.dsee, self.prior = 2, 0xA0, 1, 0
        self.multi, self.assistant = 0, 0x31    # 0 is on
        self.apo, self.guide, self.guidevol = [0x04, 0x04], 0, 0
        self.volume, self.playing = 18, 1
        self.track = ["Teardrop", "Mezzanine", "Massive Attack"]
        self.pairing = 0
        self.devices = [["AA:BB:CC:00:00:01", 1, "thinkpad"], ["AA:BB:CC:00:00:02", 2, "Pixel 8"],
                        ["AA:BB:CC:00:00:03", 0, "Living room TV"]]
        self.alert = None
        self.new_link()

    def new_link(self):
        self.seq, self.out, self.sent, self.tries, self.off, self.mute = 0, [], 0, 0, False, False

    def say(self, table, *parts):
        self.out.append((table, b"".join(p if isinstance(p, bytes) else bytes([p]) for p in parts)))

    def ncasm(self, cmd): self.say(T1, cmd, 0x17, 1, bytes(self.nc))
    def eqparam(self, cmd): self.say(T1, cmd, 0, self.eq, 6, bytes(PRESETS[self.eq]))
    def names(self, cmd): self.say(T1, cmd, 1, *[b"\x02" + pstr(t) for t in self.track], b"\x01\x00")

    def devs(self, cmd):
        self.say(T2, cmd, 2, len(self.devices),
                 *[a.encode() + bytes([c]) + b"\x5a\x02\x0c" + pstr(n) for a, c, n in self.devices], 1)

    def ask(self, msg, then):
        self.alert = (msg, then)
        self.say(T1, 0x99, 0, msg, 1)

    def drop(self): self.off = True

    def handle(self, table, p):
        c, k = p[0], p[1] if len(p) > 1 else None
        if table == T2:
            return self.handle2(c, k, p)
        if c == 0x00: self.say(T1, bytes.fromhex("0100030010020000"))
        elif c == 0x02: self.say(T1, 3, 0, 0x23, pstr("AA:BB:CC:DD:EE:FF"))
        elif c == 0x04 and k == 1: self.say(T1, 5, 1, pstr("WH-CH720N"))
        elif c == 0x04 and k == 2: self.say(T1, 5, 2, pstr("1.0.8"))
        elif c == 0x04 and k == 3: self.say(T1, 5, 3, 0, 1)
        elif c == 0x06: self.say(T1, 7, 0, len(FUNCTIONS1), *[bytes([f, 0xFF]) for f in FUNCTIONS1])
        elif c == 0x12 and k == 2: self.say(T1, 0x13, 2, self.codec)
        elif c == 0x20 and k == 4: self.say(T1, 0x21, 4, bytes.fromhex("050400010211"))
        elif c == 0x22 and k == 0: self.say(T1, 0x23, 0, self.battery, self.charging)
        elif c == 0x24 and p == b"\x24\x03\x01": self.drop()
        elif c == 0x26 and k == 4: self.say(T1, 0x27, 4, bytes(self.apo))
        elif c == 0x28 and k == 4:
            self.apo = list(p[2:4])
            self.say(T1, 0x29, 4, bytes(self.apo))
        elif c == 0x50: self.say(T1, 0x51, 0, 6, 21, len(PRESETS), *[bytes([i, 0]) for i in PRESETS])
        elif c == 0x52: self.say(T1, 0x53, 0, 0)
        elif c == 0x56: self.eqparam(0x57)
        elif c == 0x58 and k == 0:
            assert p[3] == len(p) - 4 and p[3] in (0, 6), "bad equalizer"
            if p[3]:                        # levels always land in the custom slot
                assert max(p[4:]) <= 20, "bad level"
                self.eq = p[2] if p[2] >= 0xA0 else 0xA0
                PRESETS[self.eq] = list(p[4:])
            elif p[2] in PRESETS:
                self.eq = p[2]
            self.eqparam(0x59)
        elif c == 0x5A: self.say(T1, 0x5B, 0, 0)
        elif c == 0x66 and k == 0x17: self.ncasm(0x67)
        elif c == 0x66 and k == 0x30: self.say(T1, 0x67, 0x30, self.button)
        elif c == 0x68 and k == 0x17:
            assert len(p) == 7 and p[2] < 2 and p[3] < 2 and p[4] < 2 and p[5] < 2 and p[6] <= 20, "bad mode"
            self.nc = list(p[3:7])
            self.ncasm(0x69)
        elif c == 0x68 and k == 0x30:
            self.button = p[2]
            self.say(T1, 0x69, 0x30, self.button)
        elif c == 0x94: pass
        elif c == 0x98:
            if self.alert and p[2] == self.alert[0]:
                then, self.alert = self.alert[1], None
                if p[3] == 1:
                    then()
        elif c == 0xA2: self.say(T1, 0xA3, 1, 0, self.playing, 0)
        elif c == 0xA4 and k == 1:
            if p[3] in (1, 7):
                self.playing = 2 if p[3] == 1 else 1
            elif p[3] in (2, 3):
                self.track = ["Next song" if p[3] == 2 else "Previous song", "Mezzanine", "Massive Attack"]
                self.names(0xA9)
            self.say(T1, 0xA5, 1, 0, self.playing, 0)
        elif c == 0xA6 and k == 1: self.names(0xA7)
        elif c == 0xA6 and k == 0x20: self.say(T1, 0xA7, 0x20, self.volume)
        elif c == 0xA8 and k == 0x20:
            self.volume = p[2]
            self.say(T1, 0xA9, 0x20, self.volume)
        elif c == 0xC4: pass
        elif c == 0xD0: self.say(T1, 0xD1, k, 0, 1, pstr("MULTIPOINT_SETTING"),
                                 pstr("MULTIPOINT_SETTING_SUMMARY"))
        elif c == 0xD6: self.say(T1, 0xD7, k, 0, self.multi)
        elif c == 0xD8:
            def go(v=p[3]):
                self.multi = v
                self.say(T1, 0xD9, k, 0, v)
                self.drop()
            self.ask(7, go)
        elif c == 0xE0: self.say(T1, 0xE1, 1, 1)
        elif c == 0xE2: self.say(T1, 0xE3, k, 0)
        elif c == 0xE6: self.say(T1, 0xE7, k, self.dsee if k else self.prior)
        elif c == 0xE8 and k == 1:
            self.dsee = p[2]
            self.say(T1, 0xE9, 1, self.dsee)
        elif c == 0xE8 and k == 0:
            def go(v=p[2]):
                self.prior = v
                self.say(T1, 0xE9, 0, v)
                self.drop()
            self.ask(0, go)
        elif c == 0xF0: self.say(T1, 0xF1, 4, bytes.fromhex("0004303132ff"))
        elif c == 0xF2: self.say(T1, 0xF3, 4, 0)
        elif c == 0xF6: self.say(T1, 0xF7, 4, self.assistant)
        elif c == 0xF8 and k == 4:
            self.assistant = p[2]
            self.say(T1, 0xF9, 4, self.assistant)
        elif c == 0xF8 and k == 9:
            self.nc, self.eq, self.dsee = [1, 0, 0, 20], 0, 1
            self.say(T1, 0xF9, 9, 0)
        else: raise AssertionError("unknown command")

    def handle2(self, c, k, p):
        if c == 0x06: self.say(T2, 7, 0, len(FUNCTIONS2), *[bytes([f, 0xFF]) for f in FUNCTIONS2])
        elif c == 0x32: self.say(T2, 0x33, k, self.pairing, 0)
        elif c == 0x34:
            self.pairing = p[2]
            self.say(T2, 0x35, k, self.pairing, 0)
        elif c == 0x36: self.devs(0x37)
        elif c == 0x3C:
            assert len(p) == 20, "bad address"
            addr = p[3:].decode()
            for d in list(self.devices):
                if d[0] == addr:
                    if p[2] == 2: self.devices.remove(d)
                    else: d[1] = 2 if p[2] else 0
            self.say(T2, 0x3D, k, p[2], p[2] << 4, addr.encode())
            self.devs(0x39)
        elif c == 0x46: self.say(T2, 0x47, k, self.guidevol & 255 if k == 0x20 else bytes([self.guide, 1]))
        elif c == 0x48 and k == 0x20: self.guidevol = p[2]
        elif c == 0x48: self.guide = p[2]
        else: raise AssertionError("unknown command")

    def event(self, line):
        what, _, arg = line.partition(" ")
        if what == "button":
            on, mode = self.nc[:2]
            self.nc[:2] = [1, 1 - mode] if on else [1, 0]
            self.ncasm(0x69)
        elif what == "battery":
            self.battery = int(arg)
            self.say(T1, 0x25, 0, self.battery, 0)
        elif what == "volume":
            self.volume = int(arg)
            self.say(T1, 0xA9, 0x20, self.volume)
        elif what == "track":
            self.track = arg.split("|")
            self.names(0xA9)
        elif what == "alert": self.say(T1, 0x99, 0, int(arg, 16), 0)
        elif what == "send": self.say(T1, bytes.fromhex(arg))
        elif what == "drop": self.drop()
        elif what == "mute": self.mute = True


def serve(port, logname):
    log = open(logname, "a", buffering=1)
    ls = socket.socket()
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind(("127.0.0.1", port))
    ls.listen(4)
    ctl = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    ctl.bind(("127.0.0.1", port))
    hs, link, buf, last = Headset(), None, b"", None

    while True:
        ready = select.select([ls, ctl] + ([link] if link else []), [], [], 0.05)[0]
        if ctl in ready:
            hs.event(ctl.recv(4096).decode())
        if ls in ready:
            new = ls.accept()[0]
            if link:                        # the real one takes a single connection
                log.write("busy\n")
                new.close()
            else:
                link, buf, last = new, b"", None
                hs.new_link()
                log.write("connected\n")
        try:
            if link and link in ready:
                d = link.recv(4096)
                if not d:
                    raise ConnectionError
                buf += d
                while b"\x3c" in buf:
                    frame, buf = buf.split(b"\x3c", 1)
                    try:
                        assert frame[:1] == b"\x3e", "bad start"
                        kind, seq, p = unpack(frame[1:])
                        if hs.mute:
                            continue
                        if kind == ACK:
                            if hs.sent and seq == 1 - hs.seq:
                                hs.out.pop(0)
                                hs.seq, hs.sent, hs.tries = seq, 0, 0
                            continue
                        link.sendall(pack(ACK, 1 - seq, b""))
                        if last == (seq, p):
                            log.write("repeat %s\n" % p.hex(" "))
                            continue
                        last = (seq, p)
                        log.write("%d %s\n" % (1 if kind == T1 else 2, p.hex(" ")))
                        hs.handle(kind, p)
                    except (AssertionError, IndexError, StopIteration) as e:
                        log.write("ERROR %s: %s\n" % (e, frame.hex(" ")))
            if link and hs.out and time.time() - hs.sent > 1:
                hs.tries += 1
                if hs.tries > 3:
                    log.write("ERROR not acknowledged\n")
                    raise ConnectionError
                hs.sent = time.time()
                link.sendall(pack(hs.out[0][0], hs.seq, hs.out[0][1]))
            if link and hs.off and not hs.out:
                raise ConnectionError
        except OSError:
            link.close()
            link = None
            log.write("closed\n")


if __name__ == "__main__":
    if sys.argv[2] == "-c":
        socket.socket(socket.AF_INET, socket.SOCK_DGRAM).sendto(sys.argv[3].encode(), ("127.0.0.1", int(sys.argv[1])))
    else:
        serve(int(sys.argv[1]), sys.argv[2])
