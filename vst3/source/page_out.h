// The page's output stage, as Chrome runs it:
//   harmonies -> ConvolverNode (2.4 s noise impulse, normalized) -> reverb gain
//   harmonies + reverb + your own voice -> DynamicsCompressorNode -> speakers
//
// Compressor is a port of Blink's DynamicsCompressor
// (third_party/blink/renderer/platform/audio/dynamics_compressor.cc), which is
//   Copyright (C) 2011 Google Inc. All rights reserved.
//   Redistribution and use in source and binary forms, with or without
//   modification, are permitted provided that the following conditions are met:
//   1. Redistributions of source code must retain the above copyright notice,
//      this list of conditions and the following disclaimer.
//   2. Redistributions in binary form must reproduce the above copyright notice,
//      this list of conditions and the following disclaimer in the documentation
//      and/or other materials provided with the distribution.
//   3. Neither the name of Apple Computer, Inc. ("Apple") nor the names of its
//      contributors may be used to endorse or promote products derived from this
//      software without specific prior written permission.
//   THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY EXPRESS
//   OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
//   MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT
//   SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
//   SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
//   PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
//   BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
//   CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING
//   IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY
//   OF SUCH DAMAGE.
// The reverb's normalization follows Blink's reverb.cc (same notice).
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

namespace knifty {

// ------------------------------------------------------------- compressor

// DynamicsCompressorNode with the page's settings: threshold -8 dB, knee 30 dB
// (the node's default; the page leaves it), ratio 12, attack 3 ms, release 150 ms.
// Like Chrome it looks 6 ms ahead (the whole output is 6 ms late) and adds its
// own make-up gain. Float maths as in Blink; the gain is worked out once per
// 32 frames, counted across calls, as in Chrome's 128-frame quanta.
class Compressor {
public:
	explicit Compressor (float sampleRate, float dbThreshold = -8, float dbKnee = 30, float ratio = 12,
	                     float attack = 0.003f, float release = 0.15f)
	: sr (sampleRate)
	{
		k = updateCurve (dbThreshold, dbKnee, ratio);
		postGain = std::pow (1 / saturate (1, k), 0.6f);
		attackFrames = std::max (0.001f, attack) * sr;
		const float releaseFrames = sr * release;
		satReleaseFrames = kSatReleaseTime * sr;
		a = releaseFrames * kABase; b = releaseFrames * kBBase; c = releaseFrames * kCBase;
		d = releaseFrames * kDBase; e = releaseFrames * kEBase;
		delayFrames = std::min ((unsigned)(kPreDelay * sr), (unsigned)kMaxPreDelay - 1);
		for (auto& buf : pre) buf.assign (kMaxPreDelay, 0.f);
		readIndex = 0; writeIndex = (int)delayFrames;
	}

	int latency () const { return (int)delayFrames; }

	// one frame in, one frame out (6 ms later)
	void process (float& l, float& r)
	{
		if (division == 0) beginDivision ();
		pre[0][writeIndex] = l; pre[1][writeIndex] = r;
		const float al = l > 0 ? l : -l, ar = r > 0 ? r : -r;
		float input = 0;
		if (input < al) input = al;
		if (input < ar) input = ar;
		const float shaped = saturate (input, k);
		const float attenuation = input <= 0.0001f ? 1 : shaped / input;
		const float dbAtten = std::max (2.0f, -lin2db (attenuation));
		const float satReleaseRate = db2lin (dbAtten / satReleaseFrames) - 1;
		const float rate = attenuation > detector ? satReleaseRate : 1;
		detector += (attenuation - detector) * rate;
		detector = std::min (1.0f, detector);
		if (!std::isfinite (detector)) detector = 1;

		if (envelopeRate < 1) gain += (scaledDesired - gain) * envelopeRate;
		else { gain *= envelopeRate; gain = std::min (1.0f, gain); }

		const float warped = (float)std::sin ((double)(kPiOverTwo * gain));
		const float total = postGain * warped;
		l = pre[0][readIndex] * total; r = pre[1][readIndex] * total;
		readIndex = (readIndex + 1) & kMask; writeIndex = (writeIndex + 1) & kMask;
		if (++division == 32) {
			division = 0;
			if (std::fabs (detector) < 1.17549435e-38f) detector = 0;
			if (std::fabs (gain) < 1.17549435e-38f) gain = 0;
		}
	}

	// bypassed: the signal only goes through the look-ahead, so the timing stays
	void delayOnly (float& l, float& r)
	{
		pre[0][writeIndex] = l; pre[1][writeIndex] = r;
		l = pre[0][readIndex]; r = pre[1][readIndex];
		readIndex = (readIndex + 1) & kMask; writeIndex = (writeIndex + 1) & kMask;
	}

private:
	static constexpr float kPreDelay = 0.006f, kSatReleaseTime = 0.0025f;
	static constexpr float kPiOverTwo = 1.57079632679489661923f;
	static constexpr int kMaxPreDelay = 1024, kMask = kMaxPreDelay - 1;
	static constexpr float kZ1 = 0.09f, kZ2 = 0.16f, kZ3 = 0.42f, kZ4 = 0.98f;
	static constexpr float kABase = 0.9999999999999998f * kZ1 + 1.8432219684323923e-16f * kZ2 -
	                                1.9373394351676423e-16f * kZ3 + 8.824516011816245e-18f * kZ4;
	static constexpr float kBBase = -1.5788320352845888f * kZ1 + 2.3305837032074286f * kZ2 -
	                                0.9141194204840429f * kZ3 + 0.1623677525612032f * kZ4;
	static constexpr float kCBase = 0.5334142869106424f * kZ1 - 1.272736789213631f * kZ2 +
	                                0.9258856042207512f * kZ3 - 0.18656310191776226f * kZ4;
	static constexpr float kDBase = 0.08783463138207234f * kZ1 - 0.1694162967925622f * kZ2 +
	                                0.08588057951595272f * kZ3 - 0.00429891410546283f * kZ4;
	static constexpr float kEBase = -0.042416883008123074f * kZ1 + 0.1115693827987602f * kZ2 -
	                                0.09764676325265872f * kZ3 + 0.028494263462021576f * kZ4;

	static float lin2db (float x) { return 20 * std::log10 (x); }
	static float db2lin (float x) { return std::pow (10.0f, 0.05f * x); }

	float sr, k, postGain, attackFrames, satReleaseFrames, a, b, c, d, e;
	unsigned delayFrames;
	std::vector<float> pre[2];
	int readIndex, writeIndex, division = 0;
	float detector = 0, gain = 1, maxAttackDiff = -1;
	float scaledDesired = 0, envelopeRate = 0;
	float linThreshold = 0, kneeThreshold = 0, dbKneeThreshold = 0, dbYKneeThreshold = 0, slope = 0;
	float dbThresholdV = 0, dbKneeV = 0;

	void beginDivision ()
	{
		if (!std::isfinite (detector)) detector = 1;
		scaledDesired = std::asin (detector) / kPiOverTwo;
		const bool releasing = scaledDesired > gain;
		float diff;
		if (scaledDesired == 0) diff = releasing ? -1 : 1;
		else diff = lin2db (gain / scaledDesired);
		if (releasing) {
			maxAttackDiff = -1;
			if (!std::isfinite (diff)) diff = -1;
			float x = std::min (0.0f, std::max (-12.0f, diff));
			x = 0.25f * (x + 12);
			const float x2 = x * x, x3 = x2 * x, x4 = x2 * x2;
			const float frames = a + b * x + c * x2 + d * x3 + e * x4;
			envelopeRate = db2lin (5 / frames);
		} else {
			if (!std::isfinite (diff)) diff = 1;
			if (maxAttackDiff == -1 || maxAttackDiff < diff) maxAttackDiff = diff;
			const float eff = std::max (0.5f, maxAttackDiff);
			envelopeRate = 1 - std::pow (0.25f / eff, 1 / attackFrames);
		}
	}

	float kneeCurve (float x, float kk) const
	{
		if (x < linThreshold) return x;
		return linThreshold + (1 - (float)std::exp ((double)(-kk * (x - linThreshold)))) / kk;
	}
	float saturate (float x, float kk) const
	{
		if (x < kneeThreshold) return kneeCurve (x, kk);
		const float dbx = lin2db (x);
		return db2lin (dbYKneeThreshold + slope * (dbx - dbKneeThreshold));
	}
	float kAtSlope (float desired) const
	{
		const float dbx = dbThresholdV + dbKneeV;
		const float x = db2lin (dbx);
		float x2 = 1, dbx2 = 0;
		if (!(x < linThreshold)) { x2 = x * 1.001; dbx2 = lin2db (x2); }
		float minK = 0.1f, maxK = 10000, kk = 5, s = 1;
		for (int i = 0; i < 15; ++i) {
			if (!(x < linThreshold)) {
				const float dby = lin2db (kneeCurve (x, kk)), dby2 = lin2db (kneeCurve (x2, kk));
				s = (dby2 - dby) / (dbx2 - dbx);
			}
			if (s < desired) maxK = kk; else minK = kk;
			kk = std::sqrt (minK * maxK);
		}
		return kk;
	}
	float updateCurve (float dbThreshold, float dbKnee, float ratio)
	{
		dbThresholdV = dbThreshold; linThreshold = db2lin (dbThreshold); dbKneeV = dbKnee;
		slope = 1 / ratio;
		const float kk = kAtSlope (1 / ratio);
		dbKneeThreshold = dbThreshold + dbKnee;
		kneeThreshold = db2lin (dbKneeThreshold);
		dbYKneeThreshold = lin2db (kneeCurve (kneeThreshold, kk));
		return kk;
	}
};

// ------------------------------------------------------------- reverb

// The page's impulse: two channels of noise under a (1 - t)^3 fade, 2.4 s.
// The page draws the noise with Math.random, so every page load has its own;
// here it comes from a fixed seed. Chrome then scales it to an RMS of 1,
// times -58 dB, times 44100 / sample rate.
inline void makePageImpulse (double sr, std::vector<float> ir[2], bool normalize = true, uint32_t seed = 0x2545F491u)
{
	const size_t len = (size_t)std::floor (sr * 2.4);
	uint32_t s = seed;
	auto rnd = [&s] { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s / 4294967296.0; };
	double power = 0;
	for (int c = 0; c < 2; c++) {
		ir[c].resize (len);
		for (size_t i = 0; i < len; i++) {
			const double f = 1 - (double)i / len;
			ir[c][i] = (float)((rnd () * 2 - 1) * (f * f * f) * 0.5);
			power += (double)ir[c][i] * ir[c][i];
		}
	}
	if (!normalize) return;
	float rms = (float)std::sqrt (power / (2.0 * len));
	if (!std::isfinite (rms) || rms < 0.000125f) rms = 0.000125f;
	const float scale = (1 / rms) * std::pow (10.0f, -58 * 0.05f) * (float)(44100 / sr);
	for (int c = 0; c < 2; c++) for (auto& v : ir[c]) v *= scale;
}

// Convolution with no delay, as Chrome's: the first 128 taps directly, the
// next taps in 128-frame FFT blocks, the long tail in 2048-frame blocks.
class ZeroLatencyConvolver {
public:
	void init (const std::vector<float>& h)
	{
		const size_t n = h.size ();
		head.assign (h.begin (), h.begin () + std::min (n, (size_t)kHead));
		hist.assign (kHead, 0.f); hp = 0;
		levels.clear ();
		if (n > kHead) levels.emplace_back (h, kHead, std::min (n, (size_t)kMid), 128);
		if (n > kMid) levels.emplace_back (h, kMid, n, 2048);
		ring.assign (kRing, 0.0); t = 0;
	}

	float tick (float x)
	{
		hist[hp] = x;
		double y = 0;
		for (size_t j = 0, idx = hp; j < head.size (); j++) {
			y += (double)head[j] * hist[idx];
			idx = idx == 0 ? kHead - 1 : idx - 1;
		}
		hp = (hp + 1) % kHead;
		for (auto& L : levels) L.push (x, t, ring);
		const size_t i = t & (kRing - 1);
		y += ring[i]; ring[i] = 0;
		t++;
		return (float)y;
	}

private:
	static constexpr size_t kHead = 128, kMid = 4096, kRing = 1 << 14;

	// Uniform partitions of size N for taps [from, to) (from >= N).
	struct Level {
		size_t N, off, parts, fill = 0, fdlPos = 0;
		std::vector<std::vector<std::complex<double>>> H, X;
		std::vector<double> prev, cur;
		std::vector<std::complex<double>> buf, acc, tw;
		std::vector<double> accR, accI;
		std::vector<size_t> rev;

		Level (const std::vector<float>& h, size_t from, size_t to, size_t n) : N (n), off (from)
		{
			const size_t M = 2 * N;
			tw.resize (M / 2);
			for (size_t i = 0; i < M / 2; i++) tw[i] = std::polar (1.0, -2 * 3.14159265358979323846 * (double)i / M);
			rev.resize (M);
			int bits = 0; while (((size_t)1 << bits) < M) bits++;
			for (size_t i = 0; i < M; i++) { size_t r = 0; for (int b = 0; b < bits; b++) if (i >> b & 1) r |= (size_t)1 << (bits - 1 - b); rev[i] = r; }
			parts = (to - from + N - 1) / N;
			H.assign (parts, std::vector<std::complex<double>> (M));
			X.assign (parts, std::vector<std::complex<double>> (M));
			for (size_t p = 0; p < parts; p++) {
				auto& v = H[p];
				for (size_t j = 0; j < N; j++) { const size_t k = from + p * N + j; v[j] = k < to ? h[k] : 0.0; }
				fft (v, false);
			}
			prev.assign (N, 0.0); cur.assign (N, 0.0); buf.resize (M); acc.resize (M);
			accR.assign (N + 1, 0.0); accI.assign (N + 1, 0.0);
		}

		void fft (std::vector<std::complex<double>>& a, bool inverse) const
		{
			const size_t M = a.size ();
			for (size_t i = 0; i < M; i++) if (i < rev[i]) std::swap (a[i], a[rev[i]]);
			for (size_t len = 2; len <= M; len <<= 1) {
				const size_t step = M / len;
				for (size_t i = 0; i < M; i += len)
					for (size_t j = 0; j < len / 2; j++) {
						const double wr = tw[j * step].real (), wi = inverse ? -tw[j * step].imag () : tw[j * step].imag ();
						const auto u = a[i + j], q = a[i + j + len / 2];
						const std::complex<double> v (q.real () * wr - q.imag () * wi, q.real () * wi + q.imag () * wr);
						a[i + j] = u + v; a[i + j + len / 2] = u - v;
					}
			}
			if (inverse) for (auto& z : a) z /= (double)M;
		}

		// x arrives at absolute time t
		void push (float x, size_t t, std::vector<double>& ring)
		{
			cur[fill++] = x;
			if (fill < N) return;
			fill = 0;
			const size_t t0 = t + 1 - N; // time of the block's first frame
			for (size_t i = 0; i < N; i++) { buf[i] = prev[i]; buf[N + i] = cur[i]; }
			fft (buf, false);
			fdlPos = (fdlPos + parts - 1) % parts;
			X[fdlPos] = buf;
			// the signals are real, so only bins 0..N are needed; the rest mirror them
			std::vector<double>& ar = accR; std::vector<double>& ai = accI;
			std::fill (ar.begin (), ar.end (), 0.0); std::fill (ai.begin (), ai.end (), 0.0);
			for (size_t p = 0; p < parts; p++) {
				const std::complex<double>* x_ = X[(fdlPos + p) % parts].data ();
				const std::complex<double>* h_ = H[p].data ();
				for (size_t k = 0; k <= N; k++) {
					const double xr = x_[k].real (), xi = x_[k].imag (), hr = h_[k].real (), hi = h_[k].imag ();
					ar[k] += xr * hr - xi * hi; ai[k] += xr * hi + xi * hr;
				}
			}
			for (size_t k = 0; k <= N; k++) acc[k] = std::complex<double> (ar[k], ai[k]);
			for (size_t k = 1; k < N; k++) acc[2 * N - k] = std::conj (acc[k]);
			fft (acc, true);
			for (size_t i = 0; i < N; i++) ring[(t0 + off + i) & (kRing - 1)] += acc[N + i].real ();
			prev.swap (cur);
		}
	};

	std::vector<float> head, hist;
	size_t hp = 0, t = 0;
	std::vector<Level> levels;
	std::vector<double> ring;
};

// ConvolverNode on a stereo signal with a stereo impulse: left with the first
// channel, right with the second.
class PageReverb {
public:
	explicit PageReverb (double sr)
	{
		std::vector<float> ir[2];
		makePageImpulse (sr, ir);
		conv[0].init (ir[0]); conv[1].init (ir[1]);
	}
	void process (float inL, float inR, float& outL, float& outR)
	{
		outL = conv[0].tick (inL); outR = conv[1].tick (inR);
	}

private:
	ZeroLatencyConvolver conv[2];
};

} // namespace knifty
