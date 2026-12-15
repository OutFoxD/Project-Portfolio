# Unabhängiger IMA-ADPCM-Dekoder (nach der Microsoft-/IMA-Spezifikation) für die Kurzaufnahmen-Tests –
# bewusst getrennt vom Kodierer der Firmware und vom Dekoder der Web-Seite geschrieben.
import struct
STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
        118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
        1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
        6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767]
IDX = [-1, -1, -1, -1, 2, 4, 6, 8]

def decode(b):
    """-> (fmt, frames, Liste je Kanal) aus einer clip_NNNN.ima (RIFF/WAVE, Format 0x11)"""
    assert b[:4] == b"RIFF" and b[8:12] == b"WAVE", "kein RIFF/WAVE"
    pos, fmt, data, fact = 12, None, None, None
    while pos + 8 <= len(b):
        cid, sz = b[pos:pos + 4], struct.unpack("<I", b[pos + 4:pos + 8])[0]
        body = b[pos + 8:pos + 8 + sz]
        if cid == b"fmt ": fmt = struct.unpack("<HHIIHHHH", body[:20])
        elif cid == b"fact": fact = struct.unpack("<I", body[:4])[0]
        elif cid == b"data": data = body
        pos += 8 + sz + (sz & 1)
    tag, ch, sr, _, align, bits, _, spb = fmt
    assert tag == 0x11 and bits == 4, f"Format {tag:#x}/{bits}"
    assert spb == (align - 4 * ch) * 2 // ch + 1, "Samples je Block passen nicht zur Blockgröße"
    out = [[] for _ in range(ch)]
    for o in range(0, len(data) - align + 1, align):
        blk = data[o:o + align]
        pred, idx = [], []
        for c in range(ch):
            p, i, _ = struct.unpack("<hBB", blk[4 * c:4 * c + 4]); pred.append(p); idx.append(i); out[c].append(p)
        q = 4 * ch
        while q < align:
            for c in range(ch):
                for byte in blk[q:q + 4]:
                    for code in (byte & 15, byte >> 4):
                        st = STEP[idx[c]]; d = st >> 3
                        if code & 4: d += st
                        if code & 2: d += st >> 1
                        if code & 1: d += st >> 2
                        pred[c] = max(-32768, min(32767, pred[c] - d if code & 8 else pred[c] + d))
                        idx[c] = max(0, min(88, idx[c] + IDX[code & 7]))
                        out[c].append(pred[c])
                q += 4
    n = fact if fact else len(out[0])
    return dict(channels=ch, rate=sr, align=align, spb=spb), n, [o[:n] for o in out]

def _enc1(x, pred, idx):
    st = STEP[idx]; diff = x - pred; code = 0
    if diff < 0: code, diff = 8, -diff
    d = st >> 3
    if diff >= st: code |= 4; diff -= st; d += st
    if diff >= st >> 1: code |= 2; diff -= st >> 1; d += st >> 1
    if diff >= st >> 2: code |= 1; d += st >> 2
    pred = max(-32768, min(32767, pred - d if code & 8 else pred + d))
    return code, pred, max(0, min(88, idx + IDX[code & 7]))

def encode(chans, rate=16000, align=2048):
    """Liste je Kanal (int16) -> .ima-Datei im Format der Firmware (für die Tests der Web-Seite)"""
    ch, n = len(chans), len(chans[0]); spb = (align - 4 * ch) * 2 // ch + 1
    pred, idx, data = [0] * ch, [0] * ch, bytearray()
    for b0 in range(0, n, spb):
        blk, codes = bytearray(), []
        for c in range(ch):
            pred[c] = chans[c][b0]; blk += struct.pack("<hBB", pred[c], idx[c], 0)
            cc = []
            for k in range(1, spb):
                x = chans[c][min(n - 1, b0 + k)]
                code, pred[c], idx[c] = _enc1(x, pred[c], idx[c]); cc.append(code)
            codes.append(cc)
        for g in range(0, spb - 1, 8):
            for c in range(ch):
                for k in range(g, g + 8, 2): blk.append(codes[c][k] | (codes[c][k + 1] << 4))
        data += blk
    fmt = struct.pack("<HHIIHHHH", 0x11, ch, rate, rate * align // spb, align, 4, 2, spb)
    body = b"WAVE" + b"fmt " + struct.pack("<I", 20) + fmt + b"fact" + struct.pack("<II", 4, n) + b"data" + struct.pack("<I", len(data)) + bytes(data)
    return b"RIFF" + struct.pack("<I", len(body)) + body
