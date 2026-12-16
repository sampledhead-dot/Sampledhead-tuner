// COPIA de melodee-plugins/TunerHead/dsp/tunerhead.h (el motor común de TunerHead): no editar aquí; cambiarlo allí y volver a copiar.
// TunerHead — motor común (Sampled Head, 2026). C++17 de cabecera única, sin dependencias.
// Lo usan el plugin de Melodee, el de la MPC de Akai y el VST3/AU (vst/Source/tunerhead.h es una copia: no editarla allí).
//
// Qué hace, sobre la mezcla mono de la entrada:
//   · NOTA / AFINADOR: YIN causal con correlación por FFT (el mismo algoritmo que SampledHead Tuner y FuzzHead).
//   · BAJO: un segundo YIN, siempre, sobre la señal pasada por un paso bajo de 4.º orden de 260 Hz (27–400 Hz).
//   · ACORDE: cromagrama por picos espectrales (FFT de 4096 a ~11 kHz, salto de 1024), media suave (0,35 s) y
//     plantillas de 11 tipos de acorde; el bajo detectado decide entre acordes con las mismas notas (C6 / Am7) y
//     da las inversiones (C/E).
//   · ESCALA: histograma largo (cromagrama + notas del bajo) con memoria corta (8 s), media (30 s) o larga (sin
//     olvido hasta empezar de nuevo). Tónica y modo con los perfiles de Krumhansl-Kessler (el bajo pesa en la tónica)
//     y después la variante, entre las 9 escalas de BassHead (sin la cromática), mirando los grados que suenan.
//   · ESCUCHA: TODO, SOLO BAJO (paso bajo de 260 Hz) o SIN BAJO (paso alto de 180 Hz) antes de todo lo anterior.
//
// Todo se calcula a ~11 kHz (la entrada se diezma con un paso bajo de 4.º orden): en la MPC cuesta poco.
// Hilos: process() en el de audio; reading() desde cualquier otro (copia protegida con un contador de secuencia).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

namespace th {

static constexpr float PI = 3.14159265358979f;

// ------------------------------------------------------------------ nombres (los de BassHead: sostenidos)
static const char* const NOTE_NAMES[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char* const NOTE_NAMES_ES[12] = {"DO", "DO#", "RE", "RE#", "MI", "FA", "FA#", "SOL", "SOL#", "LA", "LA#", "SI"};

// Escalas: mismo orden e índices que BassHead (core/basshead.h, SCALE_NAMES). La 9 (cromática) nunca se propone.
static const int NSCALES = 9;
static const char* const SCALE_NAMES[10] = {"Menor pentatonica", "Menor", "Dorica", "Blues", "Mayor pentatonica", "Mayor",
                                             "Mixolidia", "Menor armonica", "Frigia", "Cromatica"};
static const char* const SCALE_SHORT[10] = {"MENOR PENT", "MENOR", "DORICA", "BLUES", "MAYOR PENT", "MAYOR",
                                             "MIXOLIDIA", "MENOR ARM", "FRIGIA", "CROMATICA"};
static const int SCALE_STEPS[10][12] = {
  {0, 3, 5, 7, 10, -1}, {0, 2, 3, 5, 7, 8, 10, -1}, {0, 2, 3, 5, 7, 9, 10, -1}, {0, 3, 5, 6, 7, 10, -1}, {0, 2, 4, 7, 9, -1},
  {0, 2, 4, 5, 7, 9, 11, -1}, {0, 2, 4, 5, 7, 9, 10, -1}, {0, 2, 3, 5, 7, 8, 11, -1}, {0, 1, 3, 5, 7, 8, 10, -1},
  {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}};
inline bool inScale(int sc, int degree) {
  for (int i = 0; i < 12 && SCALE_STEPS[sc][i] >= 0; i++) if (SCALE_STEPS[sc][i] == degree) return true;
  return false;
}

// Acordes
static const int NCHORDS = 11;
static const char* const CHORD_SUFFIX[NCHORDS] = {"", "m", "7", "maj7", "m7", "m7b5", "dim", "aug", "sus2", "sus4", "5"};
static const int CHORD_TONES[NCHORDS][5] = {{0, 4, 7, -1}, {0, 3, 7, -1}, {0, 4, 7, 10, -1}, {0, 4, 7, 11, -1}, {0, 3, 7, 10, -1},
                                            {0, 3, 6, 10, -1}, {0, 3, 6, -1}, {0, 4, 8, -1}, {0, 2, 7, -1}, {0, 5, 7, -1}, {0, 7, -1}};

// ------------------------------------------------------------------ utilidades DSP
struct Biquad {   // forma directa II traspuesta
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  void lowpass(float fs, float f, float q) {
    const float w = 2 * PI * f / fs, c = std::cos(w), s = std::sin(w), al = s / (2 * q), a0 = 1 + al;
    b0 = (1 - c) / 2 / a0; b1 = (1 - c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
  }
  void highpass(float fs, float f, float q) {
    const float w = 2 * PI * f / fs, c = std::cos(w), s = std::sin(w), al = s / (2 * q), a0 = 1 + al;
    b0 = (1 + c) / 2 / a0; b1 = -(1 + c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
  }
  float run(float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
  void clear() { z1 = z2 = 0; }
};
struct Filter8 {   // Butterworth de 8.º orden (cuatro secciones): el bajo sin los acordes
  Biquad s[4];
  void lowpass(float fs, float f) { const float q[4] = {0.5097956f, 0.6013449f, 0.8999762f, 2.5629154f}; for (int i = 0; i < 4; i++) { s[i].lowpass(fs, f, q[i]); s[i].clear(); } }
  float run(float x) { return s[3].run(s[2].run(s[1].run(s[0].run(x)))); }
  void clear() { for (auto& b : s) b.clear(); }
};
struct Filter4 {   // Butterworth de 4.º orden (dos secciones)
  Biquad s[2]; int kind = 0;   // 0 nada · 1 paso bajo · 2 paso alto
  void set(int k, float fs, float f) {
    kind = k;
    const float q[2] = {0.5411961f, 1.3065630f};
    for (int i = 0; i < 2; i++) { if (k == 1) s[i].lowpass(fs, f, q[i]); else if (k == 2) s[i].highpass(fs, f, q[i]); s[i].clear(); }
  }
  float run(float x) { return kind ? s[1].run(s[0].run(x)) : x; }
  void clear() { s[0].clear(); s[1].clear(); }
};

// FFT compleja radix 2 (in situ, datos intercalados re/im)
struct FFT {
  int n = 0; std::vector<float> cs; std::vector<int> rev;
  void init(int size) {
    n = size; cs.resize((size_t)n); rev.resize((size_t)n);
    for (int i = 0; i < n / 2; i++) { cs[(size_t)(2 * i)] = std::cos(2 * PI * i / n); cs[(size_t)(2 * i + 1)] = -std::sin(2 * PI * i / n); }
    int bits = 0; while ((1 << bits) < n) bits++;
    for (int i = 0; i < n; i++) { int r = 0; for (int b = 0; b < bits; b++) if (i & (1 << b)) r |= 1 << (bits - 1 - b); rev[(size_t)i] = r; }
  }
  void run(float* d, bool inverse) const {   // d: 2n floats
    for (int i = 0; i < n; i++) { const int j = rev[(size_t)i]; if (j > i) { std::swap(d[2 * i], d[2 * j]); std::swap(d[2 * i + 1], d[2 * j + 1]); } }
    for (int len = 2; len <= n; len <<= 1) {
      const int step = n / len, half = len / 2;
      for (int i = 0; i < n; i += len)
        for (int k = 0; k < half; k++) {
          const float wr = cs[(size_t)(2 * k * step)], wi = inverse ? -cs[(size_t)(2 * k * step + 1)] : cs[(size_t)(2 * k * step + 1)];
          float* a = d + 2 * (i + k); float* b = d + 2 * (i + k + half);
          const float tr = b[0] * wr - b[1] * wi, ti = b[0] * wi + b[1] * wr;
          b[0] = a[0] - tr; b[1] = a[1] - ti; a[0] += tr; a[1] += ti;
        }
    }
  }
};

// YIN causal con correlación por FFT (como shtuner::PitchTracker de SampledHead Tuner, sin JUCE)
class Pitch {
public:
  void prepare(float fs, float minF, float maxF, int hop) {
    sr = fs; hop_ = hop;
    W = 1; while ((float)W < sr / minF + 2.0f) W <<= 1;
    tauMin = std::max(2, (int)std::floor(sr / maxF));
    tauMax = std::min(W - 1, (int)std::ceil(sr / minF));
    n = 4 * W;   // correlación lineal de W con 2W muestras: sin vuelta circular
    fft.init(n);
    fa.assign((size_t)(2 * n), 0.f); fb.assign((size_t)(2 * n), 0.f);   // fa: z = a + i·b y su FFT; fb: el producto
    hist.assign((size_t)(2 * W), 0.f); P.assign((size_t)(2 * W + 1), 0.0); cm.assign((size_t)W, 1.f);
    writePos = 0; counter = 0; pitch = 0; clarity = 0;
  }
  void setGateDb(float db) { gate = std::pow(10.f, db / 20.f); }
  void clear() { std::fill(hist.begin(), hist.end(), 0.f); pitch = clarity = 0; rmsDb = -120; }
  bool push(float x) {   // true si hay lectura nueva
    hist[(size_t)writePos] = x; writePos = (writePos + 1) % (2 * W);
    if (++counter < hop_) return false;
    counter = 0; analyse(); return true;
  }
  float pitch = 0, clarity = 0, rmsDb = -120;

private:
  void analyse() {
    // a (W muestras) y b (2W) son reales: van juntas en una sola FFT compleja z = a + i·b
    std::fill(fa.begin(), fa.end(), 0.f);
    P[0] = 0; double eRecent = 0;
    for (int i = 0; i < 2 * W; ++i) {
      const float v = hist[(size_t)((writePos + i) % (2 * W))];
      fa[(size_t)(2 * i + 1)] = v;
      if (i < W) fa[(size_t)(2 * i)] = v;
      P[(size_t)i + 1] = P[(size_t)i] + (double)v * v;
      if (i >= W) eRecent += (double)v * v;
    }
    const float rms = (float)std::sqrt(eRecent / W);
    rmsDb = rms > 1e-6f ? 20.f * std::log10(rms) : -120.f;
    if (rms < gate) { pitch = 0; clarity = 0; return; }
    fft.run(fa.data(), false);
    // A = (Z[k] + conj Z[n−k]) / 2 · B = (Z[k] − conj Z[n−k]) / 2i  →  conj(A)·B
    for (int k = 0; k < n; ++k) {
      const int m = (n - k) & (n - 1);
      const float zr = fa[(size_t)(2 * k)], zi = fa[(size_t)(2 * k + 1)], wr = fa[(size_t)(2 * m)], wi = -fa[(size_t)(2 * m + 1)];
      const float ar = 0.5f * (zr + wr), ai = 0.5f * (zi + wi);
      const float br = 0.5f * (zi - wi), bi = -0.5f * (zr - wr);
      fb[(size_t)(2 * k)] = ar * br + ai * bi; fb[(size_t)(2 * k + 1)] = ar * bi - ai * br;
    }
    fft.run(fb.data(), true);
    const double e0 = P[(size_t)W];
    const double scale = std::fabs(fb[0]) > 1e-20 ? e0 / (double)fb[0] : 1.0;
    double run = 0; cm[0] = 1;
    for (int t = 1; t <= tauMax; ++t) {
      const double et = P[(size_t)(t + W)] - P[(size_t)t];
      const double d = std::max(0.0, e0 + et - 2.0 * fb[(size_t)(2 * t)] * scale);
      run += d; cm[(size_t)t] = run > 0 ? (float)(d * t / run) : 1.f;
    }
    int tau = -1;
    for (int t = tauMin; t <= tauMax; ++t)
      if (cm[(size_t)t] < 0.15f) { while (t + 1 <= tauMax && cm[(size_t)t + 1] < cm[(size_t)t]) ++t; tau = t; break; }
    if (tau < 0) { tau = tauMin; for (int t = tauMin; t <= tauMax; ++t) if (cm[(size_t)t] < cm[(size_t)tau]) tau = t; }
    // periodo doble por error (pasa con un bajo y acordes a la vez): si a la mitad hay un valle casi igual de bueno, la mitad
    for (int guard = 0; guard < 3 && tau / 2 >= tauMin + 1; guard++) {
      const int h = tau / 2; int bh = -1;
      for (int t = std::max(tauMin, h - 2); t <= std::min(tauMax - 1, h + 2); ++t) if (bh < 0 || cm[(size_t)t] < cm[(size_t)bh]) bh = t;
      if (bh > 0 && cm[(size_t)bh] < cm[(size_t)tau] + 0.2f && cm[(size_t)bh] < 0.35f) tau = bh; else break;
    }
    if (cm[(size_t)tau] > 0.35f) { pitch = 0; clarity = 0; return; }
    float tf = (float)tau;
    if (tau > 1 && tau < tauMax) {
      const float s0 = cm[(size_t)tau - 1], s1 = cm[(size_t)tau], s2 = cm[(size_t)tau + 1], den = s0 - 2 * s1 + s2;
      if (std::fabs(den) > 1e-12f) tf = (float)tau + 0.5f * (s0 - s2) / den;
    }
    if (tau < 60) {   // notas agudas: medir sobre varios periodos
      const int mult = (int)std::ceil(60.0 / tau), c = (int)std::lround(tf * mult);
      int best = -1;
      for (int t = c - 2; t <= c + 2; ++t) if (t > 1 && t < tauMax && (best < 0 || cm[(size_t)t] < cm[(size_t)best])) best = t;
      if (best > 1 && best < tauMax) {
        const float s0 = cm[(size_t)best - 1], s1 = cm[(size_t)best], s2 = cm[(size_t)best + 1], den = s0 - 2 * s1 + s2;
        const float tm = (float)best + (std::fabs(den) > 1e-12f ? 0.5f * (s0 - s2) / den : 0.f);
        if (std::fabs(tm / mult - tf) < 0.5f) tf = tm / (float)mult;
      }
    }
    pitch = sr / tf; clarity = 1.f - cm[(size_t)tau];
  }
  float sr = 11025, gate = 0.001f;
  int hop_ = 128, W = 512, n = 1024, tauMin = 2, tauMax = 400, writePos = 0, counter = 0;
  FFT fft; std::vector<float> fa, fb, hist, cm; std::vector<double> P;
};

// ------------------------------------------------------------------ lectura (lo que se enseña)
struct Reading {
  float levelDb = -120;
  // nota (de lo que se escucha)
  bool note = false; float hz = 0, midi = 0, cents = 0, clarity = 0; int noteNum = 0;
  // bajo
  bool bass = false; float bassHz = 0; int bassNote = 0;
  // acorde
  bool chord = false; int chordRoot = 0, chordType = 0, chordBass = -1; float chordScore = 0;
  float chroma[12] = {0};     // cromagrama corto (0–1)
  // escala
  bool key = false; int keyRoot = 0, keyScale = 0; float keyConf = 0, keySeconds = 0;
  int keyMinor = 0;           // 1 si la tónica es menor
  bool keyNoThird = false;    // no suena ninguna tercera: mayor o menor es una suposición
  int bassOct = -1;           // octava de BassHead (0–3) para la raíz, según el bajo oído (−1: no se sabe)
  float keyChroma[12] = {0};  // histograma largo (0–1)
  uint32_t serial = 0;        // sube con cada lectura nueva
};

inline void chordName(int root, int type, int bass, char* out, int size, bool spanish = false) {
  const char* const* N = spanish ? NOTE_NAMES_ES : NOTE_NAMES;
  if (bass >= 0 && bass != root) std::snprintf(out, (size_t)size, "%s%s/%s", N[root], CHORD_SUFFIX[type], N[bass]);
  else std::snprintf(out, (size_t)size, "%s%s", N[root], CHORD_SUFFIX[type]);
}

// ------------------------------------------------------------------ motor
static constexpr float BASS_CUT = 170.f;   // corte del bajo (8.º orden): G3 (196 Hz) ya baja 10 dB

class Engine {
public:
  enum Source { TODO = 0, SOLO_BAJO = 1, SIN_BAJO = 2 };
  enum Memory { CORTA = 0, MEDIA = 1, LARGA = 2 };

  void prepare(double hostRate) {
    // dos ritmos: ~22 kHz para la nota (precisión en los agudos) y ~11 kHz para el bajo y el cromagrama
    D = std::max(1, (int)std::lround(hostRate / 22050.0));
    fs2 = (float)(hostRate / D); fs = fs2 / 2;
    aa.set(1, (float)hostRate, std::min(0.42f * fs2, 9500.f));
    aa2.set(1, fs2, 0.42f * fs);
    bassLp.lowpass(fs, BASS_CUT);
    hop = std::max(64, (int)std::lround(fs / 86.0));
    applySource();
    bassP.prepare(fs, 27.f, 420.f, 2 * hop);   // ~23 ms
    N = 4096; while ((float)N > fs * 0.45f && N > 1024) N >>= 1;   // ~0,37 s
    chHop = N / 4;
    spec.init(N); ring.assign((size_t)N, 0.f); buf.assign((size_t)(2 * N), 0.f);
    win.resize((size_t)N); for (int i = 0; i < N; i++) win[(size_t)i] = 0.5f - 0.5f * std::cos(2 * PI * i / (N - 1));
    setGateDb(gateDb);
    reset();
  }
  void setA4(float a) { a4 = a < 400 ? 400 : (a > 480 ? 480 : a); }
  void setGateDb(float db) { gateDb = db; mainP.setGateDb(db); bassP.setGateDb(db - 6); gateLin = std::pow(10.f, db / 20.f); }
  void setSource(int s) { if (s != source) { source = s < 0 ? 0 : (s > 2 ? 2 : s); applySource(); } }
  void setMemory(int m) { memory = m < 0 ? 0 : (m > 2 ? 2 : m); }
  int getSource() const { return source; }

  void reset() {
    aa.clear(); aa2.clear(); bassLp.clear(); srcF.clear(); srcF2.clear(); decim2 = 0; mainP.clear(); bassP.clear();
    std::fill(ring.begin(), ring.end(), 0.f); ringPos = 0; chCount = 0; decim = 0;
    std::fill(std::begin(smooth), std::end(smooth), 0.f); curChord = -1; pendChord = -1; pendCount = 0;
    medN = 0; bassMedN = 0; held = 0; bassHeld = 0;
    R = Reading(); publish();
    resetKey();
  }
  // Empezar de nuevo la escala (ERASE en la MPC)
  void resetKey() {
    std::fill(std::begin(longC), std::end(longC), 0.0); std::fill(std::begin(longB), std::end(longB), 0.0);
    std::fill(std::begin(bassMidi), std::end(bassMidi), 0.0);
    keySec = 0; R.key = false; R.keySeconds = 0; R.bassOct = -1; std::fill(std::begin(R.keyChroma), std::end(R.keyChroma), 0.f);
    curKey = -1;
  }

  void process(const float* L, const float* Rr, int n) {
    if (ring.empty()) return;   // sin prepare()
    for (int i = 0; i < n; i++) {
      float x = 0.5f * (L[i] + (Rr ? Rr[i] : L[i]));
      x = aa.run(x);
      if (++decim < D) continue;
      decim = 0;
      // ~22 kHz: la nota (salvo en SOLO BAJO, que va a ~11 kHz)
      const float m2 = srcF.run(x);
      bool fresh = false;
      if (source != SOLO_BAJO && mainP.push(m2)) { onMainPitch(); fresh = true; }
      x = aa2.run(x);
      if (++decim2 < 2) { if (fresh) publish(); continue; }
      decim2 = 0;
      const float b = bassLp.run(x);
      const float m = source == SOLO_BAJO ? b : srcF2.run(x);
      if (source == SOLO_BAJO && mainP.push(b)) { onMainPitch(); fresh = true; }
      if (source != SOLO_BAJO && bassP.push(b)) onBassPitch(bassP);
      if (source == SOLO_BAJO && fresh) onBassPitch(mainP);
      ring[(size_t)ringPos] = m; ringPos = (ringPos + 1) % N;
      if (++chCount >= chHop) { chCount = 0; onChromaFrame(); }
      if (fresh) publish();
    }
  }
  // Copia segura desde cualquier hilo
  Reading reading() const {
    Reading out;
    for (int tries = 0; tries < 8; tries++) {
      const uint32_t s0 = seq.load(std::memory_order_acquire);
      if (s0 & 1) continue;
      std::memcpy(&out, &shared, sizeof out);
      std::atomic_thread_fence(std::memory_order_acquire);
      if (seq.load(std::memory_order_relaxed) == s0) return out;
    }
    return out;
  }
  float analysisRate() const { return fs; }

private:
  void applySource() {
    if (source == SIN_BAJO) { srcF.set(2, fs2, 180.f); srcF2.set(2, fs, 180.f); } else { srcF.set(0, fs2, 1000.f); srcF2.set(0, fs, 1000.f); }
    if (source == SOLO_BAJO) mainP.prepare(fs, 27.f, 420.f, 2 * hop);   // ~23 ms entre lecturas
    else mainP.prepare(fs2, source == SIN_BAJO ? 110.f : 27.f, std::min(4200.f, 0.4f * fs2), 4 * hop);
    mainP.setGateDb(gateDb);
    medN = 0;
  }
  float toMidi(float hz) const { return 69.f + 12.f * std::log2(hz / a4); }

  // mediana de las últimas 5 lecturas (quita saltos de octava sueltos)
  static float median5(const float* v, int n) {
    float t[5]; for (int i = 0; i < n; i++) t[i] = v[i];
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && t[j] < t[j - 1]; j--) std::swap(t[j], t[j - 1]);
    return t[n / 2];
  }
  void onMainPitch() {
    R.levelDb = mainP.rmsDb;
    if (mainP.pitch > 0) {
      med[medPos] = toMidi(mainP.pitch); medPos = (medPos + 1) % 5; if (medN < 5) medN++;
      const float m = median5(med, medN);
      // suavizado: si la nota no cambia, media exponencial (aguja quieta); si cambia, salta
      if (R.note && std::fabs(m - R.midi) < 0.5f) R.midi += 0.35f * (m - R.midi); else R.midi = m;
      R.note = true; R.hz = a4 * std::pow(2.f, (R.midi - 69.f) / 12.f);
      R.noteNum = (int)std::lround(R.midi); R.cents = 100.f * (R.midi - (float)R.noteNum);
      R.clarity = mainP.clarity; held = 0;
    } else if (++held > (int)(fs * 0.25f / (2 * hop))) { R.note = false; medN = 0; }   // se mantiene 0,25 s
  }
  void onBassPitch(const Pitch& p) {
    if (p.pitch > 0 && p.clarity > 0.6f) {
      bmed[bassMedPos] = toMidi(p.pitch); bassMedPos = (bassMedPos + 1) % 5; if (bassMedN < 5) bassMedN++;
      const float m = median5(bmed, bassMedN);
      R.bass = true; R.bassNote = (int)std::lround(m); R.bassHz = a4 * std::pow(2.f, (m - 69.f) / 12.f); bassHeld = 0;
      // memoria de la escala: el bajo cuenta por tiempo sonando
      const float dt = 2.f * (float)hop / fs;
      const int pc = ((R.bassNote % 12) + 12) % 12;
      longB[pc] += dt * p.clarity;
      if (R.bassNote >= 12 && R.bassNote < 72) bassMidi[R.bassNote] += dt;
    } else if (++bassHeld > (int)(fs * 0.2f / (2 * hop))) { R.bass = false; bassMedN = 0; }
  }

  void onChromaFrame() {
    const float dt = (float)chHop / fs;
    // nivel del tramo
    double e = 0; for (int i = 0; i < N; i++) { const float v = ring[(size_t)((ringPos + i) % N)]; e += (double)v * v; }
    const float rms = (float)std::sqrt(e / N);
    float c[12] = {0}, ck[12] = {0};
    bool live = rms > gateLin * 0.7f;
    if (live && source != SOLO_BAJO) live = spectrumChroma(c, ck);
    if (source == SOLO_BAJO) {   // con solo el bajo, el «cromagrama» es la nota del bajo
      live = R.bass;
      if (live) c[((R.bassNote % 12) + 12) % 12] = ck[((R.bassNote % 12) + 12) % 12] = 1.f;
    }
    // media corta para el acorde (τ ≈ 0,35 s)
    const float a = 1.f - std::exp(-dt / 0.35f);
    for (int k = 0; k < 12; k++) smooth[k] += a * ((live ? c[k] : 0.f) - smooth[k]);
    float mx = 0; for (int k = 0; k < 12; k++) mx = std::max(mx, smooth[k]);
    for (int k = 0; k < 12; k++) R.chroma[k] = mx > 1e-6f ? smooth[k] / mx : 0.f;
    detectChord(live || mx > 0.15f);
    // memoria larga para la escala
    const double tau = memory == CORTA ? 8.0 : (memory == MEDIA ? 30.0 : 0.0);
    if (tau > 0) {
      const double k = std::exp(-dt / tau);
      for (int i = 0; i < 12; i++) { longC[i] *= k; longB[i] *= k; }
      for (int i = 12; i < 72; i++) bassMidi[i] *= k;
    }
    if (live) { for (int i = 0; i < 12; i++) longC[i] += ck[i] * dt; keySec += dt; }
    detectKey();
    R.keySeconds = (float)keySec;
    publish();
  }

  // Picos del espectro → clases de nota (0–11). Devuelve false si no hay nada claro.
  bool spectrumChroma(float* c, float* ck) {
    for (int i = 0; i < N; i++) { buf[(size_t)(2 * i)] = ring[(size_t)((ringPos + i) % N)] * win[(size_t)i]; buf[(size_t)(2 * i + 1)] = 0; }
    spec.run(buf.data(), false);
    const int half = N / 2;
    mag.resize((size_t)half);
    float mx = 0;
    for (int k = 0; k < half; k++) { const float re = buf[(size_t)(2 * k)], im = buf[(size_t)(2 * k + 1)]; mag[(size_t)k] = std::sqrt(re * re + im * im); mx = std::max(mx, mag[(size_t)k]); }
    if (mx <= 1e-9f) return false;
    const float fLo = source == SIN_BAJO ? 170.f : 55.f, fHi = source == SIN_BAJO ? 3200.f : 2600.f;
    const int k0 = std::max(2, (int)(fLo * N / fs)), k1 = std::min(half - 2, (int)(fHi * N / fs));
    const float thr = mx * 0.02f;   // −34 dB del pico mayor
    int np = 0;
    for (int k = k0; k <= k1 && np < 96; k++) {
      const float m = mag[(size_t)k];
      if (m < thr || m < mag[(size_t)k - 1] || m < mag[(size_t)k + 1]) continue;
      const float l0 = std::log(mag[(size_t)k - 1] + 1e-12f), l1 = std::log(m), l2 = std::log(mag[(size_t)k + 1] + 1e-12f);
      const float den = l0 - 2 * l1 + l2, off = std::fabs(den) > 1e-9f ? 0.5f * (l0 - l2) / den : 0.f;
      pf[np] = ((float)k + off) * fs / (float)N; pm[np] = m; np++;
    }
    // a cada pico se le resta lo que se espera de los armónicos que cambian de nota (3.º = quinta, 5.º = tercera, 6.º, 7.º)
    // de los picos más graves: así una nota grave fuerte no inventa su quinta ni su tercera, pero una nota real sí cuenta
    for (int j = 0; j < np; j++) {
      float expect = 0;
      for (int i = 0; i < j; i++)
        for (int h : {3, 5, 6, 7}) {
          const float r = pf[j] / (pf[i] * h);
          if (r > 0.985f && r < 1.015f) expect += pm[i] * 0.4f / (float)h;
        }
      pw[j] = pm[j] > 0 ? std::max(0.f, pm[j] - expect) / pm[j] : 0.f;
    }
    float tot = 0, totK = 0;
    for (int j = 0; j < np; j++) {
      const float f = pf[j], mi = toMidi(f), r = std::round(mi), dev = std::fabs(mi - r);
      if (dev > 0.4f) continue;
      const float w = pw[j] * std::sqrt(pm[j]) * (1.f - dev) / (1.f + f / 900.f);
      const int pc = (((int)r % 12) + 12) % 12;
      c[pc] += w; tot += w;
      if (f >= 100.f) { ck[pc] += w; totK += w; }   // para la escala, sin el bajo (el bajo cuenta aparte)
    }
    if (tot <= 0) return false;
    for (int k = 0; k < 12; k++) { c[k] /= tot; ck[k] = totK > 0 ? ck[k] / totK : 0.f; }
    return true;
  }

  void detectChord(bool any) {
    if (!any) { R.chord = false; curChord = -1; return; }
    float norm = 0; for (int k = 0; k < 12; k++) norm += R.chroma[k] * R.chroma[k];
    norm = std::sqrt(norm); if (norm < 1e-6f) { R.chord = false; return; }
    const int bassPc = R.bass ? ((R.bassNote % 12) + 12) % 12 : -1;
    float best = -1, curScore = -1; int bi = -1;
    for (int t = 0; t < NCHORDS; t++) {
      int cnt = 0; while (cnt < 5 && CHORD_TONES[t][cnt] >= 0) cnt++;
      for (int r = 0; r < 12; r++) {
        float dot = 0;
        for (int i = 0; i < cnt; i++) dot += R.chroma[(r + CHORD_TONES[t][i]) % 12] * (i == 0 ? 1.1f : 1.f);
        float s = dot / (norm * std::sqrt((float)cnt + 0.21f));
        if (t == 10) s -= 0.04f;                // la quinta sola, solo si no hay tercera
        if (bassPc == r) s += 0.06f;            // el bajo en la raíz
        else if (bassPc >= 0) {                 // el bajo en otra nota del acorde: inversión posible; fuera: penaliza
          bool tone = false; for (int i = 0; i < cnt; i++) if ((r + CHORD_TONES[t][i]) % 12 == bassPc) tone = true;
          if (!tone) s -= 0.05f;
        }
        const int id = t * 12 + r;
        if (id == curChord) curScore = s;
        if (s > best) { best = s; bi = id; }
      }
    }
    if (best < 0.62f) { if (best < 0.5f) { R.chord = false; curChord = -1; } return; }
    // histéresis: cambiar solo si el nuevo gana con margen dos veces seguidas
    if (curChord < 0 || bi == curChord) { curChord = bi; pendCount = 0; }
    else if (best > curScore + 0.03f) {
      if (bi == pendChord) { if (++pendCount >= 2) { curChord = bi; pendCount = 0; } }
      else { pendChord = bi; pendCount = 1; }
    }
    R.chord = true; R.chordType = curChord / 12; R.chordRoot = curChord % 12; R.chordScore = best;
    R.chordBass = -1;
    if (bassPc >= 0 && bassPc != R.chordRoot) {
      int cnt = 0; while (cnt < 5 && CHORD_TONES[R.chordType][cnt] >= 0) cnt++;
      for (int i = 0; i < cnt; i++) if ((R.chordRoot + CHORD_TONES[R.chordType][i]) % 12 == bassPc) R.chordBass = bassPc;
    }
  }

  void detectKey() {
    // perfil: cromagrama largo + bajo (en SOLO BAJO, solo el bajo)
    double h[12], sc = 0, sb = 0;
    for (int i = 0; i < 12; i++) { sc += longC[i]; sb += longB[i]; }
    for (int i = 0; i < 12; i++) {
      const double c = sc > 0 ? longC[i] / sc : 0, b = sb > 0 ? longB[i] / sb : 0;
      h[i] = source == SOLO_BAJO ? b : c + 0.6 * b;
    }
    double mx = 0; for (int i = 0; i < 12; i++) mx = std::max(mx, h[i]);
    for (int i = 0; i < 12; i++) R.keyChroma[i] = mx > 0 ? (float)(h[i] / mx) : 0.f;
    if (keySec < 2.0 || mx <= 0) { R.key = false; return; }
    // Krumhansl-Kessler (mayor y menor) + un empujón a la tónica si es la nota más tocada por el bajo
    static const double KM[12] = {6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
    static const double Km[12] = {6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};
    int bassTop = -1; double bt = 0; for (int i = 0; i < 12; i++) if (longB[i] > bt) { bt = longB[i]; bassTop = i; }
    double best = -2, second = -2; int bk = 0;
    for (int mode = 0; mode < 2; mode++)
      for (int r = 0; r < 12; r++) {
        const double* K = mode ? Km : KM;
        double mh = 0, mk = 0; for (int i = 0; i < 12; i++) { mh += h[(r + i) % 12]; mk += K[i]; }
        mh /= 12; mk /= 12;
        double num = 0, dh = 0, dk = 0;
        for (int i = 0; i < 12; i++) { const double a = h[(r + i) % 12] - mh, b = K[i] - mk; num += a * b; dh += a * a; dk += b * b; }
        double corr = dh > 0 ? num / std::sqrt(dh * dk) : 0;
        if (r == bassTop && sb > 0) corr += 0.08;
        const int id = mode * 12 + r;
        if (id == curKey) corr += 0.02;   // un poco de inercia
        if (corr > best) { second = best; best = corr; bk = id; } else if (corr > second) second = corr;
      }
    if (best < 0.35) { R.key = false; return; }
    const int root = bk % 12;
    // la variante se decide con lo que suena por encima del bajo (en SOLO BAJO, con el bajo): el bajo infla la tónica
    double v[12], vm = 0;
    for (int i = 0; i < 12; i++) { v[i] = source == SOLO_BAJO ? (sb > 0 ? longB[i] / sb : 0) : (sc > 0 ? longC[i] / sc : 0); vm = std::max(vm, v[i]); }
    double d[12]; for (int i = 0; i < 12; i++) d[i] = vm > 0 ? v[(root + i) % 12] / vm : 0;
    // mayor o menor: manda la tercera que suena (si suenan las dos parecido, lo que diga el perfil)
    bool minor = bk >= 12;
    if (d[3] > d[4] * 1.25 && d[3] > 0.1) minor = true; else if (d[4] > d[3] * 1.25 && d[4] > 0.1) minor = false;
    R.keyNoThird = d[3] < 0.1 && d[4] < 0.1;
    if (R.keyNoThird) minor = true;   // sin tercera (p. ej. un bajo que solo toca raíces y quintas): menor, lo más habitual en el hip hop
    curKey = (minor ? 12 : 0) + root;
    const double t = 0.22;   // umbral de «suena»
    int sc_ = 0;
    if (minor) {
      if (d[1] > t && d[1] > d[2]) sc_ = 8;                         // frigia (2.ª menor)
      else if (d[11] > t && d[11] > d[10]) sc_ = 7;                 // menor armónica (7.ª mayor)
      else if (d[9] > t && d[9] > d[8]) sc_ = 2;                    // dórica (6.ª mayor)
      else if (d[8] > 0.3 || d[2] > 0.3) sc_ = 1;                   // menor natural (2.ª o 6.ª menor claras)
      else if (d[6] > t * 0.8) sc_ = 3;                             // blues (5.ª disminuida)
      else sc_ = 0;                                                 // menor pentatónica
    } else {
      if (d[3] > t && d[10] > t) sc_ = 3;                           // blues (3.ª menor y 7.ª menor sobre acordes mayores)
      else if (d[10] > t && d[10] > d[11]) sc_ = 6;                 // mixolidia (7.ª menor)
      else if (d[5] > t || d[11] > t) sc_ = 5;                      // mayor
      else sc_ = 4;                                                 // mayor pentatónica
    }
    R.key = true; R.keyRoot = root; R.keyScale = sc_; R.keyMinor = minor ? 1 : 0;
    R.keyConf = (float)std::max(0.0, std::min(1.0, (best - second) * 6.0 + std::min(1.0, keySec / 20.0) * 0.4));
    // octava para BassHead: la nota del bajo con esa raíz que más ha sonado (o la mediana del bajo)
    double bw = 0; int bn = -1;
    for (int m = 12; m < 72; m++) if ((m % 12) == root && bassMidi[m] > bw) { bw = bassMidi[m]; bn = m; }
    if (bn < 0) {
      double tot = 0, acc = 0; for (int m = 12; m < 72; m++) tot += bassMidi[m];
      if (tot > 0) for (int m = 12; m < 72; m++) { acc += bassMidi[m]; if (acc >= tot / 2) { bn = m - ((m - root) % 12 + 12) % 12; break; } }
    }
    R.bassOct = bn < 0 ? -1 : std::max(0, std::min(3, (bn - root) / 12 - 1));
  }

  void publish() {
    R.serial++;
    seq.fetch_add(1, std::memory_order_acq_rel);
    std::memcpy(&shared, &R, sizeof R);
    seq.fetch_add(1, std::memory_order_release);
  }

  // configuración
  float a4 = 440, gateDb = -60, gateLin = 0.001f; int source = 0, memory = 1;
  // ritmo de análisis
  int D = 2, hop = 128, decim = 0, decim2 = 0; float fs = 11025, fs2 = 22050;
  Filter4 aa, aa2, srcF, srcF2; Filter8 bassLp;
  Pitch mainP, bassP;
  float med[5] = {0}, bmed[5] = {0}; int medPos = 0, medN = 0, bassMedPos = 0, bassMedN = 0, held = 0, bassHeld = 0;
  float peakAcc = 0;
  // cromagrama
  int N = 4096, chHop = 1024, ringPos = 0, chCount = 0;
  FFT spec; std::vector<float> ring, buf, win, mag; float pf[96], pm[96], pw[96];
  float smooth[12] = {0};
  int curChord = -1, pendChord = -1, pendCount = 0;
  // escala
  double longC[12] = {0}, longB[12] = {0}, bassMidi[72] = {0}, keySec = 0; int curKey = -1;
  // lectura
  Reading R, shared; mutable std::atomic<uint32_t> seq{0};
};

// ------------------------------------------------------------------ archivo para BassHead
// Texto: «tunerhead 1», «raiz <0–11>», «escala <0–8>», «octava <0–3|-1>», «nombre <Raiz Escala>»
inline int writeScaleText(char* out, int size, const Reading& r) {
  return std::snprintf(out, (size_t)size, "tunerhead 1\nraiz %d\nescala %d\noctava %d\nnombre %s %s\n", r.keyRoot, r.keyScale, r.bassOct,
                       NOTE_NAMES[r.keyRoot], SCALE_NAMES[r.keyScale]);
}
struct ScaleFile { bool ok = false; int root = 0, scale = 0, octave = -1; };
inline ScaleFile parseScaleText(const char* s) {
  ScaleFile f; if (!s || std::strncmp(s, "tunerhead 1", 11) != 0) return f;
  const char* p;
  if ((p = std::strstr(s, "\nraiz "))) f.root = std::atoi(p + 6); else return f;
  if ((p = std::strstr(s, "\nescala "))) f.scale = std::atoi(p + 8); else return f;
  if ((p = std::strstr(s, "\noctava "))) f.octave = std::atoi(p + 8);
  f.ok = f.root >= 0 && f.root < 12 && f.scale >= 0 && f.scale < 10;
  if (f.octave > 3) f.octave = 3;
  return f;
}

} // namespace th
