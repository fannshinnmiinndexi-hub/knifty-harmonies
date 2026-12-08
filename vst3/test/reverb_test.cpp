// Measures the reverb: loudness on white noise, and decay time of an impulse.
#include "../source/fx.h"
#include <cstdio>
#include <random>
int main () {
	const double sr = 48000; knifty::Reverb rv (sr); std::mt19937 g (1); std::uniform_real_distribution<double> u (-1, 1);
	double ein = 0, eout = 0;
	for (int i = 0; i < sr * 10; i++) { double x = u (g), l = 0, r = 0; rv.process (x, x, 1, l, r); if (i > sr * 3) { ein += x * x; eout += l * l; } }
	printf ("noise gain %.3f (target 0.39)\n", std::sqrt (eout / ein));
	knifty::Reverb r2 (sr); double peak = 0; int t60 = 0; std::vector<double> e;
	for (int i = 0; i < sr * 6; i++) { double l = 0, r = 0; r2.process (i == 0, i == 0, 1, l, r); e.push_back (l * l); }
	// energy in 50 ms windows; find where it falls 60 dB below the first window peak
	double ref = 0; for (size_t w = 0; w + 2400 < e.size (); w += 2400) { double s = 0; for (int k = 0; k < 2400; k++) s += e[w + k]; if (s > ref) ref = s; else if (s < ref * 1e-6 && !t60) t60 = (int)w; }
	printf ("T60 %.2f s\n", t60 / sr);
}
