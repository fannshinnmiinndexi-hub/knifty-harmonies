// What the page did around the Harmonizer with Web Audio nodes:
// a reverb on the harmonies, and a guard on the master output.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace knifty {

// Freeverb-style reverb, one tank per side, tuned to a decay close to the
// page's 2.4 s noise impulse and to about the same loudness (-8 dB on noise).
class Reverb {
public:
	explicit Reverb (double sr)
	{
		static const int combs[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
		static const int aps[4] = {556, 441, 341, 225};
		const double k = sr / 44100;
		for (int s = 0; s < 2; s++) {
			const int spread = s ? 23 : 0;
			for (int i = 0; i < 8; i++) comb[s][i].init ((int)((combs[i] + spread) * k));
			for (int i = 0; i < 4; i++) ap[s][i].init ((int)((aps[i] + spread) * k));
		}
	}
	// adds the reverb of (inL, inR) times gain into outL, outR
	void process (double inL, double inR, double gain, double& outL, double& outR)
	{
		const double in[2] = {inL * kInput, inR * kInput};
		double out[2];
		for (int s = 0; s < 2; s++) {
			double y = 0;
			for (auto& c : comb[s]) y += c.tick (in[s]);
			for (auto& a : ap[s]) y = a.tick (y);
			out[s] = y;
		}
		outL += out[0] * gain; outR += out[1] * gain;
	}

private:
	static constexpr double kFeedback = 0.9, kDamp = 0.2, kInput = 0.0162;
	struct Comb {
		std::vector<float> b; int i = 0; double filt = 0;
		void init (int n) { b.assign (n, 0.f); }
		double tick (double x)
		{
			const double y = b[i];
			filt = y * (1 - kDamp) + filt * kDamp;
			b[i] = (float)(x + filt * kFeedback);
			if (++i >= (int)b.size ()) i = 0;
			return y;
		}
	};
	struct Allpass {
		std::vector<float> b; int i = 0;
		void init (int n) { b.assign (n, 0.f); }
		double tick (double x)
		{
			const double bo = b[i];
			b[i] = (float)(x + bo * 0.5);
			if (++i >= (int)b.size ()) i = 0;
			return bo - x;
		}
	};
	Comb comb[2][8];
	Allpass ap[2][4];
};

// Keeps the sum of harmonies, reverb and voice under -1 dBFS.
// Instant attack, 150 ms release. It only acts on overs.
class Guard {
public:
	explicit Guard (double sr) : rel (1 - std::exp (-1 / (0.15 * sr))) {}
	void process (double& l, double& r)
	{
		const double p = std::max (std::fabs (l), std::fabs (r));
		const double target = p > kCeil ? kCeil / p : 1;
		if (target < g) g = target; else g += (target - g) * rel;
		l *= g; r *= g;
	}

private:
	static constexpr double kCeil = 0.8912509; // -1 dB
	double rel, g = 1;
};

} // namespace knifty
