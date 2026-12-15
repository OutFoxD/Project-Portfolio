# Synthetische Klatscher für den Kalibrier-Test (4 Mics, 2 I2S-Blöcke übers Kreuz)
import numpy as np, sys, struct
rng = np.random.default_rng(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
fs = 16000; c = 343.0; W = 1280; N = 8192
ang = np.radians([45, 135, 225, 315]); R = 0.050
mics = np.stack([R*np.cos(ang), R*np.sin(ang), np.zeros(4)], 1)
bus = np.array([0, 1, 0, 1])
radius = float(sys.argv[1])            # max. seitlicher Abstand der Hand (m)
trials = int(sys.argv[3]) if len(sys.argv) > 3 else 400
# Nachhall wie in einem echten Zimmer (RT60 in s, 0 = keiner) und Spitze des Klatschers. Ein echter Klatscher
# 30–50 cm über dem Gerät (Aufnahme vom 15.12.) übersteuert die Ausgabe und klingt ~60 ms nach.
rt = float(sys.argv[4]) if len(sys.argv) > 4 else 0.0
peak = float(sys.argv[5]) if len(sys.argv) > 5 else 10000.0
out = open('claps.bin', 'wb')
f = np.fft.rfftfreq(N, 1/fs)
for t in range(trials):
    # Klatscher: kurzer breitbandiger Impuls (2-4 ms abklingendes Rauschen)
    n = np.arange(N); tau = rng.uniform(0.6e-3, 1.5e-3)
    src = rng.standard_normal(N) * np.exp(-n/(tau*fs)); src[int(4e-3*fs):] = 0
    SP = np.fft.rfft(src); ff = np.fft.rfftfreq(N, 1/fs)
    SP *= 1/(1 + ((ff - 2200)/1600)**2) * (ff > 150)       # Klatscher: Schwerpunkt ~2 kHz
    src = np.fft.irfft(SP, N)
    S = np.fft.rfft(src)
    r = radius*np.sqrt(rng.uniform()); phi = rng.uniform(0, 2*np.pi); H = rng.uniform(0.30, 0.50)
    hand = np.array([r*np.cos(phi), r*np.sin(phi), H])
    sens_db = rng.uniform(-3, 3, 4)
    d = int(rng.integers(-3, 4))
    # Raum: Tischspiegelung (Mics 46 mm über dem Tisch) + 6 späte Reflexionen
    img_tab = hand * np.array([1, 1, -1]) - np.array([0, 0, 2*0.046])
    refl = [(img_tab, 0.7)] + [(hand + rng.uniform(-3, 3, 3)*np.array([1,1,0.5]) + np.array([0,0,1.5]), rng.uniform(0.1, 0.35)) for _ in range(6)]
    sig = np.zeros((4, N))
    for m in range(4):
        X = np.zeros_like(S)
        for (p, g) in [(hand, 1.0)] + refl:
            dist = np.linalg.norm(p - mics[m]); delay = dist / c * fs + 200
            X += g / dist * S * np.exp(-2j*np.pi*f*delay/fs)
        x = np.fft.irfft(X, N) * 10**(sens_db[m]/20)
        if bus[m] == 1: x = np.roll(x, d)             # I2S1 sieht alles d Samples später
        sig[m] = x
    if rt > 0:   # diffuser Nachhall: an jedem Mic anders, ab 3 ms nach dem Direktschall
        t0 = int(200 + H/c*fs + 0.003*fs); nn = np.arange(N - t0)
        env = 10**(-3*nn/(rt*fs)); lvl = np.abs(sig).max() * 0.5
        for m in range(4):
            T = np.fft.rfft(np.concatenate([np.zeros(t0), rng.standard_normal(N - t0) * env * lvl]))
            T *= 1/(1 + ((ff - 1500)/1500)**2) * (ff > 150)
            sig[m] += np.fft.irfft(T, N)
    sig *= peak / np.abs(sig).max()
    sig += rng.standard_normal(sig.shape) * 5           # Grundrauschen ~ -76 dBFS
    s0 = 200 + int(H/c*fs) - 160                        # Fenster wie im Audio-Task (10 ms vor Einsatz)
    win = sig[:, s0:s0+W].astype(np.float32)
    trim_true = -(sens_db - sens_db.mean())
    out.write(struct.pack('<i3f', d, r, H, 0.0) + struct.pack('<4f', *trim_true) + win.tobytes())
out.close()
