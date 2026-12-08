// Runs the page's output stage (page_out.h) on prepared signals, for comparing with Chrome.
// usage: out_stage_test in.f32 out.f32 ir.f32 sr harm dry reverb [old]
//   old:     the plugin's first output stage instead (fx.h: Freeverb-style reverb and a -1 dB guard), for listening
//   in.f32:  interleaved frames of harmonies left, harmonies right, your own voice
//   out.f32: interleaved stereo after reverb and compressor (6 ms late, as in Chrome)
//   ir.f32:  the impulse before Chrome's scaling, left channel then right, for Chrome to load
#include "../source/page_out.h"
#include "../source/fx.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
int main (int argc, char** argv) {
	if (argc < 8) { fprintf (stderr, "usage: see source\n"); return 1; }
	const double sr = atof (argv[4]); const float harm = (float)atof (argv[5]), dry = (float)atof (argv[6]), rev = (float)atof (argv[7]);
	FILE* f = fopen (argv[1], "rb"); std::vector<float> in; float x; while (fread (&x, 4, 1, f) == 1) in.push_back (x); fclose (f);
	std::vector<float> raw[2]; knifty::makePageImpulse (sr, raw, false);
	f = fopen (argv[3], "wb"); fwrite (raw[0].data (), 4, raw[0].size (), f); fwrite (raw[1].data (), 4, raw[1].size (), f); fclose (f);
	knifty::PageReverb reverb (sr); knifty::Compressor comp ((float)sr);
	const bool old = argc > 8 && !strcmp (argv[8], "old");
	knifty::Reverb oldReverb (sr); knifty::Guard guard (sr);
	std::vector<float> out; out.reserve (in.size () / 3 * 2);
	for (size_t i = 0; i + 3 <= in.size (); i += 3) {
		const float hl = in[i] * harm, hr = in[i + 1] * harm, d = in[i + 2];
		if (old) { // as plugin.cpp did before 2026-11-14, in double
			double l = hl, r = hr; oldReverb.process (hl, hr, rev, l, r); l += d * dry; r += d * dry; guard.process (l, r);
			out.push_back ((float)l); out.push_back ((float)r); continue;
		}
		float rl, rr; reverb.process (hl, hr, rl, rr);
		float l = hl + rl * rev + d * dry, r = hr + rr * rev + d * dry;
		comp.process (l, r);
		out.push_back (l); out.push_back (r);
	}
	f = fopen (argv[2], "wb"); fwrite (out.data (), 4, out.size (), f); fclose (f);
}
