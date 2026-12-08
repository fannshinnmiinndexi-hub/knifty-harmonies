// The Harmonizer from index.html, ported line by line to C++.
// No plugin or host calls in here, so it can be tested on its own.
//
// How it works: find the pitch of the voice, cut out one glottal pulse at a
// time (a grain two periods long), and replay those grains at the rate of
// each held note. The grain keeps the mouth shape; the rate sets the pitch.
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

namespace knifty {

// Stands in for Math.random(). xorshift32, values in [0, 1).
struct Rng {
	uint32_t s = 0x9E3779B9u;
	double next () { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s * (1.0 / 4294967296.0); }
};

class Harmonizer {
public:
	static constexpr double VOC_GAIN = 5;
	static constexpr int NB = 24, MAX_VOICES = 1024, MAX_GRAINS = 400;
	static constexpr double PI = 3.14159265358979323846;

	struct Voice {
		int key, root, sub;
		double off, note, env, target, count, ph, lfo, lfoHz, inc, cl, cr;
	};
	struct Grain { double pos, step, ph, dph, gl, gr; };

	// settings, as in the page
	double formant = 1, width = 0.6, detune = 7;
	std::vector<double> stack {0};   // semitone offsets sung for every held note
	double track = 0;                // how much the mouth size follows the offset
	double rough = 0;                // irregular pulse timing: growl, then whisper
	double scatter = 0;              // copy older pulses at random: smear
	double wobble = 0;               // slow mouth-size wobble per voice
	bool freeze = false;             // stop listening, keep singing the last sound
	int mode = 0;                    // 0 harmonies, 1 vocoder, 2 both

	// state the outside may read
	double period;
	bool voiced = false;
	Rng rng;

	explicit Harmonizer (double sampleRate) : sr (sampleRate)
	{
		N = 1 << 16; mask = N - 1;
		buf.assign (N, 0.f);
		period = sr / 220;
		voices.reserve (MAX_VOICES);
		grains.reserve (MAX_GRAINS);
		setBands (mc, 1); carFormant = 0;
		vAtt = 1 - std::exp (-1 / (0.002 * sr));
		vRel = 1 - std::exp (-1 / (0.02 * sr));
		for (int i = 0; i <= 1024; i++) win[i] = (float)(0.5 - 0.5 * std::cos (2 * PI * i / 1024));
		// pitch detector (YIN on a decimated copy)
		D = std::max (1, (int)std::lround (sr / 12000));
		const double dsr = sr / D;
		W = 512;
		tauMin = (int)std::floor (dsr / 1000);
		tauMax = (int)std::ceil (dsr / 70);
		dx.assign (W + tauMax + 1, 0.f);
		dd.assign (tauMax + 1, 0.f);
		hop = 512; sinceDetect = 0;
		attack = 1 - std::exp (-1 / (0.015 * sr));
		release = 1 - std::exp (-1 / (0.12 * sr));
	}

	void noteOn (int root)
	{
		for (int k = 0; k < (int)stack.size (); k++) for (int sub = 0; sub < 2; sub++) {
			const int key = root * 64 + k * 2 + sub;
			Voice* v = find (key);
			if (!v) {
				if ((int)voices.size () >= MAX_VOICES) continue;
				voices.push_back (Voice {});
				v = &voices.back ();
				v->key = key; v->root = root; v->off = stack[k]; v->note = root + stack[k]; v->sub = sub;
				v->env = 0;
				v->count = rng.next () * sr / 200;
				v->ph = rng.next ();
				v->lfo = rng.next () * 6.283;
				v->lfoHz = 3 + rng.next () * 4;
				v->inc = v->cl = v->cr = 0;
			}
			v->target = 1;
		}
	}
	void noteOff (int root) { for (auto& v : voices) if (v.root == root) v.target = 0; }
	void allOff () { for (auto& v : voices) v.target = 0; }

	// L and R must be different buffers.
	void process (const float* inp, float* L, float* R, int n)
	{
		const bool live = !freeze;
		const bool harmOn = mode != 1, vocOn = mode >= 1;
		if (vocOn) {
			if (carFormant != formant) { carFormant = formant; setBands (cc, formant); }
			const double g = 0.5 / std::sqrt ((double)stack.size ());
			for (auto& v : voices) {
				const double side = v.sub ? 1 : -1, pan = side * width;
				v.inc = 440 * std::pow (2, (v.note - 69 + side * detune / 100) / 12) / sr;
				v.cl = g * std::sqrt (0.5 * (1 - pan)); v.cr = g * std::sqrt (0.5 * (1 + pan));
			}
		}
		if (live) findMark ();
		for (int i = 0; i < n; i++) {
			if (live) {
				buf[w & mask] = inp ? inp[i] : 0.f;
				w++;
				if (++sinceDetect >= hop) { sinceDetect = 0; detect (); }
			}

			double carL = 0, carR = 0, envSum = 0;
			for (size_t j = 0; j < voices.size ();) {
				Voice& v = voices[j];
				v.env += (v.target - v.env) * (v.target > v.env ? attack : release);
				if (v.target == 0 && v.env < 1e-4) { voices.erase (voices.begin () + j); continue; }
				if (vocOn) {
					const double dt = v.inc; double t = v.ph + dt; if (t >= 1) t -= 1; v.ph = t;
					double saw = 2 * t - 1;
					if (t < dt) { const double x = t / dt; saw -= x + x - x * x - 1; }
					else if (t > 1 - dt) { const double x = (t - 1) / dt; saw -= x * x + x + x + 1; }
					saw *= v.env; carL += saw * v.cl; carR += saw * v.cr; envSum += v.env;
				}
				if (harmOn && --v.count <= 0) {
					const double cents = (v.sub ? 1 : -1) * detune;
					const double f = 440 * std::pow (2, (v.note - 69 + cents / 100) / 12);
					const double Tt = sr / f;
					spawn (v, Tt);
					v.count += Tt * (1 + (rng.next () - 0.5) * (0.006 + rough));
				}
				j++;
			}

			double l = 0, r = 0;
			for (int g = (int)grains.size () - 1; g >= 0; g--) {
				Grain& G = grains[g];
				const double fl = std::floor (G.pos), fr = G.pos - fl;
				const int64_t ip = (int64_t)fl;
				const double s0 = buf[ip & mask], s1 = buf[(ip + 1) & mask];
				const double wp = G.ph * 1024; const int wi = (int)wp;
				const double wv = win[wi] + ((double)win[wi + 1] - win[wi]) * (wp - wi);
				const double s = (s0 + (s1 - s0) * fr) * wv;
				l += s * G.gl; r += s * G.gr;
				G.pos += G.step; G.ph += G.dph;
				if (G.ph >= 1) { grains[g] = grains.back (); grains.pop_back (); }
			}
			if (vocOn) {
				// breath for consonants: noise in the synth when the voice has no pitch
				const double nz = (rng.next () * 2 - 1) * (voiced ? 0.02 : 0.35) * std::min (1.0, envSum);
				carL += nz; carR += nz;
				const double x = buf[(w - 1) & mask];
				double vl = 0, vr = 0;
				for (int b = 0, k = 0, z = 0; b < NB; b++, k += 3, z += 2) {
					if (live) {
						const double b0 = mc[k], y = b0 * x + mz[z];
						mz[z] = -mc[k + 1] * y + mz[z + 1]; mz[z + 1] = -b0 * x - mc[k + 2] * y;
						const double a = y < 0 ? -y : y;
						env[b] += (a - env[b]) * (a > env[b] ? vAtt : vRel);
					}
					const double c0 = cc[k], c1 = cc[k + 1], c2 = cc[k + 2];
					const double yl = c0 * carL + lz[z]; lz[z] = -c1 * yl + lz[z + 1]; lz[z + 1] = -c0 * carL - c2 * yl;
					const double yr = c0 * carR + rz[z]; rz[z] = -c1 * yr + rz[z + 1]; rz[z + 1] = -c0 * carR - c2 * yr;
					vl += yl * env[b]; vr += yr * env[b];
				}
				l += vl * VOC_GAIN; r += vr * VOC_GAIN;
			}
			L[i] = (float)l; R[i] = (float)r;
		}
	}

private:
	double sr;
	int N, mask;
	std::vector<float> buf;
	int64_t w = 0;                   // samples written so far
	double mark = -1;                // centre of the newest usable pulse
	bool locked = false;
	std::vector<Voice> voices;       // kept in the order they were made, like a JS Map
	std::vector<Grain> grains;
	// channel vocoder: split the voice into bands, measure how loud each
	// band is, and use those levels to shape a synth split the same way
	double mc[NB * 3] {}, cc[NB * 3] {};
	double mz[NB * 2] {}, lz[NB * 2] {}, rz[NB * 2] {};
	double env[NB] {};
	double carFormant, vAtt, vRel;
	float win[1025];
	int D, W, tauMin, tauMax, hop, sinceDetect;
	std::vector<float> dx, dd;
	double attack, release;

	Voice* find (int key)
	{
		for (auto& v : voices) if (v.key == key) return &v;
		return nullptr;
	}

	void setBands (double* c, double shift)
	{
		for (int b = 0; b < NB; b++) {
			const double f = std::min (0.45 * sr, 90 * std::pow (100.0, b / (double)(NB - 1)) * shift);
			const double ww = 2 * PI * f / sr, alpha = std::sin (ww) / 12, a0 = 1 + alpha;
			c[b * 3] = alpha / a0; c[b * 3 + 1] = -2 * std::cos (ww) / a0; c[b * 3 + 2] = (1 - alpha) / a0;
		}
	}

	void detect ()
	{
		const int M = W + tauMax;
		float* x = dx.data (); float* d = dd.data ();
		const int64_t start = w - (int64_t)M * D;
		double e = 0;
		for (int k = 0; k < M; k++) {
			double s = 0; const int64_t p = start + (int64_t)k * D;
			for (int j = 0; j < D; j++) s += buf[(p + j) & mask];
			x[k] = (float)(s / D); e += (double)x[k] * x[k];
		}
		if (e / M < 1e-7) { voiced = false; return; }
		double cum = 0; d[0] = 1;
		for (int tau = 1; tau <= tauMax; tau++) {
			double s = 0;
			for (int j = 0; j < W; j++) { const double q = (double)x[j] - x[j + tau]; s += q * q; }
			cum += s;
			d[tau] = cum > 0 ? (float)(s * tau / cum) : 1.f;
		}
		int tau = -1;
		for (int t = tauMin; t < tauMax; t++) {
			if (d[t] < 0.15) { while (t + 1 < tauMax && d[t + 1] < d[t]) t++; tau = t; break; }
		}
		if (tau < 0) {
			int m = tauMin;
			for (int t = tauMin; t < tauMax; t++) if (d[t] < d[m]) m = t;
			if (d[m] > 0.35) { voiced = false; return; }
			tau = m;
		}
		double off = 0;
		if (tau > 1 && tau < tauMax) {
			const double a = d[tau - 1], b = d[tau], c = d[tau + 1], den = a - 2 * b + c;
			if (den > 1e-12) off = std::max (-1.0, std::min (1.0, 0.5 * (a - c) / den));
		}
		period = (tau + off) * D;
		voiced = true;
	}

	// Choose the pulse that new grains will copy. It must sit one period
	// behind the write head so the whole grain is already recorded.
	void findMark ()
	{
		const double T = period;
		if (!voiced) { mark = w - T - rng.next () * T; locked = false; return; }
		int64_t lo, hi;
		if (locked) {
			// stay on the same pulse train: step forward by whole periods
			const double base = w - 2.2 * T;
			const double c = mark + std::ceil ((base - mark) / T) * T;
			lo = (int64_t)std::floor (c - 0.2 * T); hi = (int64_t)std::ceil (c + 0.2 * T);
		} else {
			lo = (int64_t)std::floor (w - 2 * T); hi = (int64_t)std::floor (w - T);
		}
		const int64_t top = (int64_t)std::floor (w - T);
		if (hi > top) hi = top;
		int64_t best = lo; double bv = -INFINITY;
		for (int64_t p = lo; p <= hi; p++) { const double v = buf[p & mask]; if (v > bv) { bv = v; best = p; } }
		mark = (double)best; locked = true;
	}

	void spawn (Voice& v, double Tt)
	{
		if ((int)grains.size () >= MAX_GRAINS) return;
		const double T = period;
		double r = formant;
		if (track != 0) r *= std::pow (2, track * v.off / 24);
		if (wobble != 0) {
			v.lfo += 6.283 * v.lfoHz * Tt / sr;
			r *= std::pow (2, wobble * 0.4 * std::sin (v.lfo));
		}
		double c = mark;
		if (scatter != 0) c -= std::floor (rng.next () * scatter * 9) * T;
		const double pan = (v.sub ? 1 : -1) * width;
		const double a = v.env * std::sqrt (std::max (0.25, std::min (4.0, r * Tt / T))) * 0.7 / std::sqrt ((double)stack.size ());
		grains.push_back (Grain {c - T, r, 0, r / (2 * T),
		                         a * std::sqrt (0.5 * (1 - pan)), a * std::sqrt (0.5 * (1 + pan))});
	}
};

} // namespace knifty
