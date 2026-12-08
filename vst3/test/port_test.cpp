// Runs the C++ Harmonizer on a raw mono float file, for comparing with the JS one.
// usage: port_test in.f32 out.f32 sr mode stack(comma list) notes(comma list) [formantSemis rough scatter wobble track width detune]
#include "../source/harmonizer.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
static std::vector<double> list (const char* s) { std::vector<double> v; std::string t (s); size_t p = 0;
	while (p <= t.size ()) { size_t q = t.find (',', p); if (q == std::string::npos) q = t.size (); if (q > p) v.push_back (atof (t.substr (p, q - p).c_str ())); p = q + 1; } return v; }
int main (int argc, char** argv) {
	FILE* f = fopen (argv[1], "rb"); std::vector<float> in; float x; while (fread (&x, 4, 1, f) == 1) in.push_back (x); fclose (f);
	knifty::Harmonizer h (atof (argv[3]));
	h.mode = atoi (argv[4]); h.stack = list (argv[5]);
	if (argc > 7) { h.formant = std::pow (2, atof (argv[7]) / 12); h.rough = atof (argv[8]); h.scatter = atof (argv[9]); h.wobble = atof (argv[10]); h.track = atof (argv[11]); h.width = atof (argv[12]); h.detune = atof (argv[13]); }
	for (double n : list (argv[6])) h.noteOn ((int)n);
	std::vector<float> L (128), R (128), out; out.reserve (in.size () * 2);
	for (size_t i = 0; i + 128 <= in.size (); i += 128) {
		h.process (&in[i], L.data (), R.data (), 128);
		for (int j = 0; j < 128; j++) { out.push_back (L[j]); out.push_back (R[j]); }
	}
	f = fopen (argv[2], "wb"); fwrite (out.data (), 4, out.size (), f); fclose (f);
}
